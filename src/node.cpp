#include "encode.h"
#include "pieces.h"

#include <wwiser/errors.h>
#include <wwiser/names.h>
#include <wwiser/node.h>
#include <wwiser/reader.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <format>
#include <mutex>
#include <type_traits>

namespace wwiser {
namespace detail {

// Memory of the nodes of one bank. Nodes are never freed one by one: the
// whole tree goes at once with its Root, so a big project closes at once.
// Blocks grow to kMaxBlock, so the last one wastes little: a game has
// thousands of banks, each with its own arena.
class NodeArena {
public:
    void* allocate(std::size_t size, std::size_t alignment) {
        if (void* memory = take(size, alignment)) {
            return memory;
        }
        if (size > kMaxBlock / 4) {
            std::size_t capacity = size + alignment;
            void* memory = blocks_.emplace_back(std::make_unique_for_overwrite<std::byte[]>(capacity)).get();
            return std::align(alignment, size, memory, capacity);
        }
        const std::size_t block = std::max(block_size_, size + alignment);
        next_ = blocks_.emplace_back(std::make_unique_for_overwrite<std::byte[]>(block)).get();
        left_ = block;
        block_size_ = std::min(block_size_ * 2, kMaxBlock);
        return take(size, alignment);
    }

    void* allocate_exact(std::size_t size, std::size_t alignment) {
        std::size_t capacity = size + alignment;
        void* memory = blocks_.emplace_back(std::make_unique_for_overwrite<std::byte[]>(capacity)).get();
        return std::align(alignment, size, memory, capacity);
    }

private:
    static constexpr std::size_t kFirstBlock = 1024;
    static constexpr std::size_t kMaxBlock = std::size_t{1} << 14;

    void* take(std::size_t size, std::size_t alignment) noexcept {
        void* memory = next_;
        if (!memory || !std::align(alignment, size, memory, left_)) {
            return nullptr;
        }
        next_ = static_cast<std::byte*>(memory) + size;
        left_ -= size;
        return memory;
    }

    std::vector<std::unique_ptr<std::byte[]>> blocks_;
    std::byte* next_ = nullptr;
    std::size_t left_ = 0;
    std::size_t block_size_ = kFirstBlock;
};

}  // namespace detail

struct Root::Extra {
    std::deque<std::string> texts;
    std::unordered_map<const Field*, std::int64_t> part_sources;               // Field::bit from another value
    std::unordered_map<const Field*, std::vector<std::uint8_t>> edited_bytes;  // Field::set_bytes
    std::unordered_map<const Object*, std::int64_t> wide_bounds;               // Object::bound past 32 bits
};

Root::Extra& Root::ensure_extra() {
    if (!extra_) {
        extra_ = std::make_unique<Extra>();
    }
    return *extra_;
}

namespace {

struct PartKey {
    std::uint16_t list = 0;
    FieldPart part;
    friend bool operator==(const PartKey&, const PartKey&) = default;
};

struct PartKeyHash {
    std::size_t operator()(const PartKey& key) const noexcept {
        std::size_t hash = std::hash<const char*>{}(key.part.name.data());  // names are kept once
        const auto mix = [&hash](std::size_t value) {
            hash ^= value + 0x9E3779B97F4A7C15ULL + (hash << 6) + (hash >> 2);
        };
        mix(key.list);
        mix(std::hash<const Formatter*>{}(key.part.formatter));
        mix(std::hash<std::int64_t>{}(key.part.mask));
        mix((static_cast<std::size_t>(key.part.type) << 8) | key.part.shift);
        return hash;
    }
};

// Append-only pool with wait-free indexed reads and stable element addresses.
template <class T, std::size_t Shift, std::size_t MaxChunks>
class ChunkedPool {
public:
    static constexpr std::size_t kChunkSize = std::size_t{1} << Shift;
    static constexpr std::size_t kMask = kChunkSize - 1;

    const T& operator[](std::size_t index) const noexcept {
        const T* chunk = chunks_[index >> Shift].load(std::memory_order_acquire);
        return chunk[index & kMask];
    }

    // Caller holds the pool mutex.
    std::size_t push_back(T value) {
        const std::size_t index = size_;
        const std::size_t ci = index >> Shift;
        const std::size_t slot = index & kMask;
        if (slot == 0) {
            if (ci >= MaxChunks) {
                throw Error("shared pool limit reached");
            }
            auto owned = std::make_unique<T[]>(kChunkSize);
            T* raw = owned.get();
            owned_chunks_.push_back(std::move(owned));
            raw[slot] = std::move(value);
            chunks_[ci].store(raw, std::memory_order_release);
        } else {
            chunks_[ci].load(std::memory_order_relaxed)[slot] = std::move(value);
        }
        ++size_;
        return index;
    }

