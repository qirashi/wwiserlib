#pragma once

#include <wwiser/finder.h>
#include <wwiser/node.h>

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

// Direct lookups in a parsed bank shared by Hierarchy and bank editing.

namespace wwiser::detail {

inline const Node* direct_child(const Node& node, NodeKind kind, std::string_view name) {
    for (const auto& child : node.children()) {
        if (child->kind() == kind && child->name() == name) {
            return child;
        }
    }
    return nullptr;
}

inline std::optional<std::int64_t> int_field(const Node& node, std::string_view name) {
    const Field* field = direct_field(node, name);
    return field ? as_int(field->value()) : std::nullopt;
}

// DIDX entries (MediaIndex/pLoadedMedia/MediaHeader) and the DATA payload.
struct MediaChunks {
    std::vector<const Object*> entries;
    const Field* payload = nullptr;  // DataChunk/pData
};

inline MediaChunks media_chunks(const Root& bank) {
    MediaChunks chunks;
    const Node* index = direct_child(bank, NodeKind::Object, "MediaIndex");
    const Node* data = direct_child(bank, NodeKind::Object, "DataChunk");
    const Node* list = index ? direct_child(*index, NodeKind::List, "pLoadedMedia") : nullptr;
    chunks.payload = data ? direct_field(*data, "pData") : nullptr;
    if (list) {
        for (const auto& entry : list->children()) {
            chunks.entries.push_back(static_cast<const Object*>(entry));
        }
    }
    return chunks;
}

// Fields of a tree the caller may change (the tree itself is never const).
template <class T>
T& editable(const T& node) noexcept {
    return const_cast<T&>(node);
}

}  // namespace wwiser::detail
