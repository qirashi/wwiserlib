#pragma once

#include <wwiser/defs.h>
#include <wwiser/format.h>
#include <wwiser/value.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

// Bank tree. Every value read from a bank becomes a Field with its
// name, type, offset and size, so the tree describes itself: dumps, lookups and
// writing walk this description instead of per-structure code.
//
// Structural edits (bank_edit.h) are kept in the Root: removed nodes leave
// the tree at once and their bytes are left out on write; inserted bytes are
// written at their place but appear in the tree only after rebuild().
//
// The tree is compact, big games have millions of fields: nodes live in an
// arena of their Root and are freed with it; names, texts, formatters, parts
// and edited bytes are kept once in the Root, nodes hold their numbers.
// Parts of a value (bit flags) aren't nodes: FieldRef reads them.

namespace wwiser {

class Names;
class Reader;
class Root;
class Object;

enum class NodeKind : std::uint8_t { Root, Object, List, Field, Skip, Error };

// Category of an ID hashed from a name, used to resolve names.
enum class HashType : std::uint8_t {
    Default,
    None,
    Bank,
    Language,
    Event,
    Bus,
    Sfx,
    Trigger,
    AcousticTexture,
    BaseGameVariable,
    GameVariable,
    Variable,
    Value,
    Unknown,
};

struct Attribute {
    std::string_view key;
    std::string value;
};
using Attributes = std::vector<Attribute>;

class Node {
public:
    Node(const Node&) = delete;
    Node& operator=(const Node&) = delete;

    NodeKind kind() const noexcept { return kind_; }
    std::string_view tag() const noexcept;  // "root", "object", "list", ...
    Node* parent() const noexcept { return parent_; }
    Root& root() const noexcept { return *root_; }
    // Empty for fields, skips and errors: only the root, objects and lists have children.
    std::span<Node* const> children() const noexcept;

    std::string_view name() const noexcept;
    Attributes attributes() const;  // those of its kind (Field::attributes...)

protected:
    static constexpr std::uint32_t kNoName = 0xFFFFFFFF;

    // No virtual functions: a table pointer in each of millions of nodes.
    // Nodes are not destroyed one by one (Branch::emplace_child), only the Root.
    Node(NodeKind kind, Node* parent, std::string_view name = {});
    ~Node() = default;

    void set_name_id(std::string_view name);
    std::string_view interned(std::string_view name) const;         // the same text, kept by the root
    void* allocate(std::size_t size, std::size_t alignment) const;  // in the arena of the root

private:
    friend class Root;

    Node* parent_;
    Root* root_;
    std::uint32_t name_ = kNoName;  // in Root::name_at
    NodeKind kind_;
};

// A node with children: the root, objects and lists.
class Branch : public Node {
public:
    void add_error(std::string_view message);

protected:
    using Node::Node;

    // Nodes are created in the arena of the root and never destroyed one by
    // one, so they hold nothing that needs a destructor.
    template <class T, class... Args>
    T& emplace_child(Args&&... args) {
        static_assert(std::is_trivially_destructible_v<T>, "arena nodes are never destroyed individually");
        T* child = new (allocate(sizeof(T), alignof(T))) T(this, std::forward<Args>(args)...);
        push_child(child);
        return *child;
    }

private:
    friend class Node;
    friend class Root;

    void push_child(Node* child);
    void erase_child(const Node& child) noexcept;

    Node** children_ = nullptr;  // in an arena of the root (Root::shrink_children)
    std::uint32_t child_count_ = 0;
    std::uint32_t child_capacity_ = 0;
};

inline std::span<Node* const> Node::children() const noexcept {
    if (kind_ > NodeKind::List) {
        return {};
    }
    const auto& branch = static_cast<const Branch&>(*this);
    return {branch.children_, branch.child_count_};
}

// A part of a field's value, (value >> shift) & mask: bit flags, split
// values. Parts aren't nodes; the field keeps their description in its root.
struct FieldPart {
    std::string_view name;  // kept by the root
    const Formatter* formatter = nullptr;
    std::int64_t mask = 1;
    FieldType type = FieldType::Bit;
    std::uint8_t shift = 0;

    std::string type_name() const;  // "bit3" for bits, else the name of the type
    friend bool operator==(const FieldPart&, const FieldPart&) = default;
};

// A primitive member read from the bank.
class Field final : public Node {
public:
    Field(Node* parent, std::size_t offset, FieldType type, std::string_view name, const FieldValue& value);

    Attributes attributes() const;

