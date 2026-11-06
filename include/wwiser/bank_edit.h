#pragma once

#include <wwiser/hierarchy.h>
#include <wwiser/node.h>
#include <wwiser/reader.h>
#include <wwiser/value.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

// Edits of a parsed bank for mods. Changes go into the tree; write_bank()
// then produces the file with recomputed sizes.
//
// Field values are edited directly: find the field (find_hirc_object,
// find_field) and call Field::set_value.
//
// Structural edits (adding and removing objects, list items, .wem) are kept
// in the Root and applied by write_bank(). Removed nodes leave the tree at
// once; added data is in the tree only after rebuild(). Counts of lists
// (NumReleasableHircItem, ulNumChilds, cProps...) are updated right away,
// sizes of chunks and objects on write.

namespace wwiser {

// A field and the value it should get (Field::set_value), for edits that are
// worked out first and applied, or shown, later.
struct FieldEdit {
    const Field* field = nullptr;
    FieldValue value;
};

// A bank written to bytes with all its edits, to be parsed again later: the
// bytes take much less memory than the tree (undo of an edit keeps them).
// An unedited DATA payload of a bank file stays in the file; before the
// file is replaced, load_from_disk().
class BankImage {
public:
    explicit BankImage(const Root& bank);
    ~BankImage();
    BankImage(const BankImage&) = delete;
    BankImage& operator=(const BankImage&) = delete;

    // The bank as it was, with its names and xorpad.
    std::unique_ptr<Root> parse() const;
    std::size_t memory_size() const noexcept;  // bytes in memory
    // The same bank bytes as `other`; bytes both keep in the same place on
    // disk aren't read.
    bool same_bytes(const BankImage& other) const;
    const std::optional<DiskBytes>& disk() const noexcept;
    void load_from_disk();

private:
    std::unique_ptr<Reader> bytes_;
    std::string filename_;
    std::string path_;
    std::vector<std::uint8_t> xorpad_;
    std::shared_ptr<Names> names_;
};

// The bank with all edits applied, parsed again (BankImage): added objects
// become part of the tree and can be edited. Keeps the names and the xorpad.
std::unique_ptr<Root> rebuild(const Root& bank);

// ---------------------------------------------------------------- layout checks

// Some values decide what is read after them: counts, flags, types. An edit
// of such a value makes the rest of the object read as other fields. To
// check an edit, parse its part of the bank before and after it and compare.

// The part of the bank `node` is in, parsed again from its bytes as written
// now (edited values and structural edits included): the HIRC object alone,
// with the version of its bank, or the whole bank (BankImage) for nodes
// outside HIRC objects. An object takes a millisecond or less, a big bank
// over half a second. Throws ReaderError if the bytes don't read.
std::unique_ptr<Root> parse_part_again(const Node& node);

// Whether two trees read the same: the same nodes with the same names, and
// fields of the same types and sizes at the same offsets from the start of
// each tree. Values may differ.
bool same_layout(const Node& a, const Node& b);

// ---------------------------------------------------------------- list items

// Inserts `bytes` as a new item of `list` before item `index` (or at the end)
// and increments the list count. The bytes must be one whole item, like
// node_bytes() of another item. Throws Error if the list has no count field
// or its items aren't stored in one piece (prop bundles: use set_prop).
void insert_item(List& list, std::size_t index, std::vector<std::uint8_t> bytes);

// Removes an item of a list and decrements the list count.
void remove_item(Object& item);

// ---------------------------------------------------------------- HIRC

// HIRC object with that ulID / ulStateID, or nullptr.
Object* find_hirc_object(Root& bank, std::int64_t id);

// Returns false if the bank has no such object. Objects that refer to it
// (parents, actions) aren't changed.
bool remove_hirc_object(Root& bank, std::int64_t id);

// Adds a HIRC object (eHircType, dwSectionSize, ...) before `before`, or at
// the end. Wwise stores children before their parents.
void insert_hirc_object(Root& bank, std::vector<std::uint8_t> bytes, const Object* before = nullptr);

// Bytes of a HIRC object with another id, for insert_hirc_object() in a bank
// of the same version.
std::vector<std::uint8_t> copy_hirc_object(const Object& source, std::int64_t new_id);

// Children of a container, actor-mixer or bus (Children/ulChildID), kept
// sorted by id. Return false if the child is already there / isn't there.
// Throws Error if the object has no Children.
bool add_child(Object& object, std::int64_t child_id);
bool remove_child(Object& object, std::int64_t child_id);

// Sets a property of a prop bundle (AkPropBundle<AkPropValue,unsigned char>,
// AkPropBundle<float>...), adding it if missing. Integers are stored as is
// (ids), doubles as floats. Returns true if the property was added.
bool set_prop(Object& bundle, std::int64_t prop_id, const FieldValue& value);

// The same for the randomizer range of a property
// (AkPropBundle<RANGED_MODIFIERS<AkPropValue>>): its min and max, stored as
// set_prop() stores values.
bool set_prop_range(Object& bundle, std::int64_t prop_id, const FieldValue& min, const FieldValue& max);

// ---------------------------------------------------------------- media

// A .wem stored in the bank: DIDX entry and its place in the DATA payload.
struct BankMedia {
    std::int64_t id = 0;
    std::size_t offset = 0;  // in the DATA payload
    std::size_t size = 0;
};

// Media of the bank in DIDX order, including media added and not yet rebuilt.
// Throws Error if a DIDX entry points outside DATA.
std::vector<BankMedia> bank_media(const Root& bank);

// A copy of the bytes of an entry of bank_media(), from the file for a bank
// that keeps DATA on disk. Throws Error outside DATA, ReaderError if the
// file can't be read.
std::vector<std::uint8_t> media_bytes(const Root& bank, const BankMedia& media);

// DATA is rebuilt with the bank's alignment (uAlignment, 16 by default) and
// DIDX gets the new offsets and sizes; DIDX stays sorted by id.
//
// replace_media also sets uInMemoryMediaSize of the bank's sources of that
// media that aren't streamed. For a prefetched source pass the prefetched
// start of the new .wem. Returns false if the bank doesn't store `id`.
bool replace_media(Root& bank, std::int64_t id, std::span<const std::uint8_t> data);

// Adds an in-bank .wem; a bank without media gets DIDX and DATA after BKHD.
// Sources aren't changed. Returns false if the bank already stores `id`.
bool add_media(Root& bank, std::int64_t id, std::span<const std::uint8_t> data);

// Removes an in-bank .wem (DIDX and DATA go away with the last one).
// Sources aren't changed. Returns false if the bank doesn't store `id`.
bool remove_media(Root& bank, std::int64_t id);

// Points an audio source (AkBankSourceData) to another .wem stored that
// way: StreamType, sourceID (uFileID in old banks) and uInMemoryMediaSize,
// the size the bank keeps (the whole file, or its start for a prefetched
// source; a streamed one has the size of the whole file). bPrefetch is
// cleared unless the source is prefetched; Wwise leaves it 0 for those too,
// so it isn't set. The .wem itself is added separately (add_media, Package).
// Throws Error if the source has no StreamType.
void set_source_media(Object& source, std::int64_t media_id, MediaStorage storage, std::size_t in_memory_size);

}  // namespace wwiser
