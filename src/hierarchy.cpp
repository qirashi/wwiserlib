#include "tree_access.h"

#include <wwiser/finder.h>
#include <wwiser/hierarchy.h>

#include <algorithm>
#include <iterator>
#include <string_view>

namespace wwiser {
namespace {

using detail::int_field;

constexpr std::int64_t kCodecPluginType = 1;  // AkPluginType Codec; Source plugins generate audio

std::optional<MediaRef> source_ref(const Object& owner, const Object& source) {
    const auto plugin_id = int_field(source, "ulPluginID");
    const auto stream_type = int_field(source, "StreamType");
    const Object* info = find_object(source, "AkMediaInformation");
    const auto source_id = info ? int_field(*info, "sourceID") : std::nullopt;
    if (!plugin_id || !stream_type || !source_id || (*plugin_id & 0x0F) != kCodecPluginType) {
        return std::nullopt;
    }

    MediaRef ref;
    ref.source_id = *source_id;
    ref.storage = media_storage(owner.root().version(), *stream_type);
    ref.plugin_id = *plugin_id;
    ref.owner = &owner;
    ref.source = &source;
    if (const Field* bits = direct_field(*info, "uSourceBits")) {
        ref.language_specific = (as_int(bits->value()).value_or(0) & 1) != 0;
    }
    return ref;
}

bool is_source_node(const Node& node) {
    return node.kind() == NodeKind::Object && node.name() == "AkBankSourceData";
}

// The AkBankSourceData nodes of an object, where the parser puts them: in its
// *InitialValues, directly (CAkSound) or in the pSource list (CAkMusicTrack,
// CAkFeedbackNode). The rest of the tree is not walked.
std::vector<const Object*> source_nodes(const Object& obj) {
    std::vector<const Object*> nodes;
    for (const Node* values : obj.children()) {
        if (values->kind() != NodeKind::Object || !values->name().ends_with("InitialValues")) {
            continue;
        }
        for (const Node* child : values->children()) {
            if (is_source_node(*child)) {
                nodes.push_back(static_cast<const Object*>(child));
            } else if (child->kind() == NodeKind::List && child->name() == "pSource") {
                for (const Node* item : child->children()) {
                    if (is_source_node(*item)) {
                        nodes.push_back(static_cast<const Object*>(item));
                    }
                }
            }
        }
    }
    return nodes;
}

}  // namespace

MediaStorage media_storage(std::uint32_t version, std::int64_t stream_type) noexcept {
    // AkBank::AKBKSourceType changed order in v112
    if (version <= 89) {
        return stream_type == 1   ? MediaStorage::Streamed
               : stream_type == 2 ? MediaStorage::Prefetch
                                  : MediaStorage::Bank;
    }
    return stream_type == 1 ? MediaStorage::Prefetch : stream_type == 2 ? MediaStorage::Streamed : MediaStorage::Bank;
}

std::int64_t stream_type(std::uint32_t version, MediaStorage storage) noexcept {
    switch (storage) {
        case MediaStorage::Bank: return 0;
        case MediaStorage::Prefetch: return version <= 89 ? 2 : 1;
        case MediaStorage::Streamed: return version <= 89 ? 1 : 2;
    }
    return 0;
}

std::vector<const Object*> hirc_items(const Root& bank) {
    std::vector<const Object*> items;
    const Node* chunk = detail::direct_child(bank, NodeKind::Object, "HircChunk");
    const Node* list = chunk ? detail::direct_child(*chunk, NodeKind::List, "listLoadedItem") : nullptr;
    if (!list) {
        return items;
    }
    for (const auto& item : list->children()) {
        if (item->kind() == NodeKind::Object) {
            items.push_back(static_cast<const Object*>(item));
        }
    }
    return items;
}

std::vector<std::uint8_t> MediaData::bytes() const {
    return payload->read_bytes(offset, size);
}

Hierarchy::Hierarchy(std::span<const Root* const> banks) {
    for (const Root* bank : banks) {
        for (const Object* item : hirc_items(*bank)) {
            objects_.push_back(item);
            if (const auto key = id(*item)) {
                by_id_[*key].push_back(item);
            }
        }

        // DIDX entries point into the payload of DATA
        const auto chunks = detail::media_chunks(*bank);
        if (!chunks.payload) {
            continue;
        }
        const auto payload_size = chunks.payload->byte_count();
        for (const Object* entry : chunks.entries) {
            const auto media_id = int_field(*entry, "id");
            const auto offset = int_field(*entry, "uOffset");
            const auto size = int_field(*entry, "uSize");
            if (!media_id || !offset || !size || *offset < 0 || *size < 0) {
                continue;
            }
            const auto start = static_cast<std::size_t>(*offset);
            const auto length = static_cast<std::size_t>(*size);
            if (start <= payload_size && length <= payload_size - start) {  // broken entries are ignored
                media_.try_emplace(*media_id, MediaData{bank, chunks.payload, start, length});
            }
        }
    }

    for (const Object* item : objects_) {
        if (const Object* up = is_bus(*item) ? parent(*item) : nullptr) {
            child_busses_[up].push_back(item);
        }
    }
}

bool Hierarchy::is_bus(const Object& obj) {
    return obj.name() == "CAkBus" || obj.name() == "CAkAuxBus";
}

bool Hierarchy::is_event(const Object& obj) {
    return obj.name() == "CAkEvent" || obj.name() == "CAkDialogueEvent";
}

bool Hierarchy::is_action(const Object& obj) {
    return obj.name().starts_with("CAkAction");
}

const Field* Hierarchy::id_field(const Object& obj) {
    if (const Field* field = direct_field(obj, "ulID")) {
        return field;
    }
    return direct_field(obj, "ulStateID");
}

std::optional<std::int64_t> Hierarchy::id(const Object& obj) {
    const Field* field = id_field(obj);
    return field ? as_int(field->value()) : std::nullopt;
}

const Object* Hierarchy::object(std::int64_t id) const {
    const auto it = by_id_.find(id);
    return it == by_id_.end() ? nullptr : it->second.front();
}

const Object* Hierarchy::object(std::int64_t id, const Object& near) const {
    const auto it = by_id_.find(id);
    if (it == by_id_.end()) {
        return nullptr;
    }
    const auto same_bank =
        std::ranges::find_if(it->second, [&near](const Object* obj) { return &obj->root() == &near.root(); });
    return same_bank != it->second.end() ? *same_bank : it->second.front();
}

std::vector<const Object*> Hierarchy::objects() const {
    return objects_;
}

std::vector<const Object*> Hierarchy::events() const {
    std::vector<const Object*> events;
    std::ranges::copy_if(objects_, std::back_inserter(events), [](const Object* obj) { return is_event(*obj); });
    return events;
}

std::vector<const Object*> Hierarchy::objects_by_ids(std::span<const Field* const> fields, const Object& near) const {
    std::vector<const Object*> result;
    for (const Field* field : fields) {
        if (const auto value = as_int(field->value())) {
            if (const Object* obj = object(*value, near)) {
                result.push_back(obj);
            }
        }
    }
    return result;
}

std::vector<const Object*> Hierarchy::actions(const Object& event) const {
    return objects_by_ids(find_fields(event, "ulActionID"), event);
}

const Object* Hierarchy::target(const Object& action) const {
    const Field* field = find_field(action, "idExt");
    if (!field) {
        field = find_field(action, "ulTargetID");  // v65 and older
    }
    const auto value = field ? as_int(field->value()) : std::nullopt;
    return value ? object(*value, action) : nullptr;
}

const Object* Hierarchy::parent(const Object& obj) const {
    const Field* field = find_field(obj, is_bus(obj) ? "OverrideBusId" : "DirectParentID");
    const auto value = field ? as_int(field->value()) : std::nullopt;
    return value ? object(*value, obj) : nullptr;
}

std::vector<const Object*> Hierarchy::children(const Object& obj) const {
    if (obj.name() == "CAkDialogueEvent") {
        return objects_by_ids(find_fields(obj, "audioNodeId"), obj);
    }
    if (is_bus(obj)) {
        const auto it = child_busses_.find(&obj);
        return it == child_busses_.end() ? std::vector<const Object*>{} : it->second;
    }
    return objects_by_ids(find_fields(obj, "ulChildID"), obj);
}

std::vector<MediaRef> Hierarchy::sources(const Object& obj) {
    std::vector<MediaRef> refs;
    for (const Object* node : source_nodes(obj)) {
        if (const auto ref = source_ref(obj, *node)) {
            refs.push_back(*ref);
        }
    }
    return refs;
}

std::vector<MediaRef> Hierarchy::media(const Object& obj) const {
    std::vector<MediaRef> media;
    std::unordered_set<const Object*> visited;
    collect_media(obj, media, visited);
    return media;
}

void Hierarchy::collect_media(const Object& obj, std::vector<MediaRef>& media,
                              std::unordered_set<const Object*>& visited) const {
    if (!visited.insert(&obj).second) {
        return;
    }

    if (obj.name() == "CAkEvent") {
        for (const Object* action : actions(obj)) {
            collect_media(*action, media, visited);
        }
        return;
    }
    if (is_action(obj)) {
        // only play actions start sounds; PlayEvent targets another event
        if (obj.name().starts_with("CAkActionPlay")) {
            if (const Object* played = target(obj)) {
                collect_media(*played, media, visited);
            }
        }
        return;
    }

    std::ranges::copy(sources(obj), std::back_inserter(media));
    for (const Object* child : children(obj)) {
        collect_media(*child, media, visited);
    }
}

std::optional<MediaData> Hierarchy::find_media(std::int64_t source_id) const {
    const auto it = media_.find(source_id);
    if (it == media_.end()) {
        return std::nullopt;
    }
    return it->second;
}

}  // namespace wwiser
