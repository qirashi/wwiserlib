#include "layout.h"
#include "pieces.h"
#include "tree_access.h"

#include <wwiser/bank_edit.h>
#include <wwiser/errors.h>
#include <wwiser/finder.h>
#include <wwiser/hierarchy.h>
#include <wwiser/reader.h>
#include <wwiser/writer.h>

#include <algorithm>
#include <format>
#include <string_view>
#include <tuple>

// In-bank media (DIDX + DATA). Every edit loads all media of the bank (the
// stored entries and the ones added before, not rebuilt yet), changes the
// list and lays DIDX and DATA out again, so several edits can follow each other.
// Listing the media only looks at the entries: the data is copied by the edits.

namespace wwiser {
namespace {

using detail::editable;

constexpr std::size_t kDefaultAlignment = 16;  // AK_BANK_PLATFORM_DATA_ALIGNMENT
constexpr std::size_t kChunkHeaderSize = 8;
constexpr std::string_view kEntryLabel = "media entry";
constexpr std::string_view kChunksLabel = "media chunks";
constexpr std::string_view kPaddingLabel = "padding";

// AkBank::MediaHeader gained a 4-byte reserved/padding word after v172 (Wwise 2026.1).
std::size_t entry_words(const Root& bank) noexcept {
    return bank.version() > 172 ? 4 : 3;
}

std::size_t entry_size(const Root& bank) noexcept {
    return entry_words(bank) * sizeof(std::uint32_t);
}

// A .wem as the bank stores it now: a part of the payload.
struct StoredMedia {
    std::int64_t id = 0;
    std::size_t offset = 0;  // in the current payload
    std::size_t size = 0;
    Object* entry = nullptr;  // DIDX entry of the tree, or null for an added one
};

// A .wem of an edit: its own copy, as the payload is rebuilt.
struct MediaSlot {
    std::int64_t id = 0;
    std::vector<std::uint8_t> data;
    Object* entry = nullptr;
};

// Media chunks of the tree (all null when the bank has none).
struct MediaNodes {
    Object* index = nullptr;   // MediaIndex (DIDX)
    List* entries = nullptr;   // MediaIndex/pLoadedMedia
    Object* data = nullptr;    // DataChunk
    Field* payload = nullptr;  // DataChunk/pData