    std::size_t offset() const noexcept { return place_.offset; }
    std::size_t size() const noexcept { return place_.size; }  // bytes in the bank
    FieldType type() const noexcept { return type_; }
    std::string type_name() const;
    FieldValue value() const;
    std::int64_t int_value() const;
    const Formatter* formatter() const noexcept;
    HashType hash_type() const noexcept { return hash_type_; }

    Field& fmt(const Formatter& formatter);
    Field& fnv(HashType type) noexcept;
    Object& bound_parent();                                          // this value is the parent's remaining size
    bool is_size() const noexcept { return (flags_ & kSize) != 0; }  // set by bound_parent()
    Node& up() const noexcept { return *parent(); }

    // Parts of the value, described while parsing (FieldRef reads them like fields).
    // bit() takes the bits of `value`, usually the field's own (a few are
    // read from another field); a part edited in the field is taken from it.
    Field& bit(std::string_view name, std::int64_t value, unsigned bit, std::int64_t mask = 1,
               const Formatter* formatter = nullptr);
    Field& part(FieldType type, std::string_view name, unsigned shift, std::int64_t mask,
                const Formatter* formatter = nullptr);
    std::span<const FieldPart> parts() const noexcept;
    std::int64_t part_value(std::size_t index) const;
    std::optional<std::size_t> find_part(std::string_view name) const noexcept;
    bool parts_from_other() const noexcept { return (flags_ & kPartSource) != 0; }

    // Editing. The new value is written by write_bank(); sizes of the parents
    // are recomputed there. set_value() rejects gaps and values that don't
    // fit the type or change a string's size; set_part() sets the bits of a
    // part in the value and rejects bits outside its mask.
    void set_value(FieldValue value);
    void set_part(std::size_t index, std::int64_t value);
    // Bytes of a gap field (DATA, padding...). set_bytes() replaces them and the
    // value (gap size), so the field may grow or shrink. bytes() throws
    // ReaderError for bytes the bank keeps on disk (the DATA payload of a
    // bank file); read_bytes() takes a part of them from memory or disk.
    std::span<const std::uint8_t> bytes() const;
    std::size_t byte_count() const;
    std::vector<std::uint8_t> read_bytes(std::size_t offset, std::size_t size) const;
    void set_bytes(std::vector<std::uint8_t> bytes);
    bool edited_bytes() const noexcept { return (flags_ & kEditedBytes) != 0; }

private:
    static constexpr std::uint8_t kSize = 1;
    static constexpr std::uint8_t kEditedBytes = 2;
    static constexpr std::uint8_t kPartSource = 4;  // parts read from another value (Root::part_sources_)

    void append_names(Attributes& attrs) const;       // hashname, guidname, path, objpath
    const std::vector<std::uint8_t>& edited() const;  // set_bytes
    void store(FieldValue value);
    void add_part(const FieldPart& part, std::int64_t value);

    friend class Object;

    struct Place {
        std::uint32_t offset;
        std::uint32_t size;
    };

    std::uint64_t value_bits_ = 0;  // the alternative value_index_ of FieldValue; text: Root::text
    Place place_;
    std::uint16_t formatter_ = 0;  // Root::formatter_at, 0 for none
    std::uint16_t parts_ = 0;      // Root::part_list, 0 for none
    FieldType type_;
    std::uint8_t value_index_ = 0;
    HashType hash_type_ = HashType::Default;
    std::uint8_t flags_ = 0;
};

// A field, or a part of its value, for code that reads and edits values
// whatever they are (dumps, lookups by name, editors).
class FieldRef {
public:
    FieldRef() = default;
    FieldRef(const Field& field) noexcept : field_(&field) {}  // NOLINT: a field is a value
    FieldRef(const Field* field) noexcept : field_(field) {}   // NOLINT: nullptr: empty
    FieldRef(const Field& field, std::size_t part) noexcept : field_(&field), part_(static_cast<std::uint16_t>(part)) {}

    explicit operator bool() const noexcept { return field_ != nullptr; }
    // The field, or the one the part is in. Tree nodes are never const
    // objects (see finder.h), so it can be edited.
    Field& field() const noexcept { return const_cast<Field&>(*field_); }
    std::optional<std::size_t> part_index() const noexcept;
    bool is_part() const noexcept { return part_ != kNoPart; }
    const FieldPart* part() const noexcept;

