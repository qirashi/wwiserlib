// Parsing a part of a bank again and comparing layouts, to check edits.

#include "layout.h"
#include "parser/chunks.h"

#include <wwiser/bank_edit.h>
#include <wwiser/parser.h>
#include <wwiser/writer.h>

#include <algorithm>
#include <optional>
#include <vector>

namespace wwiser {
namespace {

bool is_hirc_item(const Node& node) {
    const Node* list = node.parent();
    return node.kind() == NodeKind::Object && list && list->kind() == NodeKind::List &&
           list->name() == "listLoadedItem";
}

const Object* hirc_item_of(const Node& node) {
    for (const Node* up = &node; up; up = up->parent()) {
        if (is_hirc_item(*up)) {
            return static_cast<const Object*>(up);
        }
    }
    return nullptr;
}

std::unique_ptr<Root> parse_item_alone(const Object& item, const Field* unpatched) {
    const Root& bank = item.root();
    auto reader = std::make_unique<Reader>(detail::node_bytes_for_check(item, unpatched));
    reader->set_big_endian(bank.big_endian());
    auto root = std::make_unique<Root>(std::move(reader), bank.filename(), bank.path());
    root->set_version(bank.version());
    root->set_custom(bank.custom());
    root->set_feedback(bank.feedback());
    if (const auto subversion = bank.subversion()) {
        root->set_subversion(*subversion);
    }
    detail::process_hirc_item(root->node(item.name()));
    return root;
}

bool same_part(const FieldPart& a, const FieldPart& b) noexcept {
    return a.name == b.name && a.type == b.type && a.shift == b.shift && a.mask == b.mask;
}

void flatten(const Node& node, std::vector<const Node*>& out) {
    out.push_back(&node);
    for (const Node* child : node.children()) {
        flatten(*child, out);
    }
}

// Offset and size of a node that has bytes of its own.
struct Extent {
    std::size_t offset = 0;
    std::size_t size = 0;
};

std::optional<Extent> extent_of(const Node& node) {
    if (node.kind() == NodeKind::Field) {
        const auto& field = static_cast<const Field&>(node);
        return Extent{field.offset(), field.size()};
    }
    if (node.kind() == NodeKind::Skip) {
        const auto& skip = static_cast<const SkipNode&>(node);
        return Extent{skip.offset(), skip.size()};
    }
    return std::nullopt;
}

std::size_t start_of(const std::vector<const Node*>& nodes) {
    for (const Node* node : nodes) {
        if (const auto extent = extent_of(*node)) {
            return extent->offset;
        }
    }
    return 0;
}

bool same_node(const Node& a, std::size_t a_start, const Node& b, std::size_t b_start) {
    if (a.kind() != b.kind() || a.name() != b.name()) {
        return false;
    }
    if (a.kind() == NodeKind::Field) {
        const auto& fa = static_cast<const Field&>(a);
        const auto& fb = static_cast<const Field&>(b);
        if (fa.type() != fb.type() || fa.parts_from_other() != fb.parts_from_other() ||
            !std::ranges::equal(fa.parts(), fb.parts(), same_part)) {
            return false;
        }
    }
    const auto a_extent = extent_of(a);
    const auto b_extent = extent_of(b);
    if (!a_extent) {
        return true;
    }
    return a_extent->size == b_extent->size && a_extent->offset - a_start == b_extent->offset - b_start;
}

}  // namespace

std::unique_ptr<Root> parse_part_again(const Node& node) {
    const Field* unpatched = node.kind() == NodeKind::Field && static_cast<const Field&>(node).is_size()
                                 ? static_cast<const Field*>(&node)
                                 : nullptr;
    if (const Object* item = hirc_item_of(node)) {
        return parse_item_alone(*item, unpatched);
    }
    if (unpatched) {
        const Root& bank = node.root();
        ParseOptions options;
        const auto xorpad = bank.reader().xorpad();
        if (!xorpad.empty()) {
            options.xorpad.emplace(xorpad.begin(), xorpad.end());
        }
        auto root = parse_reader(detail::write_bank_reader(bank, unpatched), bank.filename(), bank.path(), options);
        root->set_names(bank.shared_names());
        return root;
    }
    return BankImage(node.root()).parse();
}

bool same_layout(const Node& a, const Node& b) {
    std::vector<const Node*> a_nodes;
    std::vector<const Node*> b_nodes;
    flatten(a, a_nodes);
    flatten(b, b_nodes);
    if (a_nodes.size() != b_nodes.size()) {
        return false;
    }
    const auto a_start = start_of(a_nodes);
    const auto b_start = start_of(b_nodes);
    for (std::size_t i = 0; i < a_nodes.size(); ++i) {
        if (!same_node(*a_nodes[i], a_start, *b_nodes[i], b_start)) {
            return false;
        }
    }
    return true;
}

}  // namespace wwiser