    bool present() const noexcept { return index && entries && data && payload; }
};

MediaNodes media_nodes(const Root& bank) {
    MediaNodes nodes;
    const Node* index = detail::direct_child(bank, NodeKind::Object, "MediaIndex");
    const Node* data = detail::direct_child(bank, NodeKind::Object, "DataChunk");
    if (!index && !data) {
        return nodes;
    }
    const Node* entries = index ? detail::direct_child(*index, NodeKind::List, "pLoadedMedia") : nullptr;
    const Field* payload = data ? direct_field(*data, "pData") : nullptr;
    if (!index || !data || !payload) {
        throw Error(std::format("{} has DIDX or DATA but not both", bank.filename()));
    }
    nodes.index = &editable(static_cast<const Object&>(*index));
    nodes.data = &editable(static_cast<const Object&>(*data));
    nodes.payload = &editable(*payload);
    if (entries) {
        nodes.entries = &editable(static_cast<const List&>(*entries));
    }
    return nodes;
}

std::uint32_t id_key(std::int64_t id) noexcept {
    return static_cast<std::uint32_t>(id);
}

std::size_t align(std::size_t offset, std::size_t alignment) {
    return (offset + alignment - 1) / alignment * alignment;
}

// BKHD uAlignment (v135+), or the Wwise default.
std::size_t media_alignment(const Root& bank) {
    const Node* header = detail::direct_child(bank, NodeKind::Object, "BankHeader");
    const Object* info = header ? find_object(*header, "AkBankHeader") : nullptr;
    const Field* alignment = info ? find_field(*info, "uAlignment") : nullptr;
    const auto value = alignment ? as_int(alignment->value()) : std::nullopt;
    return value && *value > 0 ? static_cast<std::size_t>(*value) : kDefaultAlignment;
}

std::vector<std::uint32_t> decode_u32s(const Root& bank, std::span<const std::uint8_t> bytes) {
    Reader reader(std::vector<std::uint8_t>(bytes.begin(), bytes.end()));
    reader.set_big_endian(bank.big_endian());
    std::vector<std::uint32_t> values;
    while (reader.position() + 4 <= reader.size()) {
        values.push_back(reader.u32());
    }
    return values;
}

StoredMedia payload_part(std::size_t payload_size, std::int64_t id, std::uint64_t offset, std::uint64_t size,
                         Object* entry = nullptr) {
    if (offset > payload_size || size > payload_size - offset) {
        throw Error(std::format("DIDX entry {} is outside DATA", id));
    }
    return {id, static_cast<std::size_t>(offset), static_cast<std::size_t>(size), entry};
}

std::int64_t entry_int(const Object& entry, std::string_view name) {
    const auto value = detail::int_field(entry, name);
    if (!value) {
        throw Error(std::format("DIDX entry without {}", name));
    }
    return *value;
}

std::int64_t decoded_id(std::uint32_t raw) noexcept {
    return raw == 0xFFFFFFFF ? -1 : std::int64_t{raw};
}

// Stored entries and added ones, in the order they are written.
std::vector<StoredMedia> tree_media(const Root& bank, const MediaNodes& nodes) {
    struct Ordered {
        std::tuple<std::size_t, int, std::size_t> key;
        StoredMedia media;
    };
    std::vector<Ordered> ordered;
    const auto payload_size = nodes.payload->byte_count();
    if (nodes.entries) {
        for (const auto& child : nodes.entries->children()) {
            auto& entry = editable(static_cast<const Object&>(*child));
            const auto id = entry_int(entry, "id");
            const auto offset = static_cast<std::uint32_t>(entry_int(entry, "uOffset"));
            const auto size = static_cast<std::uint32_t>(entry_int(entry, "uSize"));
            ordered.push_back(
                {{detail::position_of(bank, entry), 1, 0}, payload_part(payload_size, id, offset, size, &entry)});
        }
    }
    const auto& insertions = bank.insertions();
    for (std::size_t i = 0; i < insertions.size(); ++i) {
        const Insertion& insertion = insertions[i];
        if (insertion.container != nodes.entries || insertion.label != kEntryLabel) {
            continue;
        }
        const auto values = decode_u32s(bank, insertion.bytes);
        const auto id = decoded_id(values.at(0));
        ordered.push_back({{insertion.offset, 0, i}, payload_part(payload_size, id, values.at(1), values.at(2))});
    }
    std::ranges::stable_sort(ordered, {}, &Ordered::key);
    std::vector<StoredMedia> media;
    for (const auto& item : ordered) {
        media.push_back(item.media);
    }
    return media;
}

const Insertion* chunks_insertion(const Root& bank) {
    const auto& insertions = bank.insertions();
    const auto it = std::ranges::find_if(insertions, [&bank](const Insertion& insertion) {
        return insertion.container == &bank && insertion.label == kChunksLabel;
    });
    return it != insertions.end() ? &*it : nullptr;
}

// DATA payload of DIDX + DATA chunks added to a bank that had none.
std::span<const std::uint8_t> new_chunks_payload(const Root& bank, const Insertion& insertion) {
    const auto values = decode_u32s(bank, insertion.bytes);  // DIDX, size, entries..., DATA, size
    const auto size = entry_size(bank);
    const auto count = values.at(1) / size;
    return std::span(insertion.bytes).subspan(kChunkHeaderSize * 2 + count * size);
}

// Media of DIDX + DATA chunks added to a bank that had none.
std::vector<StoredMedia> new_chunk_media(const Root& bank) {
    const Insertion* insertion = chunks_insertion(bank);
    if (!insertion) {
        return {};
    }
    const auto values = decode_u32s(bank, insertion->bytes);
    const auto words = entry_words(bank);
    const auto count = values.at(1) / (words * sizeof(std::uint32_t));
    const auto payload = new_chunks_payload(bank, *insertion);
    std::vector<StoredMedia> media;
    for (std::size_t i = 0; i < count; ++i) {
        const auto id = decoded_id(values.at(2 + i * words));
        const auto offset = values.at(3 + i * words);
        media.push_back(payload_part(payload.size(), id, offset, values.at(4 + i * words)));
    }
    return media;
}

std::vector<StoredMedia> stored_media(const Root& bank) {
    const auto nodes = media_nodes(bank);
    return nodes.present() ? tree_media(bank, nodes) : new_chunk_media(bank);
}

// Bytes of the payload, `size` of them from `offset`; a bank file keeps its
// payload on disk.
std::vector<std::uint8_t> payload_bytes(const Root& bank, std::size_t offset, std::size_t size) {
    const auto nodes = media_nodes(bank);
    if (nodes.present()) {
        return nodes.payload->read_bytes(offset, size);
    }
    const Insertion* chunks = chunks_insertion(bank);
    const auto payload = chunks ? new_chunks_payload(bank, *chunks) : std::span<const std::uint8_t>{};
    if (offset > payload.size() || size > payload.size() - offset) {
        throw Error(std::format("0x{:x} bytes at 0x{:x} are outside DATA of {}", size, offset, bank.filename()));
    }
    const auto part = payload.subspan(offset, size);
    return {part.begin(), part.end()};
}

// The whole payload is read once, from disk too.
std::vector<MediaSlot> load_media(const Root& bank) {
    const auto media = stored_media(bank);
    std::size_t end = 0;
    for (const StoredMedia& stored : media) {
        end = std::max(end, stored.offset + stored.size);
    }
    const auto payload = end > 0 ? payload_bytes(bank, 0, end) : std::vector<std::uint8_t>{};
    std::vector<MediaSlot> slots;
    for (const StoredMedia& stored : media) {
        const auto part = std::span(payload).subspan(stored.offset, stored.size);
        slots.push_back({stored.id, {part.begin(), part.end()}, stored.entry});
    }
    return slots;
}

void append(std::vector<std::uint8_t>& out, std::span<const std::uint8_t> bytes) {
    out.insert(out.end(), bytes.begin(), bytes.end());
}

void append_u32(std::vector<std::uint8_t>& out, const Root& bank, std::size_t value) {
    append(out, encode_field(bank, FieldType::U32, static_cast<std::int64_t>(value)));
}

// DATA payload and the offset of each slot in it.
struct Layout {
    std::vector<std::uint8_t> payload;
    std::vector<std::size_t> offsets;
};

Layout lay_out(const std::vector<MediaSlot>& slots, std::size_t alignment) {
    Layout layout;
    for (const MediaSlot& slot : slots) {
        layout.payload.resize(align(layout.payload.size(), alignment), 0);
        layout.offsets.push_back(layout.payload.size());
        append(layout.payload, slot.data);
    }
    return layout;
}

std::vector<std::uint8_t> entry_bytes(const Root& bank, const MediaSlot& slot, std::size_t offset) {
    std::vector<std::uint8_t> bytes = encode_field(bank, FieldType::U32, slot.id);
    append_u32(bytes, bank, offset);
    append_u32(bytes, bank, slot.data.size());
    if (bank.version() > 172) {
        append_u32(bytes, bank, 0);
    }
    return bytes;
}

// The DATA payload must start at a multiple of the alignment from the start
// of the bank, like Wwise writes it: the BKHD padding takes up the difference.
void align_payload(Root& bank, std::size_t payload_offset, std::size_t alignment) {
    const Node* header_chunk = detail::direct_child(bank, NodeKind::Object, "BankHeader");
    const Object* header = header_chunk ? find_object(*header_chunk, "AkBankHeader") : nullptr;
    if (!header) {
        return;
    }
    Field* padding = find_field(editable(*header), "padding");
    auto& insertions = bank.insertions();
    const auto pending = std::ranges::find_if(insertions, [header](const Insertion& insertion) {
        return insertion.container == header && insertion.label == kPaddingLabel;
    });
    const std::size_t old_size = padding                       ? padding->bytes().size()
                                 : pending != insertions.end() ? pending->bytes.size()
                                                               : 0;
    const auto misaligned = (payload_offset - old_size) % alignment;
    const std::size_t new_size = misaligned == 0 ? 0 : alignment - misaligned;
    if (new_size == old_size) {
        return;
    }
    if (padding) {
        padding->set_bytes(std::vector<std::uint8_t>(new_size, 0));
        return;
    }
    if (pending != insertions.end()) {
        insertions.erase(pending);
    }
    if (new_size > 0) {
        bank.insert_bytes(detail::position_after(bank, *header), *header, std::vector<std::uint8_t>(new_size, 0),
                          std::string(kPaddingLabel));
    }
}

void store_in_tree(Root& bank, const MediaNodes& nodes, const std::vector<MediaSlot>& slots) {
    std::erase_if(bank.insertions(), [&nodes](const Insertion& insertion) {
        return insertion.container == nodes.entries && insertion.label == kEntryLabel;
    });
    if (slots.empty()) {
        bank.remove_node(*nodes.index);
        bank.remove_node(*nodes.data);
        return;
    }
    if (!nodes.entries) {
        throw Error("DIDX without pLoadedMedia");
    }
    const auto alignment = media_alignment(bank);
    auto layout = lay_out(slots, alignment);
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const MediaSlot& slot = slots[i];
        if (slot.entry) {
            editable(*direct_field(*slot.entry, "uOffset")).set_value(static_cast<std::int64_t>(layout.offsets[i]));
            editable(*direct_field(*slot.entry, "uSize")).set_value(static_cast<std::int64_t>(slot.data.size()));
            continue;
        }
        const auto next = std::find_if(slots.begin() + static_cast<std::ptrdiff_t>(i), slots.end(),
                                       [](const MediaSlot& other) { return other.entry != nullptr; });
        const auto offset = next != slots.end() ? detail::position_of(bank, *next->entry)
                                                : detail::position_after(bank, *nodes.entries);
        bank.insert_bytes(offset, *nodes.entries, entry_bytes(bank, slot, layout.offsets[i]), std::string(kEntryLabel));
    }
    nodes.payload->set_bytes(std::move(layout.payload));
    align_payload(bank, detail::written_offset(bank, nodes.payload, nullptr), alignment);
}

void store_in_new_chunks(Root& bank, const std::vector<MediaSlot>& slots) {
    std::erase_if(bank.insertions(), [&bank](const Insertion& insertion) {
        return insertion.container == &bank && insertion.label == kChunksLabel;
    });
    if (slots.empty()) {
        return;
    }
    const Node* header = detail::direct_child(bank, NodeKind::Object, "BankHeader");
    if (!header) {
        throw Error(std::format("{} has no BKHD", bank.filename()));
    }
    const auto alignment = media_alignment(bank);
    const auto layout = lay_out(slots, alignment);

    const auto tag = [](std::string_view text) { return std::vector<std::uint8_t>(text.begin(), text.end()); };
    std::vector<std::uint8_t> bytes = tag("DIDX");
    append_u32(bytes, bank, slots.size() * entry_size(bank));
    for (std::size_t i = 0; i < slots.size(); ++i) {
        append(bytes, entry_bytes(bank, slots[i], layout.offsets[i]));
    }
    append(bytes, tag("DATA"));
    append_u32(bytes, bank, layout.payload.size());
    const auto headers = bytes.size();
    append(bytes, layout.payload);

    bank.insert_bytes(detail::position_after(bank, *header), bank, std::move(bytes), std::string(kChunksLabel));
    const Insertion* chunks = chunks_insertion(bank);
    align_payload(bank, detail::written_offset(bank, nullptr, chunks) + headers, alignment);
}

void store_media(Root& bank, const std::vector<MediaSlot>& slots) {
    const auto nodes = media_nodes(bank);
    if (nodes.present()) {
        store_in_tree(bank, nodes, slots);
    } else {
        store_in_new_chunks(bank, slots);
    }
}

auto find_slot(std::vector<MediaSlot>& slots, std::int64_t id) {
    return std::ranges::find_if(slots, [id](const MediaSlot& slot) { return id_key(slot.id) == id_key(id); });
}

// uInMemoryMediaSize of the bank's in-memory and prefetched sources of `id`.
void update_source_sizes(const Root& bank, std::int64_t id, std::size_t size) {
    for (const Object* item : hirc_items(bank)) {
        for (const MediaRef& ref : Hierarchy::sources(*item)) {
            if (ref.source_id != id || ref.storage == MediaStorage::Streamed) {
                continue;
            }
            if (const Field* in_memory = find_field(*ref.source, "uInMemoryMediaSize")) {
                editable(*in_memory).set_value(static_cast<std::int64_t>(size));
            }
        }
    }
}

}  // namespace

