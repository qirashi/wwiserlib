#pragma once

#include <wwiser/node.h>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Searches a bank tree by node name, field type or field value.
// Parts of fields (bits) aren't nodes: find_value and find_values look at them too.

namespace wwiser {

// A node matches if any of the lists matches (an empty list matches nothing).
struct NodeQuery {
    std::vector<std::string> names;    // object, list or field name
    std::vector<std::string> types;    // field type: "u32", "sid", "bit3"...
    std::vector<std::int64_t> values;  // integer field values

    static NodeQuery named(std::string_view name);
    static NodeQuery typed(std::string_view type);
    static NodeQuery valued(std::int64_t value);
};

// All matching nodes below `start` (not `start` itself). Upper levels are
// searched first: all children, then the children of each child, and so on.
std::vector<const Node*> find_all(const Node& start, const NodeQuery& query);

// First match in the same order, or nullptr.
const Node* find_first(const Node& start, const NodeQuery& query);

// A field with that name among the children of `node` (not deeper).
const Field* direct_field(const Node& node, std::string_view name);

// First field / object with that name below `start`.
const Field* find_field(const Node& start, std::string_view name);
const Object* find_object(const Node& start, std::string_view name);

// All fields with that name below `start`.
std::vector<const Field*> find_fields(const Node& start, std::string_view name);

// The same for values: fields and parts of fields (bits), which aren't
// nodes. A field is searched before its parts, in the order above.
FieldRef direct_value(const Node& node, std::string_view name);  // also the parts of a field `node`'s children
FieldRef find_value(const Node& start, std::string_view name);
std::vector<FieldRef> find_values(const Node& start, std::string_view name);

// Where a node is in its bank: its index among the children of its parent,
// from the root down. node_at finds it again, also in the bank parsed again
// from its bytes (rebuild, BankImage): the tree is the same then.
std::vector<std::uint32_t> node_path(const Node& node);
const Node* node_at(const Root& bank, std::span<const std::uint32_t> path);

// The same for editing (Field::set_value). Tree nodes are never const
// objects, so the casts are safe.
inline Field* direct_field(Node& node, std::string_view name) {
    return const_cast<Field*>(direct_field(static_cast<const Node&>(node), name));
}
inline Field* find_field(Node& start, std::string_view name) {
    return const_cast<Field*>(find_field(static_cast<const Node&>(start), name));
}
inline Object* find_object(Node& start, std::string_view name) {
    return const_cast<Object*>(find_object(static_cast<const Node&>(start), name));
}
inline std::vector<Field*> find_fields(Node& start, std::string_view name) {
    std::vector<Field*> fields;
    for (const Field* field : find_fields(static_cast<const Node&>(start), name)) {
        fields.push_back(const_cast<Field*>(field));
    }
    return fields;
}

}  // namespace wwiser
