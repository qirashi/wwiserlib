#pragma once

#include <wwiser/node.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// Links between HIRC objects of loaded banks: event -> actions -> played
// objects -> children -> audio sources -> .wem in a bank's DATA. Built on
// top of the parsed tree.

namespace wwiser {

// Where the audio of a source is stored (AkBank::AKBKSourceType).
enum class MediaStorage : std::uint8_t {
    Bank,      // in the DATA chunk of a bank
    Prefetch,  // start in a bank, the rest streamed from a file
    Streamed,  // separate file (.wem or inside a .pck)
};

// An audio source of a sound or music track (AkBankSourceData).
struct MediaRef {
    std::int64_t source_id = 0;  // .wem id
    MediaStorage storage = MediaStorage::Bank;
    std::int64_t plugin_id = 0;  // codec
    bool language_specific = false;
    const Object* owner = nullptr;   // CAkSound, CAkMusicTrack...
    const Object* source = nullptr;  // AkBankSourceData node
};

// StreamType of a source in a bank of that version.
MediaStorage media_storage(std::uint32_t version, std::int64_t stream_type) noexcept;

// The StreamType a bank of that version stores for `storage`.
std::int64_t stream_type(std::uint32_t version, MediaStorage storage) noexcept;

// HIRC objects of a bank (HircChunk/listLoadedItem), in bank order.
std::vector<const Object*> hirc_items(const Root& bank);

// Bytes of a .wem stored in a bank (also after replace_media).
struct MediaData {
    const Root* bank = nullptr;
    const Field* payload = nullptr;  // DataChunk/pData
    std::size_t offset = 0;          // in the payload (DIDX uOffset)
    std::size_t size = 0;

    std::vector<std::uint8_t> bytes() const;  // a copy: the payload may be on disk
};

class Hierarchy {
public:
    // Indexes HIRC objects by id. With duplicates (an object in several
    // banks) the first loaded bank wins, as in Wwise.
    explicit Hierarchy(std::span<const Root* const> banks);

    const Object* object(std::int64_t id) const;
    // The copy in the bank of `near` if that bank has one, else the first
    // loaded. Links below (actions, target, parent, children) use it: a bank
    // shows its own objects, not the copies loaded from other banks first.
    const Object* object(std::int64_t id, const Object& near) const;
    std::vector<const Object*> objects() const;  // in bank order
    std::vector<const Object*> events() const;   // CAkEvent and CAkDialogueEvent

    // ulID / ulStateID of a HIRC object.
    static std::optional<std::int64_t> id(const Object& obj);
    static const Field* id_field(const Object& obj);

    static bool is_event(const Object& obj);   // CAkEvent, CAkDialogueEvent
    static bool is_action(const Object& obj);  // CAkAction* of any type

    std::vector<const Object*> actions(const Object& event) const;  // ulActionID
    const Object* target(const Object& action) const;               // idExt / ulTargetID
    // DirectParentID; for busses the parent bus (OverrideBusId of
    // BusInitialValues), the only link of the bus tree.
    const Object* parent(const Object& obj) const;
    // Children of containers, actor-mixers and music nodes; for dialogue
    // events, the audio nodes of the decision tree; for busses, the busses
    // under them.
    std::vector<const Object*> children(const Object& obj) const;

    static bool is_bus(const Object& obj);  // CAkBus, CAkAuxBus

    // Sources of this object only (sounds, music tracks; codec sources only).
    static std::vector<MediaRef> sources(const Object& obj);

    // All sources reachable from an object: events follow their play actions,
    // containers their children. Each object is visited once.
    std::vector<MediaRef> media(const Object& obj) const;

    // A .wem in the DATA chunk of the loaded banks (DIDX index).
    std::optional<MediaData> find_media(std::int64_t source_id) const;

private:
    void collect_media(const Object& obj, std::vector<MediaRef>& media,
                       std::unordered_set<const Object*>& visited) const;
    std::vector<const Object*> objects_by_ids(std::span<const Field* const> fields, const Object& near) const;

    std::vector<const Object*> objects_;
    std::unordered_map<std::int64_t, std::vector<const Object*>> by_id_;  // in bank order
    std::unordered_map<std::int64_t, MediaData> media_;
    std::unordered_map<const Object*, std::vector<const Object*>> child_busses_;
};

}  // namespace wwiser
