#include "sample_banks.h"
#include "testdata_files.h"
#include "tree_helpers.h"

#include <filesystem>
#include <fstream>
#include <span>
#include <string_view>

using namespace wwiser;

// References between objects, dropping them, media bytes, sources pointed
// to another .wem and music lengths.

namespace {

std::string_view text_of(std::span<const std::uint8_t> bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

std::int64_t value_of(const Node& node, std::string_view name) {
    const Field* field = find_field(node, name);
    REQUIRE(field);
    return field->int_value();
}

std::vector<std::int64_t> hirc_ids(const Root& bank) {
    std::vector<std::int64_t> ids;
    for (const Object* item : hirc_items(bank)) {
        ids.push_back(Hierarchy::id(*item).value_or(0));
    }
    return ids;
}

std::unique_ptr<Root> rebuilt(const Root& bank) {
    auto again = rebuild(bank);
    REQUIRE(again->error_count() == 0);
    return again;
}

std::vector<std::uint8_t> bytes_of(std::string_view text) {
    return {text.begin(), text.end()};
}

void save_file(const std::filesystem::path& file, std::span<const std::uint8_t> data) {
    std::ofstream stream(file, std::ios::binary | std::ios::trunc);
    stream.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    REQUIRE(stream);
}

}  // namespace

TEST_CASE("references to an object are found in every bank, without its own id") {
    const auto root = parse(event_to_media_bank());
    const Root* banks[] = {root.get()};

    const auto to_sound = references(banks, 4004);
    REQUIRE(to_sound.size() == 2);
    CHECK(Hierarchy::id(*to_sound[0].object) == 3003);
    CHECK(to_sound[0].field->name() == "ulChildID");
    CHECK(to_sound[1].field->name() == "ulPlayID");

    const auto to_container = references(banks, 3003);
    REQUIRE(to_container.size() == 2);
    CHECK(to_container[0].field->name() == "idExt");
    CHECK(to_container[1].field->name() == "DirectParentID");
}

TEST_CASE("dropped references leave children and playlists") {
    auto root = parse(event_to_media_bank());
    const auto dropped = drop_references(*root, 4004);
    REQUIRE(dropped.size() == 2);
    CHECK(dropped[0].object == 3003);
    CHECK(dropped[0].fix == ReferenceFix::Child);
    CHECK(dropped[1].fix == ReferenceFix::PlaylistItem);

    const auto again = rebuilt(*root);
    const Object* container = find_hirc_object(*again, 3003);
    REQUIRE(container);
    CHECK(find_fields(*container, "ulChildID").empty());
    CHECK(find_fields(*container, "ulPlayID").empty());
}

TEST_CASE("actions on a dropped object go with their entries in events") {
    auto root = parse(event_to_media_bank());
    const auto dropped = drop_references(*root, 3003);
    REQUIRE(dropped.size() == 3);
    CHECK(dropped[0].object == 2002);
    CHECK(dropped[0].fix == ReferenceFix::Action);
    CHECK(dropped[1].object == 4004);
    CHECK(dropped[1].field == "DirectParentID");
    CHECK(dropped[1].fix == ReferenceFix::Kept);
    CHECK(dropped[2].object == 1001);
    CHECK(dropped[2].fix == ReferenceFix::EventAction);

    const auto again = rebuilt(*root);
    CHECK(hirc_ids(*again) == std::vector<std::int64_t>{1001, 3003, 4004});
    CHECK(find_fields(*find_hirc_object(*again, 1001), "ulActionID").empty());
    CHECK(value_of(*find_hirc_object(*again, 4004), "DirectParentID") == 3003);
}

TEST_CASE("only the objects of the filter lose their references") {
    auto root = parse(event_to_media_bank());
    CHECK(drop_references(*root, 4004, [](std::int64_t object) { return object != 3003; }).empty());
    CHECK(drop_references(*root, 3003, [](std::int64_t object) { return object == 4004; }).size() == 1);
}

TEST_CASE("media bytes come from DATA, also before a rebuild") {
    auto root = parse(event_to_media_bank());
    auto media = bank_media(*root);
    REQUIRE(media.size() == 2);
    CHECK(text_of(media_bytes(*root, media[0])) == "RIFF");
    CHECK(text_of(media_bytes(*root, media[1])) == "WAVE!");

    REQUIRE(add_media(*root, 7007, bytes_of("added")));
    media = bank_media(*root);
    REQUIRE(media.size() == 3);
    CHECK(text_of(media_bytes(*root, media[2])) == "added");

    BankBuilder hirc;
    hirc.u32(0);
    BankBuilder empty;
    empty.chunk("BKHD", bank_header_v135(1)).chunk("HIRC", hirc);
    auto bank = parse(empty);
    REQUIRE(add_media(*bank, 5005, bytes_of("first")));
    media = bank_media(*bank);
    REQUIRE(media.size() == 1);
    CHECK(text_of(media_bytes(*bank, media[0])) == "first");

    CHECK_THROWS_AS(media_bytes(*bank, BankMedia{1, 0, 100}), Error);
}

TEST_CASE("a bank file keeps the DATA payload on disk") {
    namespace fs = std::filesystem;
    const fs::path file = fs::temp_directory_path() / "wwiser_data_on_disk.bnk";
    const auto data = event_to_media_bank().data();
    save_file(file, data);

    auto root = parse_bank_file(file);
    REQUIRE(root->reader().disk());
    CHECK(root->reader().disk()->size == 21);
    CHECK(root->reader().size() == data.size());
    CHECK(root->error_count() == 0);
    CHECK_THROWS_AS(find_field(*root, "pData")->bytes(), ReaderError);
    CHECK(text_of(media_bytes(*root, bank_media(*root)[1])) == "WAVE!");
    CHECK(write_bank(*root) == data);

    // rebuilt with the payload as it was: read from the same file
    const auto again = rebuilt(*root);
    CHECK(again->reader().disk());
    CHECK(text_of(media_bytes(*again, bank_media(*again)[0])) == "RIFF");
    CHECK(write_bank(*again) == data);

    // an edited payload is in memory
    REQUIRE(replace_media(*root, 5005, bytes_of("RIFX")));
    CHECK(text_of(media_bytes(*root, bank_media(*root)[0])) == "RIFX");
    CHECK_FALSE(rebuilt(*root)->reader().disk());

    // read into memory, the file can go
    auto kept = parse_bank_file(file);
    kept->reader().load_from_disk();
    CHECK_FALSE(kept->reader().disk());

    // the file changed by someone else
    save_file(file, std::span(data).first(data.size() - 1));
    CHECK_THROWS_AS(media_bytes(*again, bank_media(*again)[0]), ReaderError);
    CHECK_THROWS_AS(write_bank(*again), ReaderError);
    fs::remove(file);
    CHECK(text_of(media_bytes(*kept, bank_media(*kept)[1])) == "WAVE!");
    CHECK(write_bank(*kept) == data);
}

TEST_CASE("a source is pointed to another .wem") {
    auto root = parse(event_to_media_bank());
    Object* source = find_object(*find_hirc_object(*root, 4004), "AkBankSourceData");
    REQUIRE(source);
    find_field(*source, "uSourceBits")->set_value(std::int64_t{0x03});

    set_source_media(*source, 777, MediaStorage::Prefetch, 3);
    CHECK(value_of(*source, "StreamType") == 1);
    CHECK(value_of(*source, "sourceID") == 777);
    CHECK(value_of(*source, "uInMemoryMediaSize") == 3);
    CHECK(value_of(*source, "uSourceBits") == 0x03);  // prefetched: bPrefetch stays

    set_source_media(*source, 888, MediaStorage::Streamed, 1000);
    CHECK(value_of(*source, "StreamType") == 2);
    CHECK(value_of(*source, "uSourceBits") == 0x01);  // bPrefetch cleared, the language bit stays

    const auto again = rebuilt(*root);
    const auto sources = Hierarchy::sources(*find_hirc_object(*again, 4004));
    REQUIRE(sources.size() == 1);
    CHECK(sources[0].source_id == 888);
    CHECK(sources[0].storage == MediaStorage::Streamed);
}

TEST_CASE("music tracks of testdata banks get the length of a new source", "[testdata]") {
    const auto dir = game_testdata_dir();
    const auto banks = testdata_files(".bnk", dir);
    if (banks.empty()) {
        SKIP("no banks in " << path_to_utf8(dir));
    }
    std::size_t tracks = 0;
    for (const auto& file : banks) {
        INFO(path_to_utf8(file));
        auto root = parse_bank_file(file);
        const Object* clip = nullptr;
        for (const Object* item : hirc_items(*root)) {
            if (item->name() == "CAkMusicTrack" && (clip = find_object(*item, "AkTrackSrcInfo"))) {
                break;
            }
        }
        if (!clip) {
            continue;
        }
        ++tracks;
        const auto id = value_of(*clip, "sourceID");
        const double duration = *as_number(direct_field(*clip, "fSrcDuration")->value());
        const Root* loaded[] = {root.get()};
        CHECK(music_length_edits(loaded, id, duration).empty());

        const auto edits = music_length_edits(loaded, id, duration + 1000);
        const auto length = std::ranges::find_if(edits, [clip](const FieldEdit& edit) {
            return edit.field->parent() == clip && edit.field->name() == "fSrcDuration";
        });
        REQUIRE(length != edits.end());
        CHECK(as_number(length->value) == duration + 1000);

        const auto errors = root->error_count();
        for (const FieldEdit& edit : edits) {
            const_cast<Field*>(edit.field)->set_value(edit.value);
        }
        CHECK(parse_bank(write_bank(*root), root->filename())->error_count() == errors);
    }
    CHECK(tracks > 0);
}
