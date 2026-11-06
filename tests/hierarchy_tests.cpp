#include "sample_banks.h"
#include "testdata_files.h"
#include "tree_helpers.h"

#include <filesystem>
#include <string_view>
#include <vector>

using namespace wwiser;

TEST_CASE("finder searches upper levels first") {
    const auto root = parse(event_to_media_bank());
    REQUIRE(root->error_count() == 0);

    const Field* first_id = find_field(*root, "ulID");
    REQUIRE(first_id);
    CHECK(first_id->int_value() == 1001);

    CHECK(find_fields(*root, "ulID").size() == 4);
    CHECK(find_all(*root, NodeQuery::valued(5005)).size() == 2);  // DIDX id and sourceID
    CHECK(find_first(*root, NodeQuery::typed("var"))->name() == "ulActionListSize");
    CHECK(find_object(*root, "CAkSound") != nullptr);
    CHECK(find_first(*root, NodeQuery::named("nothing")) == nullptr);
}

TEST_CASE("hierarchy links events to media") {
    const auto root = parse(event_to_media_bank());
    REQUIRE(root->error_count() == 0);
    const Root* banks[] = {root.get()};
    const Hierarchy hierarchy(banks);

    const auto events = hierarchy.events();
    REQUIRE(events.size() == 1);
    const Object& event = *events[0];

    const auto actions = hierarchy.actions(event);
    REQUIRE(actions.size() == 1);
    const Object* container = hierarchy.target(*actions[0]);
    REQUIRE(container);
    CHECK(container->name() == "CAkRanSeqCntr");

    const auto children = hierarchy.children(*container);
    REQUIRE(children.size() == 1);
    CHECK(children[0]->name() == "CAkSound");
    CHECK(hierarchy.parent(*children[0]) == container);

    const auto media = hierarchy.media(event);
    REQUIRE(media.size() == 1);
    CHECK(media[0].source_id == 5005);
    CHECK(media[0].storage == MediaStorage::Bank);
    CHECK(media[0].owner == children[0]);

    const auto data = hierarchy.find_media(5005);
    REQUIRE(data);
    const auto bytes = data->bytes();
    CHECK(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()) == "RIFF");
    CHECK_FALSE(hierarchy.find_media(1));
}

TEST_CASE("hierarchy links stay in the bank of the object") {
    // The same objects in two banks, as an actor-mixer shared by several banks.
    const auto first = parse(event_to_media_bank());
    const auto second = parse(event_to_media_bank());
    const Root* banks[] = {first.get(), second.get()};
    const Hierarchy hierarchy(banks);

    const Object* event = hierarchy.events().back();
    REQUIRE(&event->root() == second.get());
    const auto actions = hierarchy.actions(*event);
    REQUIRE(actions.size() == 1);
    CHECK(&actions[0]->root() == second.get());
    const Object* container = hierarchy.target(*actions[0]);
    REQUIRE(container);
    CHECK(&container->root() == second.get());
    const auto children = hierarchy.children(*container);
    REQUIRE(children.size() == 1);
    CHECK(&children[0]->root() == second.get());
    CHECK(hierarchy.parent(*children[0]) == container);

    // without a bank to stay in, the first loaded wins, as in Wwise
    CHECK(&hierarchy.object(4004)->root() == first.get());
    CHECK(&hierarchy.object(4004, *event)->root() == second.get());
}

TEST_CASE("busses of testdata Init.bnk make one tree", "[testdata]") {
    namespace fs = std::filesystem;
    const fs::path path = utf8_to_path(WWISER_TESTDATA_DIR) / "wotb" / "Init.bnk";
    if (!fs::is_regular_file(path)) {
        SKIP("no " << path_to_utf8(path));
    }
    const auto root = parse_bank_file(path);
    const Root* banks[] = {root.get()};
    const Hierarchy hierarchy(banks);

    std::size_t busses = 0;
    std::size_t tops = 0;
    for (const Object* item : hierarchy.objects()) {
        if (!Hierarchy::is_bus(*item)) {
            continue;
        }
        ++busses;
        const Object* parent = hierarchy.parent(*item);
        if (!parent) {
            ++tops;
            continue;
        }
        INFO("bus " << Hierarchy::id(*item).value_or(0));
        CHECK(Hierarchy::is_bus(*parent));
        const auto siblings = hierarchy.children(*parent);
        CHECK(std::ranges::find(siblings, item) != siblings.end());
    }
    CHECK(busses > 100);
    CHECK(tops < busses / 10);  // master busses only
}