    std::string_view name() const noexcept;
    FieldType type() const noexcept;
    std::string type_name() const;
    FieldValue value() const;
    std::int64_t int_value() const;
    const Formatter* formatter() const noexcept;
    HashType hash_type() const noexcept;  // parts: None
    Attributes attributes() const;
    void set_value(FieldValue value) const;  // a part: Field::set_part, an integer

    friend bool operator==(const FieldRef&, const FieldRef&) = default;

private:
    static constexpr std::uint16_t kNoPart = 0xFFFF;

    const Field* field_ = nullptr;
    std::uint16_t part_ = kNoPart;
};

class List;

// Lazily creates list items while iterating: each item starts where the
// previous one ended, so it can only be created after the previous was read.
class ListRange {
public:
    class Iterator {
    public:
        Iterator(ListRange* range, std::int64_t index) noexcept : range_(range), index_(index) {}
        Object& operator*() const;
        Iterator& operator++() noexcept {
            ++index_;
            return *this;
        }
        bool operator!=(const Iterator& other) const noexcept { return index_ != other.index_; }

    private:
        ListRange* range_;
        std::int64_t index_;
    };

    ListRange(List& list, std::string_view item_name, std::int64_t count) noexcept;

    Iterator begin() noexcept { return {this, 0}; }
    Iterator end() noexcept { return {this, count_}; }
    std::vector<Object*> preload();  // creates all (empty) items up front

private:
    List* list_;
    std::string_view item_name_;  // interned by the root
    std::int64_t count_;
};

// A class instance in the bank; owns fields and sub-objects and reads them.
// The "x" suffix of a reader marks values shown in hex.
class Object final : public Branch {
public:
    Object(Node* parent, std::string_view name, std::optional<std::size_t> index = std::nullopt);

    void set_name(std::string_view name) { set_name_id(name); }
    std::optional<std::size_t> index() const noexcept;
    Attributes attributes() const;

    Field& fourcc(std::string_view name) { return read_field(FieldType::FourCC, name); }
    Field& sid(std::string_view name) { return read_field(FieldType::Sid, name); }
    Field& tid(std::string_view name) { return read_field(FieldType::Tid, name); }
    Field& uni(std::string_view name) { return read_field(FieldType::Uni, name); }
    Field& var(std::string_view name) { return read_field(FieldType::Var, name); }
    Field& s64(std::string_view name) { return read_field(FieldType::S64, name); }
    Field& u64(std::string_view name) { return read_field(FieldType::U64, name); }
    Field& u64x(std::string_view name) { return u64(name).fmt(formats::hex); }
    Field& s32(std::string_view name) { return read_field(FieldType::S32, name); }
    Field& u32(std::string_view name) { return read_field(FieldType::U32, name); }
    Field& u32x(std::string_view name) { return u32(name).fmt(formats::hex); }
    Field& s16(std::string_view name) { return read_field(FieldType::S16, name); }
    Field& u16(std::string_view name) { return read_field(FieldType::U16, name); }
    Field& u16x(std::string_view name) { return u16(name).fmt(formats::hex); }
    Field& s8(std::string_view name) { return read_field(FieldType::S8, name); }
    Field& u8(std::string_view name) { return read_field(FieldType::U8, name); }
    Field& u8x(std::string_view name) { return u8(name).fmt(formats::hex); }
    Field& f32(std::string_view name) { return read_field(FieldType::F32, name); }
    Field& d64(std::string_view name) { return read_field(FieldType::D64, name); }
    Field& str(std::string_view name, std::int64_t size) { return read_field(FieldType::Str, name, size); }
    Field& stz(std::string_view name) { return read_field(FieldType::Stz, name); }
    Field& gap(std::string_view name, std::int64_t size) {
        return read_field(FieldType::Gap, name, size).fmt(formats::hex);
    }
    std::uint32_t peek32();

    ListRange list(std::string_view name, std::string_view item_name, std::int64_t count);
    // List whose count is the value of `count` (a field of this object): adding
    // or removing items updates it.
    ListRange list(std::string_view name, std::string_view item_name, Field& count);
    Object& node(std::string_view name);

    Object& bound(std::int64_t size_left);  // object ends size_left bytes from here
    Object& consume();                      // skips unread data up to the bound
    std::size_t position() const noexcept;  // current read offset
    // Its bound, or the nearest bound of the objects above it.
    std::optional<std::int64_t> max_offset() const noexcept;
    // End set by bound() on this object (not inherited), in the original data.
    std::optional<std::size_t> bound_end() const noexcept;

    FieldValue lastval() const;  // value of the field read last, 0 before any
    std::int64_t last_int() const;
    Field& last_field() const;  // the field read last: the last field among its children