std::vector<BankMedia> bank_media(const Root& bank) {
    std::vector<BankMedia> media;
    for (const StoredMedia& stored : stored_media(bank)) {
        media.push_back({stored.id, stored.offset, stored.size});
    }
    return media;
}

std::vector<std::uint8_t> media_bytes(const Root& bank, const BankMedia& media) {
    return payload_bytes(bank, media.offset, media.size);
}

bool replace_media(Root& bank, std::int64_t id, std::span<const std::uint8_t> data) {
    auto slots = load_media(bank);
    const auto slot = find_slot(slots, id);
    if (slot == slots.end()) {
        return false;
    }
    slot->data.assign(data.begin(), data.end());
    store_media(bank, slots);
    update_source_sizes(bank, id, data.size());
    return true;
}

bool add_media(Root& bank, std::int64_t id, std::span<const std::uint8_t> data) {
    auto slots = load_media(bank);
    if (find_slot(slots, id) != slots.end()) {
        return false;
    }
    const auto next = std::ranges::find_if(slots, [id](const MediaSlot& slot) { return id_key(slot.id) > id_key(id); });
    slots.insert(next, MediaSlot{id, {data.begin(), data.end()}});
    store_media(bank, slots);
    return true;
}

bool remove_media(Root& bank, std::int64_t id) {
    auto slots = load_media(bank);
    const auto slot = find_slot(slots, id);
    if (slot == slots.end()) {
        return false;
    }
    if (slot->entry) {
        bank.remove_node(*slot->entry);
    }
    slots.erase(slot);
    store_media(bank, slots);
    return true;
}

}  // namespace wwiser