TEST_CASE("in-bank media of testdata events is in DIDX", "[testdata]") {
    namespace fs = std::filesystem;
    const fs::path dir = utf8_to_path(WWISER_TESTDATA_DIR) / "wotb";
    if (!fs::is_directory(dir)) {
        SKIP("no banks in " << WWISER_TESTDATA_DIR << "/wotb");
    }

    std::size_t events = 0;
    std::size_t in_bank = 0;
    for (const auto& entry : fs::recursive_directory_iterator(dir)) {
        if (entry.path().extension() != ".bnk") {
            continue;
        }
        const auto root = parse_bank_file(entry.path());
        const Root* banks[] = {root.get()};
        const Hierarchy hierarchy(banks);

        for (const Object* event : hierarchy.events()) {
            ++events;
            for (const MediaRef& ref : hierarchy.media(*event)) {
                if (ref.storage != MediaStorage::Bank) {
                    continue;
                }
                ++in_bank;
                const auto data = hierarchy.find_media(ref.source_id);
                const Field* size = find_field(*ref.source, "uInMemoryMediaSize");
                INFO(path_to_utf8(entry.path()) << ": source " << ref.source_id);
                REQUIRE(data);
                REQUIRE(size);
                CHECK(data->size == static_cast<std::size_t>(size->int_value()));
            }
        }
    }
    CHECK(events > 0);
    CHECK(in_bank > 0);
}

// sources() looks only where the parser puts AkBankSourceData; a search of
// the whole object finds the same, but for sources of other plugins.
TEST_CASE("sources of testdata objects are all their AkBankSourceData", "[testdata]") {
    const auto banks = testdata_files(".bnk");
    if (banks.empty()) {
        SKIP("no banks in " << WWISER_TESTDATA_DIR);
    }
    std::size_t sounds = 0;
    std::size_t tracks = 0;
    for (const auto& file : banks) {
        const auto root = parse_bank_file(file);
        for (const Object* item : hirc_items(*root)) {
            const auto refs = Hierarchy::sources(*item);
            std::vector<const Object*> codec;
            for (const Node* node : find_all(*item, NodeQuery::named("AkBankSourceData"))) {
                const Field* plugin = node->kind() == NodeKind::Object ? find_field(*node, "ulPluginID") : nullptr;
                if (plugin && (plugin->int_value() & 0x0F) == 1 && find_object(*node, "AkMediaInformation")) {
                    codec.push_back(static_cast<const Object*>(node));
                }
            }
            INFO(path_to_utf8(file) << ": " << item->name() << " " << Hierarchy::id(*item).value_or(0));
            REQUIRE(refs.size() == codec.size());
            for (std::size_t i = 0; i < refs.size(); ++i) {
                CHECK(refs[i].source == codec[i]);
                CHECK(refs[i].owner == item);
            }
            if (!refs.empty()) {
                ++(item->name() == "CAkMusicTrack" ? tracks : sounds);
            }
        }
    }
    CHECK(sounds > 0);
    CHECK(tracks > 0);
}

TEST_CASE("hirc items, their ids and kinds") {
    const auto root = parse(event_to_media_bank());
    const auto items = hirc_items(*root);
    REQUIRE(items.size() == 4);
    CHECK(Hierarchy::is_event(*items[0]));
    CHECK(Hierarchy::is_action(*items[1]));
    CHECK_FALSE(Hierarchy::is_event(*items[2]));
    CHECK_FALSE(Hierarchy::is_action(*items[3]));
    REQUIRE(Hierarchy::id_field(*items[3]));
    CHECK(Hierarchy::id_field(*items[3])->name() == "ulID");
    CHECK(Hierarchy::id(*items[3]) == 4004);
    CHECK(direct_field(*items[3], "ulID") == Hierarchy::id_field(*items[3]));
    CHECK_FALSE(direct_field(*items[3], "DirectParentID"));  // deeper, not a child of the object
}

TEST_CASE("stream types of storages follow the bank version") {
    for (const std::uint32_t version : {88u, 89u, 112u, 135u}) {
        for (const auto storage : {MediaStorage::Bank, MediaStorage::Prefetch, MediaStorage::Streamed}) {
            CHECK(media_storage(version, stream_type(version, storage)) == storage);
        }
    }
    CHECK(stream_type(135, MediaStorage::Prefetch) == 1);
    CHECK(stream_type(88, MediaStorage::Prefetch) == 2);
}