    // Counts the error in the bank and throws ParseError.
    [[noreturn]] void fail(std::string message) const;

private:
    static constexpr std::uint32_t kNone = 0xFFFFFFFF;
    static constexpr std::uint32_t kWide = 0xFFFFFFFE;  // a bound past 32 bits, in Root::wide_bounds_

    Field& read_field(FieldType type, std::string_view name, std::int64_t size = 0);
    FieldValue read_value(FieldType type, std::int64_t size);
    Reader& reader() const noexcept;
    Field* find_last_field() const noexcept;

    friend class Root;

    static constexpr std::int64_t kNoMax = 0x7FFFFFFFFFFFFFFF;
    // The end of what the parser reads into it, kNoMax if
    // nothing bounds it. Found up the tree instead of kept in each node:
    // the parser bounds an object before it adds objects into it.
    std::int64_t current_max() const noexcept;
    std::int64_t own_bound() const noexcept;  // bound_end_ as set, kNoMax if none

    std::uint32_t index_ = kNone;
    std::uint32_t bound_end_ = kNone;  // own bound (bound()); kWide: Root::wide_bounds_
};

class List final : public Branch {
public:
    List(Node* parent, std::string_view name);

    Attributes attributes() const;
    Object& item(std::size_t index, std::string_view item_name);
    // Field with the number of items, if the parser read it right before the list.
    Field* count_field() const noexcept { return count_field_; }

private:
    friend class Object;
    friend class Root;

    Field* count_field_ = nullptr;
};

// Data the parser skipped because it is not understood (yet).
class SkipNode final : public Node {
public:
    SkipNode(Node* parent, std::size_t offset, std::size_t size) noexcept;
    Attributes attributes() const;
    std::size_t offset() const noexcept { return offset_; }
    std::size_t size() const noexcept { return size_; }

private:
    std::uint32_t offset_;
    std::uint32_t size_;
};

class ErrorNode final : public Node {
public:
    ErrorNode(Node* parent, std::string_view message);
    Attributes attributes() const;
    const std::string& message() const noexcept;

private:
    std::uint32_t message_;  // Root::text
};

// Bytes to add to the bank on write, at `offset` of the original data, as part
// of `container` (its size, and the sizes of its parents, include them).
struct Insertion {
    std::size_t offset = 0;
    const Node* container = nullptr;
    std::vector<std::uint8_t> bytes;
    std::string label;  // what the bytes are, for the editor that added them
};

// Original bytes left out on write (a removed node owned them).
struct Removal {
    std::size_t offset = 0;
    std::size_t size = 0;
};

namespace detail {
class NodeArena;
}

// A whole bank. Owns the data it was parsed from and the nodes of its tree.
// Banks are under 4 GB (offsets are 32-bit).
class Root final : public Branch {
public:
    Root(std::unique_ptr<Reader> reader, std::string filename, std::string path);
    ~Root();

    Attributes attributes() const;
    Object& node(std::string_view name);
    Reader& reader() const noexcept { return *reader_; }

    // Gives every list of children its exact size. While the tree grows a
    // list is copied to one twice as big and the old copy stays; the parser
    // calls this when the bank is read, and the old copies are freed.
    void shrink_children();

    const std::string& filename() const noexcept { return filename_; }
    const std::string& path() const noexcept { return path_; }
    std::string bank_name() const;  // filename without .bnk / .sbnk

    std::uint32_t version() const noexcept { return version_; }
    void set_version(std::uint32_t version);
    const Defs& defs() const noexcept { return defs_; }

    std::optional<std::int64_t> id() const noexcept { return id_; }
    void set_id(std::int64_t id) noexcept { id_ = id; }
    std::optional<std::uint32_t> subversion() const noexcept { return subversion_; }
    void set_subversion(std::uint32_t subversion) noexcept { subversion_ = subversion; }
    std::int64_t lang() const noexcept { return lang_; }
    void set_lang(std::int64_t lang) noexcept { lang_ = lang; }
    bool feedback() const noexcept { return feedback_; }
    void set_feedback(bool feedback) noexcept { feedback_ = feedback; }
    bool custom() const noexcept { return custom_; }
    void set_custom(bool custom) noexcept { custom_ = custom; }
    bool big_endian() const noexcept;

    void add_string(std::string text);
    const std::vector<std::string>& strings() const noexcept { return strings_; }