    std::size_t size() const noexcept { return size_; }

private:
    std::array<std::atomic<T*>, MaxChunks> chunks_{};
    std::vector<std::unique_ptr<T[]>> owned_chunks_;
    std::size_t size_ = 0;
};

struct NameHash {
    using is_transparent = void;
    std::size_t operator()(std::string_view text) const noexcept { return std::hash<std::string_view>{}(text); }
};

class SharedPools {
public:
    SharedPools() {
        formatters_.push_back(nullptr);  // 0: no formatter
        part_lists_.push_back({});       // 0: no parts
    }

    std::uint32_t name_id(std::string_view name) {
        thread_local std::unordered_map<std::string_view, std::uint32_t> cache;
        if (const auto hit = cache.find(name); hit != cache.end()) {
            return hit->second;
        }
        const std::scoped_lock lock(mutex_);
        if (const auto found = name_ids_.find(name); found != name_ids_.end()) {
            const std::string_view stable = names_[found->second];
            cache.emplace(stable, found->second);
            return found->second;
        }
        const auto id = static_cast<std::uint32_t>(names_.push_back(std::string(name)));
        const std::string_view stable = names_[id];
        name_ids_.emplace(stable, id);
        cache.emplace(stable, id);
        return id;
    }

    std::string_view name_at(std::uint32_t id) const noexcept { return names_[id]; }

    std::uint16_t formatter_id(const Formatter& formatter) {
        thread_local std::unordered_map<const Formatter*, std::uint16_t> cache;
        if (const auto hit = cache.find(&formatter); hit != cache.end()) {
            return hit->second;
        }
        const std::scoped_lock lock(mutex_);
        if (const auto found = formatter_ids_.find(&formatter); found != formatter_ids_.end()) {
            cache.emplace(&formatter, found->second);
            return found->second;
        }
        if (formatters_.size() > 0xFFFF) {
            throw Error("too many value formats");
        }
        const auto id = static_cast<std::uint16_t>(formatters_.push_back(&formatter));
        formatter_ids_.emplace(&formatter, id);
        cache.emplace(&formatter, id);
        return id;
    }

    const Formatter* formatter_at(std::uint16_t id) const noexcept { return formatters_[id]; }

    std::uint16_t part_list_with(std::uint16_t list, const FieldPart& part) {
        const PartKey key{list, part};
        thread_local std::unordered_map<PartKey, std::uint16_t, PartKeyHash> cache;
        if (const auto hit = cache.find(key); hit != cache.end()) {
            return hit->second;
        }
        const std::scoped_lock lock(mutex_);
        if (const auto found = part_list_ids_.find(key); found != part_list_ids_.end()) {
            cache.emplace(key, found->second);
            return found->second;
        }
        if (part_lists_.size() > 0xFFFF) {
            throw Error("too many kinds of bit fields");
        }
        const std::span<const FieldPart> base = part_lists_[list];
        auto storage = std::make_unique<FieldPart[]>(base.size() + 1);
        std::copy(base.begin(), base.end(), storage.get());
        storage[base.size()] = part;
        const std::span<const FieldPart> span(storage.get(), base.size() + 1);
        owned_parts_.push_back(std::move(storage));
        const auto id = static_cast<std::uint16_t>(part_lists_.push_back(span));
        part_list_ids_.emplace(key, id);
        cache.emplace(key, id);
        return id;
    }

