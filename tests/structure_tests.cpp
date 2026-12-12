#include "sample_banks.h"
#include "testdata_files.h"
#include "tree_helpers.h"

#include <span>
#include <string_view>

using namespace wwiser;

namespace {

std::string_view text_of(std::span<const std::uint8_t> bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

std::int64_t value_of(const Node& node, std::string_view name) {
    const Field* field = find_field(node, name);
    REQUIRE(field);
    return field->int_value();
}

const Node& hirc_list(const Root& bank) {
    return child_of(*find_object(bank, "HircChunk"), NodeKind::List, "listLoadedItem");
}

std::vector<std::int64_t> hirc_ids(const Root& bank) {
    std::vector<std::int64_t> ids;
    for (const auto& item : hirc_list(bank).children()) {
        ids.push_back(Hierarchy::id(static_cast<const Object&>(*item)).value_or(0));
    }
    return ids;
}

std::vector<std::int64_t> child_ids(const Node& object) {
    std::vector<std::int64_t> ids;
    for (const Field* field : find_fields(*find_object(object, "Children"), "ulChildID")) {
        ids.push_back(field->int_value());
    }
    return ids;
}

std::unique_ptr<Root> checked_rebuild(const Root& bank) {
    auto again = rebuild(bank);
    REQUIRE(again->error_count() == 0);
    WriteStats stats;
    CHECK(write_bank(*again, &stats) == write_bank(bank));  // nothing left to apply
    CHECK(stats.uncovered_bytes == 0);
    return again;
}

// Offset of DATA's payload in the file: Wwise aligns it to 16.
std::size_t payload_offset(const Root& bank) {
    return find_field(bank, "pData")->offset();
}

// The event bank without DIDX and DATA.
BankBuilder bank_without_media() {
    BankBuilder hirc;
    hirc.u32(1);
    hirc.u8(0x04).u32(9).u32(1001).u8(1).u32(2002);  // CAkEvent
    BankBuilder bank;
    bank.chunk("BKHD", bank_header_v135(1)).chunk("HIRC", hirc);
    return bank;
}

const Object& prop_bundle(Root& bank, std::int64_t id) {
    const Object* bundle = find_object(*find_hirc_object(bank, id), "AkPropBundle<AkPropValue,unsigned char>");
    REQUIRE(bundle);
    return *bundle;
}

}  // namespace

TEST_CASE("removed HIRC objects are left out and counted") {
    auto root = parse(event_to_media_bank());
    CHECK_FALSE(remove_hirc_object(*root, 9999));
    REQUIRE(remove_hirc_object(*root, 1001));
    CHECK(value_of(*root, "NumReleasableHircItem") == 3);  // right away
    CHECK(hirc_ids(*root) == std::vector<std::int64_t>{2002, 3003, 4004});

    const auto again = checked_rebuild(*root);
    CHECK(hirc_ids(*again) == std::vector<std::int64_t>{2002, 3003, 4004});
    CHECK(write_bank(*again).size() == event_to_media_bank().data().size() - 14);
}

TEST_CASE("a copied object is inserted and added to its parent") {
    auto root = parse(event_to_media_bank());
    Object& container = *find_hirc_object(*root, 3003);
    insert_hirc_object(*root, copy_hirc_object(*find_hirc_object(*root, 4004), 4005), &container);
    REQUIRE(add_child(container, 4005));
    CHECK_FALSE(add_child(container, 4005));  // pending, still found
    REQUIRE(add_child(container, 4000));      // sorted before 4004
    CHECK(value_of(container, "ulNumChilds") == 3);

    const auto again = checked_rebuild(*root);
    CHECK(hirc_ids(*again) == std::vector<std::int64_t>{1001, 2002, 4005, 3003, 4004});
    CHECK(child_ids(*find_hirc_object(*again, 3003)) == std::vector<std::int64_t>{4000, 4004, 4005});
    CHECK(value_of(*find_hirc_object(*again, 4005), "DirectParentID") == 3003);
    CHECK(value_of(*find_hirc_object(*again, 4005), "sourceID") == 5005);
}

TEST_CASE("children are removed, stored or pending") {
    auto root = parse(event_to_media_bank());
    Object& container = *find_hirc_object(*root, 3003);
    REQUIRE(add_child(container, 4010));
    REQUIRE(remove_child(container, 4010));
    REQUIRE(remove_child(container, 4004));
    CHECK_FALSE(remove_child(container, 4004));
    CHECK_THROWS_AS(add_child(*find_hirc_object(*root, 1001), 1), Error);  // an event has no children

    const auto again = checked_rebuild(*root);
    CHECK(value_of(*find_hirc_object(*again, 3003), "ulNumChilds") == 0);
    CHECK(child_ids(*find_hirc_object(*again, 3003)).empty());
}

TEST_CASE("list items are inserted from node_bytes and removed") {
    auto root = parse(event_to_media_bank());
    const Object& container = *find_hirc_object(*root, 3003);
    const auto& playlist =
        static_cast<const List&>(child_of(*find_object(container, "CAkPlayList"), NodeKind::List, "pItems"));
    auto& items = const_cast<List&>(playlist);
    REQUIRE(items.count_field());
    const auto item = node_bytes(*items.children().front());
    CHECK(item.size() == 8);
    insert_item(items, 1, item);
    insert_item(items, 0, item);
    CHECK(value_of(container, "ulPlayListItem") == 3);

    auto again = checked_rebuild(*root);
    const Object& new_container = *find_hirc_object(*again, 3003);
    CHECK(find_fields(new_container, "ulPlayID").size() == 3);

    remove_item(const_cast<Object&>(*find_object(new_container, "AkPlaylistItem")));
    CHECK(value_of(new_container, "ulPlayListItem") == 2);
    CHECK(checked_rebuild(*again)->error_count() == 0);

    // DIDX entries have no count field: their number comes from the chunk size
    auto& didx = const_cast<Object&>(*find_object(*again, "MediaHeader"));
    CHECK_THROWS_AS(remove_item(didx), Error);
}

TEST_CASE("props are set or added sorted, ids before values") {
    auto root = parse(event_to_media_bank());
    auto& bundle = const_cast<Object&>(prop_bundle(*root, 4004));
    CHECK(set_prop(bundle, 0x08, 4.0));  // added to the empty bundle
    CHECK(set_prop(bundle, 0x00, -6.5));
    CHECK_FALSE(set_prop(bundle, 0x08, 2.0));  // pending, value replaced
    CHECK(set_prop(bundle, 0x3A, std::int64_t{7}));
    CHECK(value_of(bundle, "cProps") == 3);

    auto again = checked_rebuild(*root);
    auto& new_bundle = const_cast<Object&>(prop_bundle(*again, 4004));
    const auto ids = find_fields(new_bundle, "pID");
    const auto values = find_fields(new_bundle, "pValue");
    REQUIRE(ids.size() == 3);
    CHECK(ids[0]->int_value() == 0x00);
    CHECK(ids[1]->int_value() == 0x08);
    CHECK(ids[2]->int_value() == 0x3A);
    CHECK(std::get<double>(values[0]->value()) == -6.5);
    CHECK(std::get<double>(values[1]->value()) == 2.0);
    CHECK(values[2]->int_value() == 7);

    // stored props: existing value set in place, a new one between them
    CHECK_FALSE(set_prop(new_bundle, 0x00, -1.0));
    CHECK(set_prop(new_bundle, 0x06, 1.5));
    const auto third = checked_rebuild(*again);
    CHECK(find_fields(prop_bundle(*third, 4004), "pID")[1]->int_value() == 0x06);
    CHECK(std::get<double>(find_fields(prop_bundle(*third, 4004), "pValue")[0]->value()) == -1.0);

    // items of a prop bundle aren't stored in one piece
    CHECK_THROWS_AS(node_bytes(*child_of(new_bundle, NodeKind::List, "pProps").children().front()), Error);
}

TEST_CASE("bank images compare by their bytes") {
    auto root = parse(event_to_media_bank());
    const BankImage before(*root);
    CHECK(before.same_bytes(BankImage(*checked_rebuild(*root))));
    auto& bundle = const_cast<Object&>(prop_bundle(*root, 4004));
    set_prop(bundle, 0x00, -6.0);
    const BankImage with_prop(*root);
    CHECK_FALSE(before.same_bytes(with_prop));
    CHECK_FALSE(with_prop.same_bytes(before));
    CHECK(with_prop.same_bytes(BankImage(*checked_rebuild(*root))));
}

TEST_CASE("ranges are set or added sorted, a min and a max per prop") {
    auto root = parse(event_to_media_bank());
    auto& ranged = const_cast<Object&>(
        *find_object(*find_hirc_object(*root, 4004), "AkPropBundle<RANGED_MODIFIERS<AkPropValue>>"));
    CHECK_THROWS_AS(set_prop(ranged, 0x00, 1.0), Error);
    CHECK_THROWS_AS(set_prop_range(const_cast<Object&>(prop_bundle(*root, 4004)), 0x00, -1.0, 1.0), Error);
    CHECK(set_prop_range(ranged, 0x02, -100.0, 50.0));
    CHECK(set_prop_range(ranged, 0x00, -3.0, 0.0));
    CHECK_FALSE(set_prop_range(ranged, 0x02, -200.0, 50.0));  // pending, range replaced
    CHECK(value_of(ranged, "cProps") == 2);

    auto again = checked_rebuild(*root);
    auto& new_ranged = const_cast<Object&>(
        *find_object(*find_hirc_object(*again, 4004), "AkPropBundle<RANGED_MODIFIERS<AkPropValue>>"));
    const auto ids = find_fields(new_ranged, "pID");
    const auto mins = find_fields(new_ranged, "min");
    const auto maxes = find_fields(new_ranged, "max");
    REQUIRE(ids.size() == 2);
    CHECK(ids[0]->int_value() == 0x00);
    CHECK(ids[1]->int_value() == 0x02);
    CHECK(std::get<double>(mins[0]->value()) == -3.0);
    CHECK(std::get<double>(maxes[1]->value()) == 50.0);
    CHECK(std::get<double>(mins[1]->value()) == -200.0);

    // a stored range set in place, a new one after the last
    CHECK_FALSE(set_prop_range(new_ranged, 0x00, -6.0, 6.0));
    CHECK(set_prop_range(new_ranged, 0x05, -1.0, 2.0));
    const auto third = checked_rebuild(*again);
    const Object& last = *find_object(*find_hirc_object(*third, 4004), "AkPropBundle<RANGED_MODIFIERS<AkPropValue>>");
    CHECK(find_fields(last, "pID")[2]->int_value() == 0x05);
    CHECK(std::get<double>(find_fields(last, "max")[0]->value()) == 6.0);
    CHECK(std::get<double>(find_fields(last, "max")[2]->value()) == 2.0);
}

TEST_CASE("media is added sorted and removed, DATA stays aligned") {
    auto root = parse(event_to_media_bank());
    const std::vector<std::uint8_t> wem(10, 0x77);
    CHECK_FALSE(add_media(*root, 5005, wem));
    REQUIRE(add_media(*root, 5500, wem));
    REQUIRE(add_media(*root, 9000, wem));
    REQUIRE(replace_media(*root, 9000, std::vector<std::uint8_t>(3, 0x11)));  // pending media too

    const auto media = bank_media(*root);
    REQUIRE(media.size() == 4);
    CHECK(media[1].id == 5500);
    CHECK(media[2].id == 6006);
    CHECK(media[3].size == 3);

    auto again = checked_rebuild(*root);
    CHECK(payload_offset(*again) % 16 == 0);
    const Root* banks[] = {again.get()};
    const Hierarchy hierarchy(banks);
    CHECK(text_of(hierarchy.find_media(5005)->bytes()) == "RIFF");
    CHECK(text_of(hierarchy.find_media(5500)->bytes()) == std::string(10, '\x77'));
    CHECK(text_of(hierarchy.find_media(6006)->bytes()) == "WAVE!");
    CHECK(text_of(hierarchy.find_media(9000)->bytes()) == std::string(3, '\x11'));

    REQUIRE(remove_media(*again, 5005));
    CHECK_FALSE(remove_media(*again, 5005));
    const auto third = checked_rebuild(*again);
    CHECK(bank_media(*third).size() == 3);
    CHECK(payload_offset(*third) % 16 == 0);
    CHECK(value_of(*find_hirc_object(*third, 4004), "sourceID") == 5005);  // sources aren't changed
}

TEST_CASE("the first media of a bank creates DIDX and DATA, the last removes them") {
    auto root = parse(bank_without_media());
    REQUIRE(add_media(*root, 300, std::vector<std::uint8_t>(5, 3)));
    REQUIRE(add_media(*root, 100, std::vector<std::uint8_t>(20, 1)));
    REQUIRE(bank_media(*root).size() == 2);
    CHECK(bank_media(*root)[0].id == 100);
    CHECK(bank_media(*root)[1].offset == 32);

    auto again = checked_rebuild(*root);
    CHECK(find_object(*again, "MediaIndex"));
    CHECK(payload_offset(*again) % 16 == 0);
    CHECK(hirc_ids(*again) == std::vector<std::int64_t>{1001});

    REQUIRE(remove_media(*again, 100));
    REQUIRE(remove_media(*again, 300));
    CHECK_FALSE(find_object(*again, "MediaIndex"));
    const auto third = checked_rebuild(*again);
    CHECK_FALSE(find_object(*third, "DataChunk"));
    CHECK(bank_media(*third).empty());
}

TEST_CASE("structural edits of testdata banks", "[testdata]") {
    const auto dir = game_testdata_dir();
    const auto files = testdata_files(".bnk", dir);
    if (files.empty()) {
        SKIP("no banks in " << path_to_utf8(dir));
    }
    const std::vector<std::uint8_t> wem(1000, 0x42);
    for (const auto& file : files) {
        INFO(path_to_utf8(file));
        auto root = parse_bank_file(file);
        const auto errors = root->error_count();
        const auto ids = hirc_ids(*root);
        const auto media = bank_media(*root);
        if (ids.size() < 2) {
            continue;
        }

        // copy the last object, drop the first, add a .wem and drop the first one
        const auto& last = static_cast<const Object&>(*hirc_list(*root).children().back());
        insert_hirc_object(*root, copy_hirc_object(last, 0x7FFF0001));
        REQUIRE(remove_hirc_object(*root, ids.front()));
        REQUIRE(add_media(*root, 0x7FFF0002, wem));
        REQUIRE(add_media(*root, 0x7FFF0003, wem));  // DIDX grows: BKHD padding changes
        if (!media.empty()) {
            REQUIRE(remove_media(*root, media.front().id));
        }

        const auto again = rebuild(*root);
        CHECK(again->error_count() == errors);
        auto expected = std::vector<std::int64_t>(ids.begin() + 1, ids.end());
        expected.push_back(0x7FFF0001);
        CHECK(hirc_ids(*again) == expected);
        CHECK(node_bytes(*find_hirc_object(*again, 0x7FFF0001)).size() == node_bytes(last).size());
        CHECK(payload_offset(*again) % 16 == 0);

        const auto original = parse_bank_file(file);
        const Root* before_banks[] = {original.get()};
        const Root* after_banks[] = {again.get()};
        const Hierarchy before(before_banks);
        const Hierarchy after(after_banks);
        CHECK(after.find_media(0x7FFF0002)->bytes().size() == wem.size());
        for (std::size_t i = 1; i < media.size(); ++i) {
            CHECK(text_of(after.find_media(media[i].id)->bytes()) == text_of(before.find_media(media[i].id)->bytes()));
        }
        if (!media.empty()) {
            CHECK_FALSE(after.find_media(media.front().id));
        }
    }
}