    // Structural edits, applied by write_bank(). remove_node() detaches the node
    // (pointers into it become invalid), leaves out its bytes, drops insertions
    // into it and decrements the count of its list. insert_bytes() doesn't
    // change any count: bank_edit.h does that for the usual cases.
    void remove_node(Node& node);
    void insert_bytes(std::size_t offset, const Node& container, std::vector<std::uint8_t> bytes,
                      std::string label = {});
    const std::vector<Insertion>& insertions() const noexcept { return insertions_; }
    std::vector<Insertion>& insertions() noexcept { return insertions_; }
    const std::vector<Removal>& removals() const noexcept { return removals_; }
    bool structurally_edited() const noexcept { return !insertions_.empty() || !removals_.empty(); }

    int error_count() const noexcept { return error_count_; }
    int skip_count() const noexcept { return skip_count_; }
    void count_error() noexcept { ++error_count_; }
    void count_skip() noexcept { ++skip_count_; }

    // Names for sid/tid fields; usually shared by all banks of a Parser.
    // Lookups may add names (fuzzy matches), so the pointer isn't const.
    void set_names(std::shared_ptr<Names> names) noexcept { names_ = std::move(names); }
    Names* names() const noexcept { return names_.get(); }
    const std::shared_ptr<Names>& shared_names() const noexcept { return names_; }

private:
    friend class Node;
    friend class Branch;
    friend class Field;
    friend class Object;
    friend class ErrorNode;

    struct NameHash {
        using is_transparent = void;
        std::size_t operator()(std::string_view text) const noexcept { return std::hash<std::string_view>{}(text); }
    };

    // Pools of the tree. Node names repeat (a few hundred per game), so each
    // is kept once; texts are the rare string values and error messages.
    std::uint32_t name_id(std::string_view name);
    std::string_view name_at(std::uint32_t id) const noexcept { return name_list_[id]; }
    std::uint32_t add_text(std::string text);
    std::string& text(std::uint32_t id) noexcept { return texts_[id]; }
    const std::string& text(std::uint32_t id) const noexcept { return texts_[id]; }
    std::uint16_t formatter_id(const Formatter& formatter);
    const Formatter* formatter_at(std::uint16_t id) const noexcept { return formatter_list_[id]; }
    // Lists of parts are shared by the fields read alike: a list grows by
    // one part at a time, so each list is kept once with its extensions.
    std::uint16_t part_list_with(std::uint16_t list, const FieldPart& part);
    std::span<const FieldPart> part_list(std::uint16_t id) const noexcept { return part_lists_[id]; }

    void renumber_items(List& list);
    void unlink_count(const Field& field);
    void drop_edited_bytes(const Node& removed);

    struct PartKey {
        std::uint16_t list;
        FieldPart part;
        friend bool operator==(const PartKey&, const PartKey&) = default;
    };
    struct PartKeyHash {
        std::size_t operator()(const PartKey& key) const noexcept;
    };

    std::unique_ptr<detail::NodeArena> arena_;
    std::unique_ptr<detail::NodeArena> child_arena_;  // lists of children while they grow
    std::unordered_map<std::string, std::uint32_t, NameHash, std::equal_to<>> name_ids_;
    std::vector<std::string_view> name_list_;  // keys of name_ids_
    std::deque<std::string> texts_;
    std::unordered_map<const Formatter*, std::uint16_t> formatter_ids_;
    std::vector<const Formatter*> formatter_list_{nullptr};
    std::vector<std::vector<FieldPart>> part_lists_ = std::vector<std::vector<FieldPart>>(1);  // 0: no parts
    std::unordered_map<PartKey, std::uint16_t, PartKeyHash> part_list_ids_;
    std::unordered_map<const Field*, std::int64_t> part_sources_;               // Field::bit from another value
    std::unordered_map<const Field*, std::vector<std::uint8_t>> edited_bytes_;  // Field::set_bytes
    std::unordered_map<const Object*, std::int64_t> wide_bounds_;               // Object::bound past 32 bits

    std::unique_ptr<Reader> reader_;
    std::shared_ptr<Names> names_;
    std::string filename_;
    std::string path_;
    std::uint32_t version_ = 0;
    Defs defs_{0};
    std::optional<std::int64_t> id_;
    std::optional<std::uint32_t> subversion_;
    std::int64_t lang_ = 0;
    bool feedback_ = false;
    bool custom_ = false;
    std::vector<std::string> strings_;
    std::vector<Insertion> insertions_;
    std::vector<Removal> removals_;
    int error_count_ = 0;
    int skip_count_ = 0;
};

}  // namespace wwiser
