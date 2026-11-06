#include "tree_access.h"

#include <wwiser/bank_edit.h>
#include <wwiser/errors.h>
#include <wwiser/finder.h>
#include <wwiser/hierarchy.h>
#include <wwiser/references.h>

#include <string_view>

namespace wwiser {
namespace {

using detail::editable;

bool is_id_field(const Field& field) {
    return field.type() == FieldType::Tid || field.type() == FieldType::Sid;
}

bool is_reference(const Field& field, std::int64_t id) {
    return is_id_field(field) && field.int_value() == id;
}

void collect_fields(Node& node, std::int64_t id, const Field* own, std::vector<Field*>& found) {
    for (const auto& child : node.children()) {
        if (child->kind() == NodeKind::Field) {
            auto& field = static_cast<Field&>(*child);
            if (&field != own && is_reference(field, id)) {
                found.push_back(&field);
            }
        }
        collect_fields(*child, id, own, found);
    }
}

// The list item a field is in, if its parent is one of that name.
Object* item_of(const Field& field, std::string_view item) {
    Node* parent = field.parent();
    const bool matches = parent && parent->kind() == NodeKind::Object && parent->name() == item && parent->parent() &&
                         parent->parent()->kind() == NodeKind::List;
    return matches ? static_cast<Object*>(parent) : nullptr;
}

// A NodeID of a switch package: the field goes, ulNumItems counts one less.
void remove_switch_node(Field& node) {
    Node* list = node.parent();
    Node* package = list ? list->parent() : nullptr;
    Field* count = package ? find_field(*package, "ulNumItems") : nullptr;
    if (!count) {
        throw Error("NodeID outside of a switch package");
    }
    count->set_value(count->int_value() - 1);
    node.root().remove_node(node);
}

// What the reference becomes; actions on the object are only noted, they go
// after every field is fixed (their fields are among them).
ReferenceFix fix_reference(Object& object, Field& field, std::int64_t id) {
    const std::string_view name = field.name();
    if (name == "ulChildID") {
        remove_child(object, id);
        return ReferenceFix::Child;
    }
    if (name == "NodeID" && field.parent() && field.parent()->name() == "NodeList") {
        remove_switch_node(field);
        return ReferenceFix::SwitchNode;
    }
    struct ItemFix {
        std::string_view field;
        std::string_view item;
        ReferenceFix fix;
    };
    static constexpr ItemFix kItems[] = {
        {"ulPlayID", "AkPlaylistItem", ReferenceFix::PlaylistItem},
        {"ulNodeID", "AkSwitchNodeParams", ReferenceFix::SwitchParams},
        {"ulAssociatedChildID", "CAssociatedChildData", ReferenceFix::LayerChild},
        {"ulActionID", "Action", ReferenceFix::EventAction},
    };
    for (const auto& item_fix : kItems) {
        if (name != item_fix.field) {
            continue;
        }
        if (Object* item = item_of(field, item_fix.item)) {
            remove_item(*item);
            return item_fix.fix;
        }
    }
    if (name == "idExt" && Hierarchy::is_action(object)) {
        return ReferenceFix::Action;
    }
    return ReferenceFix::Kept;
}

}  // namespace

std::vector<Reference> references(std::span<const Root* const> banks, std::int64_t id) {
    std::vector<Reference> found;
    for (const Root* bank : banks) {
        for (const Object* object : hirc_items(*bank)) {
            const Field* own = Hierarchy::id_field(*object);
            for (const Node* node : find_all(*object, NodeQuery::valued(id))) {
                if (node->kind() != NodeKind::Field || node == own) {
                    continue;
                }
                const auto& field = static_cast<const Field&>(*node);
                if (is_id_field(field)) {
                    found.push_back({object, &field});
                }
            }
        }
    }
    return found;
}

std::vector<DroppedReference> drop_references(Root& bank, std::int64_t id, const ObjectFilter& changes) {
    std::vector<DroppedReference> dropped;
    std::vector<std::int64_t> actions;
    for (const Object* item : hirc_items(bank)) {
        Object& object = editable(*item);
        const auto object_id = Hierarchy::id(object).value_or(0);
        if (changes && !changes(object_id)) {
            continue;
        }
        std::vector<Field*> fields;
        collect_fields(object, id, Hierarchy::id_field(object), fields);
        for (Field* field : fields) {
            std::string name(field->name());  // the field may go with the fix
            const auto fix = fix_reference(object, *field, id);
            if (fix == ReferenceFix::Action) {
                actions.push_back(object_id);
            }
            dropped.push_back({object_id, std::move(name), fix});
        }
    }
    for (const auto action : actions) {
        remove_hirc_object(bank, action);
        const auto entries = drop_references(bank, action);
        dropped.insert(dropped.end(), entries.begin(), entries.end());
    }
    return dropped;
}

}  // namespace wwiser
