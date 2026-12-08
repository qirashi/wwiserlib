#include "tree_helpers.h"

using namespace wwiser;

namespace {

BankBuilder bank_with_hirc(const BankBuilder& hirc) {
    BankBuilder bank;
    bank.chunk("BKHD", bank_header_v135(1)).chunk("HIRC", hirc);
    return bank;
}

const ErrorNode& find_error(const Node& node) {
    const auto& children = node.children();
    const auto it = std::ranges::find_if(children, [](const auto& child) { return child->kind() == NodeKind::Error; });
    REQUIRE(it != children.end());
    return static_cast<const ErrorNode&>(**it);
}

}  // namespace

TEST_CASE("parses an event and its play action") {
    BankBuilder hirc;
    hirc.u32(2);
    hirc.u8(0x04).u32(9).u32(1001).u8(1).u32(2002);  // CAkEvent: one action (var count)
    hirc.u8(0x03).u32(18).u32(2002).u16(0x0403);     // CAkActionPlay
    hirc.u32(3003).u8(0);                            // idExt, idExt_4
    hirc.u8(0).u8(0);                                // empty prop bundles
    hirc.u8(0x04).u32(4004);                         // fade curve, bankID

    const auto root = parse(bank_with_hirc(hirc));
    CHECK(root->error_count() == 0);
    CHECK(root->skip_count() == 0);

    const Node& items = hirc_item_list(*root);
    REQUIRE(items.children().size() == 2);

    const Object& event = child_object(items, 0);
    CHECK(event.name() == "CAkEvent");
    const Object& event_values = object_of(event, "EventInitialValues");
    CHECK(field_of(event_values, "ulActionListSize").type() == FieldType::Var);
    const Node& actions = child_of(event_values, NodeKind::List, "actions");
    CHECK(field_of(child_object(actions, 0), "ulActionID").int_value() == 2002);

    const Object& action = child_object(items, 1);
    CHECK(action.name() == "CAkActionPlay");
    const Object& action_values = object_of(action, "ActionInitialValues");
    CHECK(field_of(action_values, "idExt").int_value() == 3003);
    const Object& play = object_of(action_values, "PlayActionParams");
    const Field& fade = field_of(play, "byBitVector");
    CHECK(fade.parts().size() == 1);  // eFadeCurve
    CHECK(field_of(play, "bankID").int_value() == 4004);
}

TEST_CASE("unknown action type is an error inside the object") {
    BankBuilder hirc;
    hirc.u32(2);
    hirc.u8(0x03).u32(6).u32(1).u16(0x7F00);  // no such action
    hirc.u8(0x04).u32(5).u32(2).u8(0);        // next object still parsed

    const auto root = parse(bank_with_hirc(hirc));
    CHECK(root->error_count() == 1);

    const Node& items = hirc_item_list(*root);
    REQUIRE(items.children().size() == 2);
    CHECK(find_error(child_object(items, 0)).message() == "Unknown action type 07f00 ");
    CHECK(child_object(items, 1).name() == "CAkEvent");
}

TEST_CASE("unknown HIRC types become skipped blocks") {
    BankBuilder hirc;
    hirc.u32(1);
    hirc.u8(0x30).u32(4).u32(111);

    const auto root = parse(bank_with_hirc(hirc));
    CHECK(root->error_count() == 0);
    CHECK(root->skip_count() == 1);

    const Object& item = child_object(hirc_item_list(*root), 0);
    CHECK(item.name() == "AkListLoadedItem");
    CHECK(item.children().back()->kind() == NodeKind::Skip);
}

TEST_CASE("SidechainMix is only parsed from v168") {
    BankBuilder hirc;
    hirc.u32(1).u8(0x17).u32(12).u32(1).u32(2).u32(0);

    const auto older = parse(bank_with_hirc(hirc));
    CHECK(older->error_count() == 0);
    CHECK(older->skip_count() == 1);
    const auto& item = child_object(hirc_item_list(*older), 0);
    CHECK(item.name() == "AkListLoadedItem");
    CHECK(field_of(item, "eHircType").formatter()->lookup_table() == nullptr);

    BankBuilder header;
    header.u32(168).u32(1).u32(0).u32(16).u32(0).u32(0).zeros(16);
    BankBuilder bank;
    bank.chunk("BKHD", header).chunk("HIRC", hirc);

    const auto newer = parse(bank);
    CHECK(newer->error_count() == 0);
    CHECK(newer->skip_count() == 0);
    CHECK(child_object(hirc_item_list(*newer), 0).name() == "CAkSidechainMixIndexable");
}

TEST_CASE("object overflowing its chunk is recorded as an error") {
    BankBuilder hirc;
    hirc.u32(1);
    hirc.u8(0x02).u32(100);  // claims 100 bytes, chunk has none left

    const auto root = parse(bank_with_hirc(hirc));
    CHECK(root->error_count() == 1);
    CHECK(has_error(child_object(*root, 1)));
}
