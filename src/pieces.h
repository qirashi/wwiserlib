#pragma once

#include <wwiser/errors.h>
#include <wwiser/node.h>

#include <algorithm>
#include <cstddef>
#include <format>
#include <optional>
#include <vector>

// Bytes of the original data owned by the nodes of a tree. Writing, removing
// and inserting work with these instead of the tree order (prop bundles keep
// all ids, then all values, but the tree pairs them).

namespace wwiser::detail {

// A node that owns bytes: a physical field or a skip.
struct Piece {
    std::size_t offset = 0;
    std::size_t size = 0;
    const Node* node = nullptr;

    std::size_t end() const noexcept { return offset + size; }
};

inline void collect_pieces(const Node& node, std::vector<Piece>& pieces) {
    if (node.kind() == NodeKind::Field) {
        const auto& field = static_cast<const Field&>(node);
        pieces.push_back({field.offset(), field.size(), &node});
        return;
    }
    if (node.kind() == NodeKind::Skip) {
        const auto& skip = static_cast<const SkipNode&>(node);
        pieces.push_back({skip.offset(), skip.size(), &node});
        return;
    }
    for (const auto& child : node.children()) {
        collect_pieces(*child, pieces);
    }
}

inline std::vector<Piece> sorted_pieces(const Node& node) {
    std::vector<Piece> pieces;
    collect_pieces(node, pieces);
    std::ranges::stable_sort(pieces, {}, &Piece::offset);
    return pieces;
}

inline bool is_within(const Node* node, const Node& ancestor) noexcept {
    for (; node; node = node->parent()) {
        if (node == &ancestor) {
            return true;
        }
    }
    return false;
}

inline std::size_t depth(const Node& node) noexcept {
    std::size_t result = 0;
    for (const Node* parent = node.parent(); parent; parent = parent->parent()) {
        ++result;
    }
    return result;
}

struct Extent {
    std::size_t start = 0;
    std::size_t end = 0;
};

// Original bytes of a node stored in one piece: its fields and skips, the
// bytes of removed nodes between them, up to its bound. Throws if other data
// is in between (prop bundle items); nullopt if the node owns no bytes.
inline std::optional<Extent> contiguous_extent(const Root& root, const Node& node) {
    const auto pieces = sorted_pieces(node);
    if (pieces.empty()) {
        return std::nullopt;
    }
    Extent extent{pieces.front().offset, pieces.front().offset};
    const auto& removals = root.removals();
    for (const Piece& piece : pieces) {
        while (extent.end < piece.offset) {
            const auto removal = std::ranges::find(removals, extent.end, &Removal::offset);
            if (removal == removals.end()) {
                throw Error(std::format("{} is not stored in one piece", node.name()));
            }
            extent.end += removal->size;
        }
        extent.end = std::max(extent.end, piece.end());
    }
    if (node.kind() == NodeKind::Object) {
        if (const auto bound = static_cast<const Object&>(node).bound_end()) {
            extent.end = std::max(extent.end, *bound);
        }
    }
    return extent;
}

// Original offset right after the bytes of the nodes before `node`: where
// bytes inserted in front of an empty node go.
inline std::size_t position_before(const Node& node) {
    const Node* parent = node.parent();
    if (!parent) {
        return 0;
    }
    const auto& siblings = parent->children();
    auto it = std::ranges::find(siblings, &node);
    while (it != siblings.begin()) {
        --it;
        const auto pieces = sorted_pieces(**it);
        if (!pieces.empty()) {
            return std::ranges::max(pieces, {}, &Piece::end).end();
        }
    }
    return position_before(*parent);
}

// Original offset right after the bytes of `node` (or where they would be).
inline std::size_t position_after(const Root& root, const Node& node) {
    if (const auto extent = contiguous_extent(root, node)) {
        return extent->end;
    }
    return position_before(node);
}

// Original offset where the bytes of `node` start.
inline std::size_t position_of(const Root& root, const Node& node) {
    if (const auto extent = contiguous_extent(root, node)) {
        return extent->start;
    }
    return position_before(node);
}

}  // namespace wwiser::detail