    std::span<const FieldPart> part_list(std::uint16_t id) const noexcept { return part_lists_[id]; }

private:
    std::mutex mutex_;
    ChunkedPool<std::string, 8, 1024> names_;
    std::unordered_map<std::string_view, std::uint32_t, NameHash, std::equal_to<>> name_ids_;
    ChunkedPool<const Formatter*, 8, 256> formatters_;
    std::unordered_map<const Formatter*, std::uint16_t> formatter_ids_;
    ChunkedPool<std::span<const FieldPart>, 8, 256> part_lists_;
    std::vector<std::unique_ptr<FieldPart[]>> owned_parts_;
    std::unordered_map<PartKey, std::uint16_t, PartKeyHash> part_list_ids_;
};

SharedPools& shared_pools() {
    static SharedPools pools;
    return pools;
}

constexpr std::int64_t kMaxListCount = 0x30000;  // seen ~0x2BABF in Cyberpunk 2077
constexpr std::int64_t kMaxStringSize = 255;
constexpr int kMaxVarBytes = 10;
constexpr std::size_t kMaxBankSize = 0xFFFFFFFE;  // offsets and Object::bound_end are 32-bit
constexpr std::uint32_t kFirstChildCapacity = 4;

// Index of T in FieldValue, the way Field keeps its value.
template <class T, std::size_t I = 0>
constexpr std::uint8_t alternative() noexcept {
    if constexpr (std::is_same_v<std::variant_alternative_t<I, FieldValue>, T>) {
        return I;
    } else {
        return alternative<T, I + 1>();
    }
}
constexpr std::uint8_t kIntValue = alternative<std::int64_t>();
constexpr std::uint8_t kUnsignedValue = alternative<std::uint64_t>();
constexpr std::uint8_t kDoubleValue = alternative<double>();
constexpr std::uint8_t kTextValue = alternative<std::string>();
constexpr std::uint8_t kFourCCValue = alternative<FourCC>();

std::string read_zero_terminated(Reader& reader) {
    std::string text;
    while (true) {
        const auto byte = reader.u8();
        if (byte == 0) {
            return text;
        }
        text += static_cast<char>(byte);
        if (text.size() > kMaxStringSize) {
            throw Error("long string");
        }
    }
}

std::int64_t read_var(Reader& reader) {
    auto byte = reader.u8();
    std::int64_t value = byte & 0x7F;
    int extra = 0;
    while ((byte & 0x80) != 0 && extra < kMaxVarBytes) {
        byte = reader.u8();
        value = (value << 7) | (byte & 0x7F);
        ++extra;
    }
    if (extra >= kMaxVarBytes) {
        throw Error("unexpected variable loop count");
    }
    return value;
}

// Wwise stores a float or an int here depending on the subclass; IEEE floats
// use the upper bits for the exponent, so big values must be floats.
FieldValue read_union(Reader& reader) {
    const auto raw = reader.u32();
    if (raw > 0x10000000) {
        reader.skip(-4);
        return static_cast<double>(reader.f32());
    }
    return std::int64_t{raw};
}

// 0xFFFFFFFF ids are shown as -1.
std::int64_t read_id(Reader& reader) {
    const auto raw = reader.u32();
    return raw == 0xFFFFFFFF ? -1 : std::int64_t{raw};
}

}  // namespace

// ---------------------------------------------------------------- Node

Attributes Node::attributes() const {
    switch (kind_) {
        case NodeKind::Root: return static_cast<const Root&>(*this).attributes();
        case NodeKind::Object: return static_cast<const Object&>(*this).attributes();
        case NodeKind::List: return static_cast<const List&>(*this).attributes();
        case NodeKind::Field: return static_cast<const Field&>(*this).attributes();
        case NodeKind::Skip: return static_cast<const SkipNode&>(*this).attributes();
        case NodeKind::Error: return static_cast<const ErrorNode&>(*this).attributes();
    }
    return {};
}

Node::Node(NodeKind kind, Node* parent, std::string_view name)
    : parent_(parent), root_(parent ? parent->root_ : nullptr), kind_(kind) {
    if (!name.empty()) {
        set_name_id(name);
    }
}

std::string_view Node::tag() const noexcept {
    static constexpr std::array<std::string_view, 6> kTags = {
        "root", "object", "list", "field", "skip", "error",
    };
    return kTags[static_cast<std::size_t>(kind_)];
}

std::string_view Node::name() const noexcept {
    return name_ == kNoName ? std::string_view{} : root_->name_at(name_);
}

void Node::set_name_id(std::string_view name) {
    name_ = name.empty() ? kNoName : root_->name_id(name);
}

std::string_view Node::interned(std::string_view name) const {
    return name.empty() ? std::string_view{} : root_->name_at(root_->name_id(name));
}

void* Node::allocate(std::size_t size, std::size_t alignment) const {
    return root_->arena_->allocate(size, alignment);
}

// ---------------------------------------------------------------- Branch

void Branch::add_error(std::string_view message) {
    emplace_child<ErrorNode>(message);
}

// Children are an array in the arena for growing lists; a full one is copied
// to one twice as big (Root::shrink_children keeps the exact size later).
void Branch::push_child(Node* child) {
    if (child_count_ == child_capacity_) {
        const std::uint32_t capacity = child_capacity_ == 0 ? kFirstChildCapacity : child_capacity_ * 2;
        auto& arena = root().child_arena_;
        if (!arena) {
            arena = std::make_unique<detail::NodeArena>();
        }
        auto* grown = static_cast<Node**>(arena->allocate(capacity * sizeof(Node*), alignof(Node*)));
        std::uninitialized_copy_n(children_, child_count_, grown);
        children_ = grown;
        child_capacity_ = capacity;
    }
    std::construct_at(children_ + child_count_, child);
    ++child_count_;
}

void Branch::erase_child(const Node& child) noexcept {
    const auto all = std::span(children_, child_count_);
    const auto it = std::ranges::find(all, &child);
    if (it != all.end()) {
        std::copy(it + 1, all.end(), it);
        --child_count_;
    }
}

// ---------------------------------------------------------------- Field

std::string FieldPart::type_name() const {
    if (type == FieldType::Bit) {
        return std::format("bit{}", shift);
    }
    return std::string(wwiser::type_name(type));
}

Field::Field(Node* parent, std::size_t offset, FieldType type, std::string_view name, const FieldValue& value)
    : Node(NodeKind::Field, parent, name), place_{static_cast<std::uint32_t>(offset), 0}, type_(type) {
    store(value);
}

std::string Field::type_name() const {
    return std::string(wwiser::type_name(type_));
}

FieldValue Field::value() const {
    switch (value_index_) {
        case kIntValue: return std::bit_cast<std::int64_t>(value_bits_);
        case kUnsignedValue: return value_bits_;
        case kDoubleValue: return std::bit_cast<double>(value_bits_);
        case kTextValue: return root().text(static_cast<std::uint32_t>(value_bits_));
        default: break;
    }
    return FourCC{std::bit_cast<std::array<std::uint8_t, 4>>(static_cast<std::uint32_t>(value_bits_))};
}

// Text values go to the root, the field keeps their number (and reuses it
// when a text is set over a text).
void Field::store(FieldValue value) {
    const auto index = static_cast<std::uint8_t>(value.index());
    if (auto* text = std::get_if<std::string>(&value)) {
        if (value_index_ == kTextValue) {
            root().text(static_cast<std::uint32_t>(value_bits_)) = std::move(*text);
        } else {
            value_bits_ = root().add_text(std::move(*text));
        }
    } else if (const auto* fourcc = std::get_if<FourCC>(&value)) {
        value_bits_ = std::bit_cast<std::uint32_t>(fourcc->bytes);
    } else if (const auto* number = std::get_if<double>(&value)) {
        value_bits_ = std::bit_cast<std::uint64_t>(*number);
    } else if (const auto* unsigned_number = std::get_if<std::uint64_t>(&value)) {
        value_bits_ = *unsigned_number;
    } else {
        value_bits_ = std::bit_cast<std::uint64_t>(std::get<std::int64_t>(value));
    }
    value_index_ = index;
}

std::int64_t Field::int_value() const {
    if (value_index_ == kIntValue) {
        return std::bit_cast<std::int64_t>(value_bits_);
    }
    if (const auto number = as_int(value())) {
        return *number;
    }
    throw Error(std::format("field {} is not an integer", name()));
}

const Formatter* Field::formatter() const noexcept {
    return root().formatter_at(formatter_);
}

Attributes Field::attributes() const {
    const FieldValue current = value();
    Attributes attrs;
    if (place_.offset != 0) {
        attrs.push_back({"offset", std::to_string(place_.offset)});
    }
    attrs.push_back({"type", type_name()});
    attrs.push_back({"name", std::string(name())});
    attrs.push_back({"value", python_str(current)});
    if (const Formatter* format = formatter()) {
        attrs.push_back({"valuefmt", format->format(type_, current)});
    }
    if (type_ == FieldType::Sid || type_ == FieldType::Tid) {
        append_names(attrs);
    }
    return attrs;
}

void Field::append_names(Attributes& attrs) const {
    Names* names = root().names();
    const auto id = as_int(value());
    if (!names || !id) {
        return;
    }
    if (const NameRow* row = names->find(*id, hash_type_)) {
        if (row->hashname && hash_type_ != HashType::None) {
            attrs.push_back({"hashname", *row->hashname});
        }
        if (row->guidname) {
            attrs.push_back({"guidname", *row->guidname});
        }
        if (row->path) {
            attrs.push_back({"path", *row->path});
        }
    }
    if (const auto path = names->object_path(*id); !path.empty()) {
        attrs.push_back({"objpath", std::string(path)});
    }
}

Field& Field::fmt(const Formatter& formatter) {
    formatter_ = root().formatter_id(formatter);
    return *this;
}

Field& Field::fnv(HashType type) noexcept {
    hash_type_ = type;
    return *this;
}

Object& Field::bound_parent() {
    if (parent()->kind() != NodeKind::Object) {
        throw Error(std::format("field {} is not inside an object", name()));
    }
    flags_ |= kSize;
    return static_cast<Object&>(*parent()).bound(int_value());
}

Field& Field::bit(std::string_view name, std::int64_t value, unsigned bit, std::int64_t mask,
                  const Formatter* formatter) {
    if (!formatter && mask > 1) {
        formatter = &formats::hex;
    }
    add_part({interned(name), formatter, mask, FieldType::Bit, static_cast<std::uint8_t>(bit)}, value);
    return *this;
}

Field& Field::part(FieldType type, std::string_view name, unsigned shift, std::int64_t mask,
                   const Formatter* formatter) {
    add_part({interned(name), formatter, mask, type, static_cast<std::uint8_t>(shift)}, int_value());
    return *this;
}

void Field::add_part(const FieldPart& part, std::int64_t value) {
    if (value != int_value()) {
        root().ensure_extra().part_sources[this] = value;  // these bits are read from another field
        flags_ |= kPartSource;
    }
    parts_ = root().part_list_with(parts_, part);
}

std::span<const FieldPart> Field::parts() const noexcept {
    return root().part_list(parts_);
}

std::int64_t Field::part_value(std::size_t index) const {
    const FieldPart& part = parts()[index];
    const std::int64_t value = (flags_ & kPartSource) != 0 ? root().extra_->part_sources.at(this) : int_value();
    return (value >> part.shift) & part.mask;
}

std::optional<std::size_t> Field::find_part(std::string_view name) const noexcept {
    const auto all = parts();
    const auto it = std::ranges::find(all, name, &FieldPart::name);
    return it != all.end() ? std::optional(static_cast<std::size_t>(it - all.begin())) : std::nullopt;
}

void Field::set_value(FieldValue value) {
    if (type_ == FieldType::Gap) {
        throw Error(std::format("{} is a gap, use set_bytes", name()));
    }
    value = detail::normalize_value(type_, std::move(value));
    const auto encoded = detail::encode_value(type_, value, false);  // throws if it doesn't fit
    if (type_ == FieldType::Str && encoded.size() != std::get<std::string>(this->value()).size()) {
        throw Error(std::format("string {} must keep its size", name()));
    }
    store(std::move(value));
}

void Field::set_part(std::size_t index, std::int64_t value) {
    if ((flags_ & kPartSource) != 0) {
        throw Error(std::format("parts of {} are read from another field", name()));
    }
    const FieldPart& part = parts()[index];
    if ((value & ~part.mask) != 0) {
        throw Error(std::format("{} doesn't fit part {} of {}", value, part.name, name()));
    }
    std::int64_t raw = int_value();
    if (raw == -1) {
        raw = 0xFFFFFFFF;  // 32-bit value read as -1
    }
    set_value((raw & ~(part.mask << part.shift)) | (value << part.shift));
}

const std::vector<std::uint8_t>& Field::edited() const {
    return root().extra_->edited_bytes.at(this);
}

std::span<const std::uint8_t> Field::bytes() const {
    if (edited_bytes()) {
        return edited();
    }
    return root().reader().view(place_.offset, place_.size);
}

std::size_t Field::byte_count() const {
    if (edited_bytes()) {
        return edited().size();
    }
    return size();
}

std::vector<std::uint8_t> Field::read_bytes(std::size_t offset, std::size_t size) const {
    if (offset > byte_count() || size > byte_count() - offset) {
        throw Error(std::format("0x{:x} bytes at 0x{:x} are outside {}", size, offset, name()));
    }
    if (edited_bytes()) {
        const auto bytes = std::span(edited()).subspan(offset, size);
        return {bytes.begin(), bytes.end()};
    }
    return size == 0 ? std::vector<std::uint8_t>{} : root().reader().read(place_.offset + offset, size);
}

void Field::set_bytes(std::vector<std::uint8_t> bytes) {
    if (type_ != FieldType::Gap) {
        throw Error(std::format("{} is not a gap", name()));
    }
    store(static_cast<std::int64_t>(bytes.size()));
    root().ensure_extra().edited_bytes[this] = std::move(bytes);
    flags_ |= kEditedBytes;
}

// ---------------------------------------------------------------- FieldRef

std::optional<std::size_t> FieldRef::part_index() const noexcept {
    return is_part() ? std::optional<std::size_t>(part_) : std::nullopt;
}

const FieldPart* FieldRef::part() const noexcept {
    return is_part() ? &field_->parts()[part_] : nullptr;
}

std::string_view FieldRef::name() const noexcept {
    return is_part() ? part()->name : field_->name();
}

FieldType FieldRef::type() const noexcept {
    return is_part() ? part()->type : field_->type();
}

std::string FieldRef::type_name() const {
    return is_part() ? part()->type_name() : field_->type_name();
}

FieldValue FieldRef::value() const {
    return is_part() ? FieldValue{field_->part_value(part_)} : field_->value();
}

std::int64_t FieldRef::int_value() const {
    return is_part() ? field_->part_value(part_) : field_->int_value();
}

const Formatter* FieldRef::formatter() const noexcept {
    return is_part() ? part()->formatter : field_->formatter();
}

HashType FieldRef::hash_type() const noexcept {
    return is_part() ? HashType::None : field_->hash_type();
}

Attributes FieldRef::attributes() const {
    if (!is_part()) {
        return field_->attributes();
    }
    const FieldPart& info = *part();
    const FieldValue current = value();
    Attributes attrs;
    attrs.push_back({"type", info.type_name()});
    attrs.push_back({"name", std::string(info.name)});
    attrs.push_back({"value", python_str(current)});
    if (info.formatter) {
        attrs.push_back({"valuefmt", info.formatter->format(info.type, current)});
    }
    return attrs;
}

void FieldRef::set_value(FieldValue value) const {
    if (!is_part()) {
        field().set_value(std::move(value));
        return;
    }
    const auto bits = as_int(value);
    if (!bits) {
        throw Error(std::format("part {} of {} takes an integer", name(), field_->name()));
    }
    field().set_part(part_, *bits);
}

// ---------------------------------------------------------------- ListRange

ListRange::ListRange(List& list, std::string_view item_name, std::int64_t count) noexcept
    : list_(&list), item_name_(item_name), count_(count < 0 ? 0 : count) {}

Object& ListRange::Iterator::operator*() const {
    return range_->list_->item(static_cast<std::size_t>(index_), range_->item_name_);
}

std::vector<Object*> ListRange::preload() {
    std::vector<Object*> items;
    for (Object& item : *this) {
        items.push_back(&item);
    }
    return items;
}

// ---------------------------------------------------------------- Object

Object::Object(Node* parent, std::string_view name, std::optional<std::size_t> index)
    : Branch(NodeKind::Object, parent, name), index_(index ? static_cast<std::uint32_t>(*index) : kNone) {}

std::int64_t Object::own_bound() const noexcept {
    if (bound_end_ == kWide) {
        const auto* extra = root().extra_.get();
        if (!extra) {
            return kNoMax;
        }
        const auto found = extra->wide_bounds.find(this);
        return found != extra->wide_bounds.end() ? found->second : kNoMax;
    }
    return bound_end_ == kNone ? kNoMax : bound_end_;
}

std::int64_t Object::current_max() const noexcept {
    for (const Node* node = this; node; node = node->parent()) {
        if (node->kind() == NodeKind::Object) {
            if (const auto bound = static_cast<const Object&>(*node).own_bound(); bound != kNoMax) {
                return bound;
            }
        }
    }
    return kNoMax;
}

std::optional<std::size_t> Object::index() const noexcept {
    if (index_ == kNone) {
        return std::nullopt;
    }
    return index_;
}

std::optional<std::int64_t> Object::max_offset() const noexcept {
    const auto max = current_max();
    if (max == kNoMax) {
        return std::nullopt;
    }
    return max;
}

std::optional<std::size_t> Object::bound_end() const noexcept {
    const auto end = own_bound();
    if (end < 0 || end >= kNone) {
        return std::nullopt;  // none, or a broken size
    }
    return static_cast<std::size_t>(end);
}

Attributes Object::attributes() const {
    Attributes attrs;
    attrs.push_back({"name", std::string(name())});
    if (const auto number = index()) {
        attrs.push_back({"index", std::to_string(*number)});
    }
    return attrs;
}

Reader& Object::reader() const noexcept {
    return root().reader();
}

Field* Object::find_last_field() const noexcept {
    const auto all = children();
    const auto last = std::ranges::find(all.rbegin(), all.rend(), NodeKind::Field, &Node::kind);
    return last != all.rend() ? static_cast<Field*>(*last) : nullptr;
}

FieldValue Object::lastval() const {
    const Field* last = find_last_field();
    return last ? last->value() : FieldValue{};
}

std::int64_t Object::last_int() const {
    if (const auto number = as_int(lastval())) {
        return *number;
    }
    throw Error(std::format("last value of {} is not an integer", name()));
}

Field& Object::last_field() const {
    Field* last = find_last_field();
    if (!last) {
        throw Error(std::format("{} has no field yet", name()));
    }
    return *last;
}

void Object::fail(std::string message) const {
    root().count_error();
    throw ParseError(std::move(message));
}

std::size_t Object::position() const noexcept {
    return reader().position();
}

std::uint32_t Object::peek32() {
    const auto value = reader().u32();
    reader().skip(-4);
    return value;
}

Field& Object::read_field(FieldType type, std::string_view name, std::int64_t size) {
    const std::size_t offset = reader().position();
    if (const auto max = current_max(); max != kNoMax) {
        const std::int64_t read_size = size != 0 ? size : nominal_size(type);
        if (static_cast<std::int64_t>(offset) + read_size > max) {
            fail(std::format("error reading past object (offset {:08x} + read {:x})", offset, read_size));
        }
    }

    const FieldValue value = read_value(type, size);
    Field& field = emplace_child<Field>(offset, type, name, value);
    field.place_.size = static_cast<std::uint32_t>(reader().position() - offset);
    return field;
}

FieldValue Object::read_value(FieldType type, std::int64_t size) {
    Reader& r = reader();
    switch (type) {
        case FieldType::FourCC: return r.fourcc();
        case FieldType::S64: return r.s64();
        case FieldType::U64: return r.u64();
        case FieldType::S32: return std::int64_t{r.s32()};
        case FieldType::U32:
        case FieldType::Sid:
        case FieldType::Tid: return read_id(r);
        case FieldType::S16: return std::int64_t{r.s16()};
        case FieldType::U16: return std::int64_t{r.u16()};
        case FieldType::S8: return std::int64_t{r.s8()};
        case FieldType::U8: return std::int64_t{r.u8()};
        case FieldType::F32: return static_cast<double>(r.f32());
        case FieldType::D64: return r.d64();
        case FieldType::Uni: return read_union(r);
        case FieldType::Var: return read_var(r);
        case FieldType::Stz: return read_zero_terminated(r);
        case FieldType::Str:
            if (size > kMaxStringSize) {
                fail(std::format("unlikely string size {}", size));
            }
            if (size < 0) {
                throw ReaderError(std::format("can't read string of size {}", size));
            }
            return r.str(static_cast<std::size_t>(size));
        case FieldType::Gap:
            if (size < 0) {
                throw ReaderError(std::format("can't skip {} bytes", size));
            }
            r.gap(static_cast<std::size_t>(size));
            return size;
        case FieldType::Bit: break;
    }
    throw Error(std::format("can't read field type {}", wwiser::type_name(type)));
}

ListRange Object::list(std::string_view name, std::string_view item_name, std::int64_t count) {
    List& list = emplace_child<List>(name);
    if (count > kMaxListCount) {
        fail(std::format("unlikely count {}", count));
    }
    return ListRange(list, interned(item_name), count);
}

ListRange Object::list(std::string_view name, std::string_view item_name, Field& count) {
    if (count.parent() != this) {
        throw Error(std::format("count of {} is not a field of {}", name, this->name()));
    }
    auto range = list(name, item_name, count.int_value());
    static_cast<List&>(*children().back()).count_field_ = &count;
    return range;
}

Object& Object::node(std::string_view name) {
    return emplace_child<Object>(name);
}

Object& Object::bound(std::int64_t size_left) {
    const auto offset = static_cast<std::int64_t>(reader().position());
    const auto end = offset + size_left;
    if (const auto max = current_max(); max != kNoMax && max < end) {
        fail(std::format("object max size 0x{:x} + 0x{:x} over parent 0x{:x}", offset, size_left, max));
    }
    if (end >= 0 && end < kWide) {
        bound_end_ = static_cast<std::uint32_t>(end);
    } else {
        bound_end_ = kWide;  // a broken size; the reads past it fail all the same
        root().ensure_extra().wide_bounds[this] = end;
    }
    return *this;
}

Object& Object::consume() {
    const auto max = current_max();
    if (max == kNoMax) {
        throw Error("consume without size");
    }
    const auto offset = reader().position();
    const auto to_skip = max - static_cast<std::int64_t>(offset);
    if (to_skip == 0) {
        return *this;
    }
    if (to_skip < 0) {
        throw Error(std::format("wrong consume: offset={:x}, omax={:x}, to_skip={:x}", offset, max, to_skip));
    }
    reader().gap(static_cast<std::size_t>(to_skip));
    emplace_child<SkipNode>(offset, static_cast<std::size_t>(to_skip));
    root().count_skip();
    return *this;
}

// ---------------------------------------------------------------- List

List::List(Node* parent, std::string_view name) : Branch(NodeKind::List, parent, name) {}

Attributes List::attributes() const {
    return {{"name", std::string(name())}, {"count", std::to_string(children().size())}};
}

Object& List::item(std::size_t index, std::string_view item_name) {
    if (index < children().size()) {
        return static_cast<Object&>(*children()[index]);
    }
    return emplace_child<Object>(item_name, index);
}

// ---------------------------------------------------------------- SkipNode, ErrorNode

SkipNode::SkipNode(Node* parent, std::size_t offset, std::size_t size) noexcept
    : Node(NodeKind::Skip, parent),
      offset_(static_cast<std::uint32_t>(offset)),
      size_(static_cast<std::uint32_t>(size)) {}

Attributes SkipNode::attributes() const {
    return {{"offset", std::to_string(offset_)}, {"size", std::to_string(size_)}};
}

ErrorNode::ErrorNode(Node* parent, std::string_view message)
    : Node(NodeKind::Error, parent), message_(root().add_text(std::string(message))) {}

const std::string& ErrorNode::message() const noexcept {
    return root().text(message_);
}

Attributes ErrorNode::attributes() const {
    return {{"message", message()}};
}

// ---------------------------------------------------------------- Root

Root::Root(std::unique_ptr<Reader> reader, std::string filename, std::string path)
    : Branch(NodeKind::Root, nullptr),
      arena_(std::make_unique<detail::NodeArena>()),
      reader_(std::move(reader)),
      filename_(std::move(filename)),
      path_(std::move(path)) {
    root_ = this;
    if (reader_->size() > kMaxBankSize) {
        throw ReaderError(std::format("{} is 4 GB or more, banks can't be that big", filename_));
    }
}

Root::~Root() = default;

Attributes Root::attributes() const {
    return {{"filename", filename_}, {"path", path_}, {"version", std::to_string(version_)}};
}

Object& Root::node(std::string_view name) {
    return emplace_child<Object>(name);
}

void Root::shrink_children() {
    std::vector<Branch*> all;
    std::vector<Branch*> stack{this};
    std::size_t total_children = 0;
    while (!stack.empty()) {
        Branch& branch = *stack.back();
        stack.pop_back();
        all.push_back(&branch);
        total_children += branch.child_count_;
        for (Node* child : branch.children()) {
            if (child->kind() <= NodeKind::List) {
                stack.push_back(static_cast<Branch*>(child));
            }
        }
    }
    Node** cursor = total_children != 0
                        ? static_cast<Node**>(arena_->allocate_exact(total_children * sizeof(Node*), alignof(Node*)))
                        : nullptr;
    for (Branch* branch : all) {
        const std::uint32_t count = branch->child_count_;
        if (count != 0) {
            std::uninitialized_copy_n(branch->children_, count, cursor);
            branch->children_ = cursor;
            cursor += count;
        } else {
            branch->children_ = nullptr;
        }
        branch->child_capacity_ = count;
    }
    child_arena_.reset();
}

std::string Root::bank_name() const {
    std::string name = filename_;
    if (const auto slash = name.find_last_of("/\\"); slash != std::string::npos) {
        name = name.substr(slash + 1);
    }
    for (const std::string_view extension : {".bnk", ".sbnk"}) {
        if (const auto pos = name.find(extension); pos != std::string::npos && pos > 0) {
            return name.substr(0, pos);
        }
    }
    return name;
}

void Root::set_version(std::uint32_t version) {
    version_ = version;
    defs_ = Defs(version);
}

bool Root::big_endian() const noexcept {
    return reader_->big_endian();
}

std::uint32_t Root::name_id(std::string_view name) {
    return shared_pools().name_id(name);
}

std::string_view Root::name_at(std::uint32_t id) const noexcept {
    return shared_pools().name_at(id);
}

std::uint32_t Root::add_text(std::string text) {
    auto& texts = ensure_extra().texts;
    texts.push_back(std::move(text));
    return static_cast<std::uint32_t>(texts.size() - 1);
}

std::string& Root::text(std::uint32_t id) noexcept {
    return extra_->texts[id];
}

const std::string& Root::text(std::uint32_t id) const noexcept {
    return extra_->texts[id];
}

std::uint16_t Root::formatter_id(const Formatter& formatter) {
    return shared_pools().formatter_id(formatter);
}

const Formatter* Root::formatter_at(std::uint16_t id) const noexcept {
    return shared_pools().formatter_at(id);
}

std::uint16_t Root::part_list_with(std::uint16_t list, const FieldPart& part) {
    return shared_pools().part_list_with(list, part);
}

std::span<const FieldPart> Root::part_list(std::uint16_t id) const noexcept {
    return shared_pools().part_list(id);
}

void Root::remove_node(Node& node) {
    if (&node.root() != this || !node.parent()) {
        throw Error("remove_node: the node is not part of this bank");
    }
    for (const detail::Piece& piece : detail::sorted_pieces(node)) {
        removals_.push_back({piece.offset, piece.size});
    }
    std::erase_if(insertions_,
                  [&node](const Insertion& insertion) { return detail::is_within(insertion.container, node); });
    if (node.kind() == NodeKind::Field) {
        unlink_count(static_cast<Field&>(node));
    }
    drop_edited_bytes(node);

    auto& parent = static_cast<Branch&>(*node.parent());
    parent.erase_child(node);  // its memory stays in the arena until the bank is closed
    node.parent_ = nullptr;

    if (parent.kind() == NodeKind::List) {
        auto& list = static_cast<List&>(parent);
        if (Field* count = list.count_field()) {
            count->set_value(count->int_value() - 1);
        }
        renumber_items(list);
    }
}

void Root::insert_bytes(std::size_t offset, const Node& container, std::vector<std::uint8_t> bytes, std::string label) {
    if (&container.root() != this) {
        throw Error("insert_bytes: the container is not part of this bank");
    }
    if (offset > reader_->size()) {
        throw Error(std::format("insert_bytes: offset 0x{:x} is past the end of the bank", offset));
    }
    insertions_.push_back({offset, &container, std::move(bytes), std::move(label)});
}

void Root::renumber_items(List& list) {
    std::uint32_t index = 0;
    for (Node* child : list.children()) {
        if (child->kind() == NodeKind::Object) {
            static_cast<Object&>(*child).index_ = index++;
        }
    }
}

// A removed field can't stay the count of a list.
void Root::unlink_count(const Field& field) {
    for (Node* sibling : field.parent()->children()) {
        if (sibling->kind() == NodeKind::List) {
            auto& list = static_cast<List&>(*sibling);
            if (list.count_field_ == &field) {
                list.count_field_ = nullptr;
            }
        }
    }
}

void Root::drop_edited_bytes(const Node& removed) {
    if (!extra_) {
        return;
    }
    std::erase_if(extra_->edited_bytes, [&removed](const auto& entry) { return detail::is_within(entry.first, removed); });
}

void Root::add_string(std::string text) {
    if (!text.empty()) {
        strings_.push_back(std::move(text));
    }
}

}  // namespace wwiser
