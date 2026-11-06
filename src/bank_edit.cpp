#include "layout.h"
#include "pieces.h"
#include "tree_access.h"

#include <wwiser/bank_edit.h>
#include <wwiser/errors.h>
#include <wwiser/finder.h>
#include <wwiser/hierarchy.h>
#include <wwiser/parser.h>
#include <wwiser/reader.h>
#include <wwiser/writer.h>

#include <algorithm>
#include <format>
#include <optional>
#include <string_view>

namespace wwiser {
namespace {

using detail::editable;

constexpr std::string_view kChildLabel = "child";
constexpr std::int64_t kPrefetchBit = 0x02;  // AkMediaInformation uSourceBits: bPrefetch

void set_if_present(Object& object, std::string_view name, std::int64_t value) {
    if (Field* field = find_field(object, name)) {
        field->set_value(value);
    }
}

std::vector<Object*> items_of(const List& list) {
    std::vector<Object*> items;
    for (const auto& child : list.children()) {
        if (child->kind() == NodeKind::Object) {
            items.push_back(static_cast<Object*>(child));
        }
    }
    return items;
}

List& list_of(const Object& item) {
    Node* parent = item.parent();
    if (!parent || parent->kind() != NodeKind::List) {
        throw Error(std::format("{} is not a list item", item.name()));
    }
    return static_cast<List&>(*parent);
}

Field& count_of(const List& list) {
    Field* count = list.count_field();
    if (!count) {
        throw Error(std::format("the count of {} isn't stored in a field", list.name()));
    }
    return *count;
}

void add_to_count(Field& count, std::int64_t delta) {
    count.set_value(count.int_value() + delta);
}

List& hirc_list(Root& bank) {
    const Node* chunk = detail::direct_child(bank, NodeKind::Object, "HircChunk");
    const Node* list = chunk ? detail::direct_child(*chunk, NodeKind::List, "listLoadedItem") : nullptr;
    if (!list) {
        throw Error(std::format("{} has no HIRC chunk", bank.filename()));
    }
    return editable(static_cast<const List&>(*list));
}

const Field& hirc_id_field(const Object& object) {
    const Field* id = Hierarchy::id_field(object);
    if (!id) {
        throw Error(std::format("{} has no id", object.name()));
    }
    return *id;
}

// eHircType (u8, or u32 up to v48) and dwSectionSize must describe the bytes.
void check_hirc_bytes(const Root& bank, std::span<const std::uint8_t> bytes) {
    const std::size_t header = bank.version() <= 48 ? 8 : 5;
    if (bytes.size() < header + 4) {
        throw Error("HIRC object bytes are too short");
    }
    Reader reader(std::vector<std::uint8_t>(bytes.begin() + header - 4, bytes.begin() + header));
    reader.set_big_endian(bank.big_endian());
    if (reader.u32() != bytes.size() - header) {
        throw Error("dwSectionSize of the HIRC object doesn't match its bytes");
    }
}

// ---------------------------------------------------------------- children

Object& children_of(Object& object) {
    Object* children = find_object(object, "Children");
    if (!children) {
        throw Error(std::format("{} has no Children", object.name()));
    }
    return *children;
}

Field& child_count(Object& children) {
    const Field* count = direct_field(children, "ulNumChilds");
    if (!count) {
        throw Error("Children without ulNumChilds");
    }
    return editable(*count);
}

std::vector<Field*> child_fields(const Object& children) {
    std::vector<Field*> fields;
    for (const auto& child : children.children()) {
        if (child->kind() == NodeKind::Field && child->name() == "ulChildID") {
            fields.push_back(static_cast<Field*>(child));
        }
    }
    return fields;
}

// Wwise compares ids as unsigned (0xFFFFFFFF is kept as -1).
std::uint32_t id_key(std::int64_t id) noexcept {
    return static_cast<std::uint32_t>(id);
}

std::uint32_t decode_u32(const Root& bank, std::span<const std::uint8_t> bytes) {
    Reader reader(std::vector<std::uint8_t>(bytes.begin(), bytes.begin() + 4));
    reader.set_big_endian(bank.big_endian());
    return reader.u32();
}

// Children added and not yet rebuilt.
std::vector<std::int64_t> pending_children(const Root& bank, const Object& children) {
    std::vector<std::int64_t> ids;
    for (const Insertion& insertion : bank.insertions()) {
        if (insertion.container == &children && insertion.label == kChildLabel) {
            ids.push_back(decode_u32(bank, insertion.bytes));
        }
    }
    return ids;
}

// Re-adds the pending children, each before the first stored child with a
// bigger id, so the list stays sorted.
void insert_children(Root& bank, Object& children, std::vector<std::int64_t> ids) {
    std::erase_if(bank.insertions(), [&children](const Insertion& insertion) {
        return insertion.container == &children && insertion.label == kChildLabel;
    });
    std::ranges::sort(ids, {}, id_key);
    const auto stored = child_fields(children);
    for (const std::int64_t id : ids) {
        const auto next =
            std::ranges::find_if(stored, [id](const Field* field) { return id_key(field->int_value()) > id_key(id); });
        const auto offset = next != stored.end() ? (*next)->offset() : detail::position_after(bank, children);
        bank.insert_bytes(offset, children, encode_field(bank, FieldType::Tid, id), std::string(kChildLabel));
    }
}

// ---------------------------------------------------------------- props

struct PropLayout {
    FieldType id_type;
    bool float_values;  // AkPropBundle<float...>
    bool ranged;        // AkPropBundle<RANGED_MODIFIERS<...>>: a min and a max per prop
};

PropLayout prop_layout(const Object& bundle) {
    const std::string_view name = bundle.name();
    if (!name.starts_with("AkPropBundle<")) {
        throw Error(std::format("{} is not a supported prop bundle", name));
    }
    const bool u16_ids = name.find("unsigned short") != std::string_view::npos;
    return {u16_ids ? FieldType::U16 : FieldType::U8, name.starts_with("AkPropBundle<float"),
            name.find("RANGED_MODIFIERS") != std::string_view::npos};
}

// The value of a prop: pValue, or min and max of a ranged one (`value` to `last`).
struct PropItem {
    Object* item;
    Field* id;
    Field* value;
    Field* last;
};

std::vector<PropItem> prop_items(const List& props, const PropLayout& layout) {
    std::vector<PropItem> items;
    for (Object* item : items_of(props)) {
        const Field* id = direct_field(*item, "pID");
        const Field* value = direct_field(*item, layout.ranged ? "min" : "pValue");
        const Field* last = layout.ranged ? direct_field(*item, "max") : value;
        if (!id || !value || !last) {
            throw Error(std::format("prop bundle item without pID / {}", layout.ranged ? "min, max" : "pValue"));
        }
        items.push_back({item, &editable(*id), &editable(*value), &editable(*last)});
    }
    return items;
}

std::vector<std::uint8_t> prop_value_bytes(const Root& bank, const PropLayout& layout, const FieldValue& value) {
    if (const auto* real = std::get_if<double>(&value)) {
        return encode_field(bank, FieldType::F32, *real);
    }
    const auto number = as_int(value);
    if (!number) {
        throw Error("a prop value must be a number");
    }
    if (layout.float_values) {
        return encode_field(bank, FieldType::F32, static_cast<double>(*number));
    }
    return encode_field(bank, FieldType::U32, *number);
}

std::size_t field_end(const Field& field) {
    return field.offset() + field.size();
}

constexpr std::string_view kPropIdLabel = "pID";
constexpr std::string_view kPropValueLabel = "pValue";

struct PendingProp {
    std::int64_t id;
    std::vector<std::uint8_t> value;
};

bool is_pending_prop(const Insertion& insertion, const List& props) {
    return insertion.container == &props && (insertion.label == kPropIdLabel || insertion.label == kPropValueLabel);
}

// Props added and not yet rebuilt: ids and values in the same order.
std::vector<PendingProp> pending_props(const Root& bank, const List& props, const PropLayout& layout) {
    std::vector<PendingProp> pending;
    std::size_t values = 0;
    for (const Insertion& insertion : bank.insertions()) {
        if (insertion.container != &props) {
            continue;
        }
        if (insertion.label == kPropIdLabel) {
            Reader reader(insertion.bytes);
            reader.set_big_endian(bank.big_endian());
            pending.push_back({layout.id_type == FieldType::U16 ? reader.u16() : reader.u8(), {}});
        } else if (insertion.label == kPropValueLabel) {
            pending.at(values++).value = insertion.bytes;
        }
    }
    return pending;
}

// Re-adds the pending props into both arrays (ids, then values), each before
// the first stored prop with a bigger id, so the bundle stays sorted.
void insert_props(Root& bank, List& props, const PropLayout& layout, std::vector<PendingProp> pending) {
    std::erase_if(bank.insertions(),
                  [&props](const Insertion& insertion) { return is_pending_prop(insertion, props); });
    std::ranges::sort(pending, {}, &PendingProp::id);
    const auto items = prop_items(props, layout);
    const auto offsets = [&](std::int64_t id) {
        const auto next = std::ranges::find_if(items, [id](const PropItem& item) { return item.id->int_value() > id; });
        if (next != items.end()) {
            return std::pair(next->id->offset(), next->value->offset());
        }
        if (!items.empty()) {
            return std::pair(field_end(*items.back().id), field_end(*items.back().last));
        }
        const auto start = detail::position_before(props);
        return std::pair(start, start);
    };
    for (const PendingProp& prop : pending) {
        bank.insert_bytes(offsets(prop.id).first, props, encode_field(bank, layout.id_type, prop.id),
                          std::string(kPropIdLabel));
    }
    for (const PendingProp& prop : pending) {
        bank.insert_bytes(offsets(prop.id).second, props, prop.value, std::string(kPropValueLabel));
    }
}

// The DATA payload of `bank` kept on disk, if it wasn't edited: where it
// lies in the bank written.
std::optional<DiskBytes> written_payload(const Root& bank) {
    const auto& disk = bank.reader().disk();
    const Field* payload = detail::media_chunks(bank).payload;
    if (!disk || !payload || payload->edited_bytes() || payload->offset() != disk->offset ||
        payload->size() != disk->size) {
        return std::nullopt;
    }
    auto moved = *disk;
    moved.offset = detail::written_offset(bank, payload, nullptr);
    return moved;
}

}  // namespace

BankImage::BankImage(const Root& bank)
    : bytes_(std::make_unique<Reader>(write_bank(bank))),
      filename_(bank.filename()),
      path_(bank.path()),
      xorpad_(bank.reader().xorpad().begin(), bank.reader().xorpad().end()),
      names_(bank.shared_names()) {
    if (auto payload = written_payload(bank)) {
        bytes_->keep_on_disk(std::move(*payload));
    }
}

BankImage::~BankImage() = default;

std::unique_ptr<Root> BankImage::parse() const {
    ParseOptions options;
    if (!xorpad_.empty()) {
        options.xorpad = xorpad_;
    }
    auto root = parse_reader(bytes_->copy(), filename_, path_, options);
    root->set_names(names_);
    return root;
}

std::size_t BankImage::memory_size() const noexcept {
    return bytes_->memory_size();
}

bool BankImage::same_bytes(const BankImage& other) const {
    const Reader& a = *bytes_;
    const Reader& b = *other.bytes_;
    const std::size_t size = a.size();
    if (size != b.size()) {
        return false;
    }
    const auto& disk = a.disk();
    const auto& other_disk = b.disk();
    const bool same_disk = disk && other_disk && disk->offset == other_disk->offset && disk->size == other_disk->size &&
                           disk->file == other_disk->file && disk->file_offset == other_disk->file_offset &&
                           disk->file_time == other_disk->file_time;
    if (!same_disk) {
        return std::ranges::equal(a.read(0, size), b.read(0, size));
    }
    const std::size_t end = disk->offset + disk->size;
    return std::ranges::equal(a.view(0, disk->offset), b.view(0, disk->offset)) &&
           std::ranges::equal(a.view(end, size - end), b.view(end, size - end));
}

const std::optional<DiskBytes>& BankImage::disk() const noexcept {
    return bytes_->disk();
}

void BankImage::load_from_disk() {
    bytes_->load_from_disk();
}

std::unique_ptr<Root> rebuild(const Root& bank) {
    return BankImage(bank).parse();
}

// ---------------------------------------------------------------- list items

void insert_item(List& list, std::size_t index, std::vector<std::uint8_t> bytes) {
    Field& count = count_of(list);
    Root& bank = list.root();
    const auto items = items_of(list);
    std::size_t offset = 0;
    if (index < items.size()) {
        offset = detail::position_of(bank, *items[index]);
    } else if (!items.empty()) {
        offset = detail::position_after(bank, *items.back());
    } else {
        offset = detail::position_before(list);
    }
    bank.insert_bytes(offset, list, std::move(bytes), "item");
    add_to_count(count, 1);
}

void remove_item(Object& item) {
    count_of(list_of(item));  // must be updatable
    item.root().remove_node(item);
}

// ---------------------------------------------------------------- HIRC

Object* find_hirc_object(Root& bank, std::int64_t id) {
    for (const Object* item : hirc_items(bank)) {
        if (Hierarchy::id(*item) == id) {
            return &editable(*item);
        }
    }
    return nullptr;
}

bool remove_hirc_object(Root& bank, std::int64_t id) {
    Object* object = find_hirc_object(bank, id);
    if (!object) {
        return false;
    }
    remove_item(*object);
    return true;
}

void insert_hirc_object(Root& bank, std::vector<std::uint8_t> bytes, const Object* before) {
    check_hirc_bytes(bank, bytes);
    List& list = hirc_list(bank);
    const auto items = items_of(list);
    std::size_t index = items.size();
    if (before) {
        const auto it = std::ranges::find(items, before);
        if (it == items.end()) {
            throw Error("insert_hirc_object: `before` is not a HIRC object of this bank");
        }
        index = static_cast<std::size_t>(it - items.begin());
    }
    insert_item(list, index, std::move(bytes));
}

std::vector<std::uint8_t> copy_hirc_object(const Object& source, std::int64_t new_id) {
    const Root& bank = source.root();
    auto bytes = node_bytes(source);
    // eHircType and dwSectionSize before the id keep their size
    const Field& id = hirc_id_field(source);
    const auto start = detail::contiguous_extent(bank, source)->start;
    const auto encoded = encode_field(bank, id.type(), new_id);
    std::ranges::copy(encoded, bytes.begin() + static_cast<std::ptrdiff_t>(id.offset() - start));
    return bytes;
}

bool add_child(Object& object, std::int64_t child_id) {
    Object& children = children_of(object);
    Root& bank = object.root();
    auto pending = pending_children(bank, children);
    const auto stored = child_fields(children);
    const bool present =
        std::ranges::any_of(
            stored, [child_id](const Field* field) { return id_key(field->int_value()) == id_key(child_id); }) ||
        std::ranges::count(pending, child_id, id_key) > 0;
    if (present) {
        return false;
    }
    pending.push_back(child_id);
    insert_children(bank, children, std::move(pending));
    add_to_count(child_count(children), 1);
    return true;
}

bool remove_child(Object& object, std::int64_t child_id) {
    Object& children = children_of(object);
    Root& bank = object.root();
    const auto stored = child_fields(children);
    const auto field = std::ranges::find_if(
        stored, [child_id](const Field* field) { return id_key(field->int_value()) == id_key(child_id); });
    if (field != stored.end()) {
        bank.remove_node(**field);
    } else {
        auto pending = pending_children(bank, children);
        if (std::erase_if(pending, [child_id](std::int64_t id) { return id_key(id) == id_key(child_id); }) == 0) {
            return false;
        }
        insert_children(bank, children, std::move(pending));
    }
    add_to_count(child_count(children), -1);
    return true;
}

// ---------------------------------------------------------------- props

namespace {

// Sets the value bytes of a prop (`set` for a stored one), adding it if missing.
template <typename SetStored>
bool set_prop_bytes(Object& bundle, const PropLayout& layout, std::int64_t prop_id, std::vector<std::uint8_t> bytes,
                    SetStored set) {
    const Node* props_node = detail::direct_child(bundle, NodeKind::List, "pProps");
    if (!props_node) {
        throw Error(std::format("{} has no pProps", bundle.name()));
    }
    List& props = editable(static_cast<const List&>(*props_node));
    for (const PropItem& item : prop_items(props, layout)) {
        if (item.id->int_value() == prop_id) {
            set(item);
            return false;
        }
    }

    Root& bank = bundle.root();
    auto pending = pending_props(bank, props, layout);
    const auto it = std::ranges::find(pending, prop_id, &PendingProp::id);
    if (it != pending.end()) {
        it->value = std::move(bytes);
        insert_props(bank, props, layout, std::move(pending));
        return false;
    }
    pending.push_back({prop_id, std::move(bytes)});
    insert_props(bank, props, layout, std::move(pending));
    add_to_count(count_of(props), 1);
    return true;
}

}  // namespace

bool set_prop(Object& bundle, std::int64_t prop_id, const FieldValue& value) {
    const auto layout = prop_layout(bundle);
    if (layout.ranged) {
        throw Error(std::format("{} keeps ranges: use set_prop_range", bundle.name()));
    }
    return set_prop_bytes(bundle, layout, prop_id, prop_value_bytes(bundle.root(), layout, value),
                          [&value](const PropItem& item) { item.value->set_value(value); });
}

bool set_prop_range(Object& bundle, std::int64_t prop_id, const FieldValue& min, const FieldValue& max) {
    const auto layout = prop_layout(bundle);
    if (!layout.ranged) {
        throw Error(std::format("{} keeps no ranges: use set_prop", bundle.name()));
    }
    auto bytes = prop_value_bytes(bundle.root(), layout, min);
    const auto top = prop_value_bytes(bundle.root(), layout, max);
    bytes.insert(bytes.end(), top.begin(), top.end());
    return set_prop_bytes(bundle, layout, prop_id, std::move(bytes), [&](const PropItem& item) {
        item.value->set_value(min);
        item.last->set_value(max);
    });
}

// ---------------------------------------------------------------- sources

void set_source_media(Object& source, std::int64_t media_id, MediaStorage storage, std::size_t in_memory_size) {
    Field* stream = find_field(source, "StreamType");
    if (!stream) {
        throw Error(std::format("{} has no StreamType", source.name()));
    }
    stream->set_value(stream_type(source.root().version(), storage));
    set_if_present(source, "sourceID", media_id);
    set_if_present(source, "uFileID", media_id);  // older banks
    set_if_present(source, "uInMemoryMediaSize", static_cast<std::int64_t>(in_memory_size));
    if (Field* bits = find_field(source, "uSourceBits"); bits && storage != MediaStorage::Prefetch) {
        bits->set_value(bits->int_value() & ~kPrefetchBit);
    }
}

}  // namespace wwiser
