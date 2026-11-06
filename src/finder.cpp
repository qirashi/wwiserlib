#include <wwiser/finder.h>

#include <algorithm>
#include <memory>

namespace wwiser {
namespace {

bool matches(const Node& node, const NodeQuery& query) {
    const auto name = node.name();
    if (!name.empty() && std::ranges::find(query.names, name) != query.names.end()) {
        return true;
    }
    if (node.kind() != NodeKind::Field) {
        return false;
    }
    const auto& field = static_cast<const Field&>(node);
    if (!query.types.empty() && std::ranges::find(query.types, field.type_name()) != query.types.end()) {
        return true;
    }
    if (query.values.empty()) {
        return false;  // reading the value is the slow part of a search by name
    }
    const auto value = as_int(field.value());
    return value && std::ranges::find(query.values, *value) != query.values.end();
}

class Search {
public:
    Search(const NodeQuery& query, bool first_only) : query_(query), first_only_(first_only) {}

    // Tests a level, then descends into each node of it.
    void level(std::span<Node* const> nodes) {
        for (const auto& node : nodes) {
            if (matches(*node, query_)) {
                results_.push_back(node);
                if (done()) {
                    return;
                }
            }
        }
        for (const auto& node : nodes) {
            level(node->children());
            if (done()) {
                return;
            }
        }
    }

    std::vector<const Node*> results() && { return std::move(results_); }

private:
    bool done() const noexcept { return first_only_ && !results_.empty(); }

    const NodeQuery& query_;
    bool first_only_;
    std::vector<const Node*> results_;
};

std::vector<const Node*> search(const Node& start, const NodeQuery& query, bool first_only) {
    Search search(query, first_only);
    search.level(start.children());
    return std::move(search).results();
}

}  // namespace

NodeQuery NodeQuery::named(std::string_view name) {
    NodeQuery query;
    query.names.emplace_back(name);
    return query;
}

NodeQuery NodeQuery::typed(std::string_view type) {
    NodeQuery query;
    query.types.emplace_back(type);
    return query;
}

NodeQuery NodeQuery::valued(std::int64_t value) {
    NodeQuery query;
    query.values.push_back(value);
    return query;
}

std::vector<const Node*> find_all(const Node& start, const NodeQuery& query) {
    return search(start, query, false);
}

const Node* find_first(const Node& start, const NodeQuery& query) {
    const auto results = search(start, query, true);
    return results.empty() ? nullptr : results.front();
}

const Field* direct_field(const Node& node, std::string_view name) {
    for (const auto& child : node.children()) {
        if (child->kind() == NodeKind::Field && child->name() == name) {
            return static_cast<const Field*>(child);
        }
    }
    return nullptr;
}

const Field* find_field(const Node& start, std::string_view name) {
    for (const Node* node : find_all(start, NodeQuery::named(name))) {
        if (node->kind() == NodeKind::Field) {
            return static_cast<const Field*>(node);
        }
    }
    return nullptr;
}

const Object* find_object(const Node& start, std::string_view name) {
    for (const Node* node : find_all(start, NodeQuery::named(name))) {
        if (node->kind() == NodeKind::Object) {
            return static_cast<const Object*>(node);
        }
    }
    return nullptr;
}

std::vector<const Field*> find_fields(const Node& start, std::string_view name) {
    std::vector<const Field*> fields;
    for (const Node* node : find_all(start, NodeQuery::named(name))) {
        if (node->kind() == NodeKind::Field) {
            fields.push_back(static_cast<const Field*>(node));
        }
    }
    return fields;
}

namespace {

// As Search, for values: a level of nodes, then below each of them, the
// parts of a field being the level below it.
class ValueSearch {
public:
    ValueSearch(std::string_view name, bool first_only) : name_(name), first_only_(first_only) {}

    void level(std::span<Node* const> nodes) {
        for (const auto& node : nodes) {
            if (node->kind() == NodeKind::Field && node->name() == name_ && add(static_cast<const Field&>(*node))) {
                return;
            }
        }
        for (const auto& node : nodes) {
            if (node->kind() == NodeKind::Field) {
                parts(static_cast<const Field&>(*node));
            } else {
                level(node->children());
            }
            if (done()) {
                return;
            }
        }
    }

    std::vector<FieldRef> results() && { return std::move(results_); }

private:
    void parts(const Field& field) {
        const auto all = field.parts();
        for (std::size_t i = 0; i < all.size() && !done(); ++i) {
            if (all[i].name == name_) {
                add(FieldRef(field, i));
            }
        }
    }

    bool add(FieldRef value) {
        results_.push_back(value);
        return done();
    }

    bool done() const noexcept { return first_only_ && !results_.empty(); }

    std::string_view name_;
    bool first_only_;
    std::vector<FieldRef> results_;
};

std::vector<FieldRef> search_values(const Node& start, std::string_view name, bool first_only) {
    ValueSearch search(name, first_only);
    search.level(start.children());
    return std::move(search).results();
}

}  // namespace

FieldRef direct_value(const Node& node, std::string_view name) {
    for (const auto& child : node.children()) {
        if (child->kind() != NodeKind::Field) {
            continue;
        }
        const auto& field = static_cast<const Field&>(*child);
        if (field.name() == name) {
            return field;
        }
        if (const auto part = field.find_part(name)) {
            return FieldRef(field, *part);
        }
    }
    return {};
}

FieldRef find_value(const Node& start, std::string_view name) {
    const auto found = search_values(start, name, true);
    return found.empty() ? FieldRef{} : found.front();
}

std::vector<FieldRef> find_values(const Node& start, std::string_view name) {
    return search_values(start, name, false);
}

std::vector<std::uint32_t> node_path(const Node& node) {
    std::vector<std::uint32_t> path;
    for (const Node* at = &node; at->parent(); at = at->parent()) {
        const auto siblings = at->parent()->children();
        const auto it = std::ranges::find(siblings, at);
        path.push_back(static_cast<std::uint32_t>(it - siblings.begin()));
    }
    std::ranges::reverse(path);
    return path;
}

const Node* node_at(const Root& bank, std::span<const std::uint32_t> path) {
    const Node* at = &bank;
    for (const auto index : path) {
        const auto children = at->children();
        if (index >= children.size()) {
            return nullptr;
        }
        at = children[index];
    }
    return at;
}

}  // namespace wwiser
