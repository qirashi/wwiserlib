#pragma once

#include <wwiser/node.h>

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

// Fields of HIRC objects that hold the id of another object, and what is
// left of them when that object goes away.

namespace wwiser {

// A field of a HIRC object holding the id of another object.
struct Reference {
    const Object* object = nullptr;  // the HIRC object
    const Field* field = nullptr;
};

// Every object of the banks that refers to `id` (children, playlists,
// actions, switches...), not counting its own id.
std::vector<Reference> references(std::span<const Root* const> banks, std::int64_t id);

// What became of a reference to a removed object.
enum class ReferenceFix : std::uint8_t {
    Child,         // out of Children of its parent
    PlaylistItem,  // out of the playlist of a Random/Sequence container
    SwitchNode,    // out of the sounds of a switch (NodeList)
    SwitchParams,  // its playback settings in a Switch container (rParams)
    LayerChild,    // out of a layer of a Blend container (assocs)
    Action,        // an action on it, removed whole with its entries in events
    EventAction,   // an entry of an event (ulActionID) of a removed action
    Kept,          // left as is: it refers to nothing now
};

struct DroppedReference {
    std::int64_t object = 0;  // the object that referred
    std::string field;
    ReferenceFix fix = ReferenceFix::Kept;
};

// Which objects drop_references() may change, by id.
using ObjectFilter = std::function<bool(std::int64_t object)>;

// Removes the references to `id` from the objects of the bank that can do
// without them: lists of children, playlists, switches and layers lose the
// entry, actions on it are removed with their entries in events. Other
// fields stay (Kept). Only the objects `changes` lets are changed, if it is
// set. Changes the tree of `bank` (rebuild() applies them). Throws Error if
// a switch NodeID isn't inside a switch package.
std::vector<DroppedReference> drop_references(Root& bank, std::int64_t id, const ObjectFilter& changes = {});

}  // namespace wwiser
