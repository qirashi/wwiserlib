#include "sample_banks.h"
#include "testdata_files.h"
#include "tree_helpers.h"

#include <filesystem>
#include <fstream>
#include <span>
#include <string_view>

using namespace wwiser;

namespace {

std::string_view text_of(std::span<const std::uint8_t> bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

std::int64_t value_of(Node& node, std::string_view name) {
    const Field* field = find_field(node, name);
    REQUIRE(field);
    return field->int_value();
}

std::unique_ptr<Root> reparse(const Root& root) {
    return parse_bank(write_bank(root), root.filename());
}

}  // namespace

TEST_CASE("set_value changes only the bytes of the field") {
    const auto original = event_to_media_bank();
    auto root = parse(original);
    Object* sound = find_hirc_object(*root, 4004);
    REQUIRE(sound);
    Field* parent = find_field(*sound, "DirectParentID");
    REQUIRE(parent);
    parent->set_value(std::int64_t{7007});

    const auto bytes = write_bank(*root);
    REQUIRE(bytes.size() == original.data().size());
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        const bool inside = i >= parent->offset() && i < parent->offset() + 4;
        if (!inside) {
            CHECK(bytes[i] == original.data()[i]);
        }
    }
    auto again = parse_bank(bytes, "test.bnk");
    CHECK(value_of(*find_hirc_object(*again, 4004), "DirectParentID") == 7007);
}

TEST_CASE("set_value checks the value against the field") {
    auto root = parse(event_to_media_bank());
    Object& sound = *find_hirc_object(*root, 4004);

    Field& stream = *find_field(sound, "StreamType");  // u8
    CHECK_THROWS_AS(stream.set_value(std::int64_t{300}), Error);
    CHECK_THROWS_AS(stream.set_value(std::string("text")), Error);
    CHECK_THROWS_AS(find_field(*root, "pData")->set_value(std::int64_t{1}), Error);  // gap: set_bytes

    Field& id = *find_field(sound, "ulID");  // 0xFFFFFFFF is kept as -1, like the reader
    id.set_value(std::int64_t{0xFFFFFFFF});
    CHECK(id.int_value() == -1);
    id.set_value(std::int64_t{4004});
}

TEST_CASE("set_part edits the bits of a part in the value") {
    auto root = parse(event_to_media_bank());
    Object& sound = *find_hirc_object(*root, 4004);
    Field& bits = *find_field(sound, "uSourceBits");
    const FieldRef prefetch = find_value(bits.up(), "bPrefetch");  // bit 1
    REQUIRE(prefetch.is_part());
    CHECK(&prefetch.field() == &bits);

    prefetch.set_value(std::int64_t{1});
    CHECK(bits.int_value() == 0x02);
    CHECK(prefetch.int_value() == 1);
    CHECK_THROWS_AS(prefetch.set_value(std::int64_t{2}), Error);  // one bit

    bits.set_value(std::int64_t{0x80});
    CHECK(prefetch.int_value() == 0);
    CHECK(find_value(sound, "bHasSource").int_value() == 1);

    auto again = reparse(*root);
    CHECK(value_of(*find_hirc_object(*again, 4004), "uSourceBits") == 0x80);
}

TEST_CASE("replace_media rebuilds DATA, DIDX and source sizes") {
    auto root = parse(event_to_media_bank());
    const std::vector<std::uint8_t> wem(37, 0xAB);
    CHECK_FALSE(replace_media(*root, 1, wem));
    REQUIRE(replace_media(*root, 5005, wem));

    const auto again = reparse(*root);
    REQUIRE(again->error_count() == 0);

    const auto media = bank_media(*again);
    REQUIRE(media.size() == 2);
    CHECK(media[0].offset == 0);
    CHECK(media[0].size == 37);
    CHECK(media[1].offset == 48);  // aligned to 16
    CHECK(media[1].size == 5);
    CHECK(value_of(*find_object(*again, "DataChunk"), "dwChunkSize") == 53);
    CHECK(value_of(*find_hirc_object(*again, 4004), "uInMemoryMediaSize") == 37);

    const Root* banks[] = {again.get()};
    const Hierarchy hierarchy(banks);
    CHECK(text_of(hierarchy.find_media(5005)->bytes()) == std::string(37, '\xAB'));
    CHECK(text_of(hierarchy.find_media(6006)->bytes()) == "WAVE!");

    // the tree that was edited sees the new data too
    const Root* edited[] = {root.get()};
    CHECK(Hierarchy(edited).find_media(5005)->bytes().size() == 37);
}

TEST_CASE("media of testdata banks can be replaced", "[testdata]") {
    const auto dir = game_testdata_dir();
    const auto banks = testdata_files(".bnk", dir);
    if (banks.empty()) {
        SKIP("no banks in " << path_to_utf8(dir));
    }
    std::size_t replaced = 0;
    for (const auto& file : banks) {
        INFO(path_to_utf8(file));
        auto root = parse_bank_file(file);
        const auto media = bank_media(*root);
        if (media.empty()) {
            continue;
        }

        // the same media again gives the same file: DATA layout matches Wwise
        const auto& first = media.front();
        const auto same = media_bytes(*root, first);
        REQUIRE(replace_media(*root, first.id, same));
        CHECK(write_bank(*root) == read_bytes(file));

        // a bigger .wem moves the others and changes the sizes
        std::vector<std::uint8_t> bigger = same;
        bigger.insert(bigger.end(), 100, 0x5A);
        REQUIRE(replace_media(*root, first.id, bigger));
        const auto again = reparse(*root);
        CHECK(again->error_count() == root->error_count());

        const Root* original_banks[] = {root.get()};
        const Root* new_banks[] = {again.get()};
        const Hierarchy before(original_banks);
        const Hierarchy after(new_banks);
        for (const BankMedia& entry : media) {
            const auto bytes = after.find_media(entry.id);
            REQUIRE(bytes);
            CHECK(text_of(bytes->bytes()) == text_of(before.find_media(entry.id)->bytes()));
        }
        for (const Object* item : after.objects()) {
            for (const MediaRef& ref : Hierarchy::sources(*item)) {
                if (ref.source_id == first.id && ref.storage == MediaStorage::Bank) {
                    CHECK(find_field(*ref.source, "uInMemoryMediaSize")->int_value() ==
                          static_cast<std::int64_t>(bigger.size()));
                }
            }
        }
        ++replaced;
    }
    CHECK(replaced > 0);
}

TEST_CASE("an edited value keeps the layout of its object") {
    auto root = parse(event_to_media_bank());
    Object& sound = *find_hirc_object(*root, 4004);
    Field& parent = *find_field(sound, "DirectParentID");
    const auto before = parse_part_again(parent);
    CHECK(before->children().size() == 1);  // the object alone

    parent.set_value(std::int64_t{7007});
    CHECK(same_layout(*before, *parse_part_again(parent)));
}

TEST_CASE("an edited count changes the layout of its object") {
    auto root = parse(event_to_media_bank());
    Object& container = *find_hirc_object(*root, 3003);
    Field& count = *find_field(container, "ulPlayListItem");
    const auto before = parse_part_again(count);

    count.set_value(std::int64_t{0});
    CHECK_FALSE(same_layout(*before, *parse_part_again(count)));
    count.set_value(std::int64_t{2});  // reads past the object: an error node
    CHECK_FALSE(same_layout(*before, *parse_part_again(count)));
    count.set_value(std::int64_t{1});
    CHECK(same_layout(*before, *parse_part_again(count)));
}

TEST_CASE("a field outside HIRC objects is checked in the whole bank") {
    auto root = parse(event_to_media_bank());
    Field& count = *find_field(*root, "NumReleasableHircItem");
    const auto before = parse_part_again(count);
    CHECK(before->children().size() == root->children().size());

    count.set_value(std::int64_t{3});
    CHECK_FALSE(same_layout(*before, *parse_part_again(count)));
}

TEST_CASE("set_part rejects parts read from another field") {
    auto root = parse(event_to_media_bank());
    Object& sound = *find_hirc_object(*root, 4004);
    Field& field = *find_field(sound, "StreamType");
    const auto original = field.int_value();
    field.bit("bOtherFlag", 0x05, 0).bit("bOtherMode", 0x05, 2);
    REQUIRE(field.parts_from_other());
    REQUIRE(field.part_value(0) == 1);
    REQUIRE(field.part_value(1) == 1);

    CHECK_THROWS_AS(field.set_part(0, 0), Error);
    CHECK(field.int_value() == original);
    CHECK(field.part_value(0) == 1);
    CHECK(field.part_value(1) == 1);

    field.set_value(original);
    CHECK(field.parts_from_other());
    CHECK(field.part_value(0) == 1);
    CHECK(field.part_value(1) == 1);
}

TEST_CASE("BankImage keeps unedited disk-backed DATA payload on disk") {
    const auto file = std::filesystem::temp_directory_path() / "wwiser_bank_image_disk.bnk";
    const auto bytes = event_to_media_bank().data();
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    auto root = parse_bank_file(file);
    REQUIRE(root->reader().disk().has_value());
    const auto payload_size = root->reader().disk()->size;
    REQUIRE(payload_size > 0);

    // Edit a field outside DATA to verify both pre-DATA and post-DATA sizes patch correctly.
    Field& parent = *find_field(*find_hirc_object(*root, 4004), "DirectParentID");
    parent.set_value(std::int64_t{7007});

    const BankImage image(*root);
    REQUIRE(image.disk().has_value());
    CHECK(image.memory_size() < root->reader().size());
    CHECK(write_bank(*image.parse()) == write_bank(*root));

    std::filesystem::remove(file);
}

TEST_CASE("editing dwSectionSize or dwChunkSize is detected by parse_part_again") {
    auto root = parse(event_to_media_bank());
    Object& sound = *find_hirc_object(*root, 4004);
    Field& section_size = *direct_field(sound, "dwSectionSize");
    const auto original_section = section_size.int_value();
    const auto before_section = parse_part_again(section_size);

    section_size.set_value(original_section - 4);
    bool section_smaller_rejected = false;
    try {
        section_smaller_rejected = !same_layout(*before_section, *parse_part_again(section_size));
    } catch (const Error&) {
        section_smaller_rejected = true;
    }
    CHECK(section_smaller_rejected);

    section_size.set_value(original_section + 4);
    bool section_larger_rejected = false;
    try {
        section_larger_rejected = !same_layout(*before_section, *parse_part_again(section_size));
    } catch (const Error&) {
        section_larger_rejected = true;
    }
    CHECK(section_larger_rejected);
    section_size.set_value(original_section);

    Object& hirc = *find_object(*root, "HircChunk");
    Field& chunk_size = *direct_field(hirc, "dwChunkSize");
    const auto original_chunk = chunk_size.int_value();
    const auto before_chunk = parse_part_again(chunk_size);

    chunk_size.set_value(original_chunk - 4);
    bool chunk_smaller_rejected = false;
    try {
        chunk_smaller_rejected = !same_layout(*before_chunk, *parse_part_again(chunk_size));
    } catch (const Error&) {
        chunk_smaller_rejected = true;
    }
    CHECK(chunk_smaller_rejected);

    chunk_size.set_value(original_chunk + 4);
    bool chunk_larger_rejected = false;
    try {
        chunk_larger_rejected = !same_layout(*before_chunk, *parse_part_again(chunk_size));
    } catch (const Error&) {
        chunk_larger_rejected = true;
    }
    CHECK(chunk_larger_rejected);
}

TEST_CASE("same_layout compares FieldPart metadata") {
    auto a = parse(event_to_media_bank());
    auto b = parse(event_to_media_bank());
    Field& fa = *find_field(*find_hirc_object(*a, 4004), "StreamType");
    Field& fb = *find_field(*find_hirc_object(*b, 4004), "StreamType");
    fa.part(FieldType::U8, "mode", 0, 0x0F);
    CHECK_FALSE(same_layout(*a, *b));

    fb.part(FieldType::U8, "mode", 1, 0x0F);
    CHECK_FALSE(same_layout(*a, *b));

    auto c = parse(event_to_media_bank());
    Field& fc = *find_field(*find_hirc_object(*c, 4004), "StreamType");
    fc.part(FieldType::U8, "mode", 0, 0x0F);
    CHECK(same_layout(*a, *c));
}

TEST_CASE("parse_part_again on non-HIRC field keeps disk-backed DATA on disk") {
    const auto file = std::filesystem::temp_directory_path() / "wwiser_layout_check_disk.bnk";
    const auto bytes = event_to_media_bank().data();
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    auto root = parse_bank_file(file);
    REQUIRE(root->reader().disk().has_value());
    Field& count = *find_field(*root, "NumReleasableHircItem");
    const auto reparsed = parse_part_again(count);
    CHECK(reparsed->reader().disk().has_value());
    CHECK(same_layout(*root, *reparsed));
    std::filesystem::remove(file);
}

TEST_CASE("double remove_node throws and preserves list count") {
    auto root = parse(event_to_media_bank());
    Object* hirc = find_object(*root, "HircChunk");
    REQUIRE(hirc);
    List* hirc_list = nullptr;
    for (Node* child : hirc->children()) {
        if (child->kind() == NodeKind::List && child->name() == "listLoadedItem") {
            hirc_list = static_cast<List*>(child);
            break;
        }
    }
    REQUIRE(hirc_list);
    Field* count = hirc_list->count_field();
    REQUIRE(count);
    const auto initial_count = count->int_value();
    Object* sound = find_hirc_object(*root, 4004);
    REQUIRE(sound);
    root->remove_node(*sound);
    CHECK(count->int_value() == initial_count - 1);
    CHECK_THROWS_AS(root->remove_node(*sound), Error);
    CHECK(count->int_value() == initial_count - 1);
}

TEST_CASE("large arena allocation succeeds with many list items") {
    BankBuilder hirc;
    constexpr std::uint32_t kItems = 2200;
    hirc.u32(kItems);
    for (std::uint32_t i = 0; i < kItems; ++i) {
        BankBuilder event;
        event.u32(10000 + i).u8(0);
        hirc.u8(0x04).u32(static_cast<std::uint32_t>(event.data().size()));
        for (const std::uint8_t b : event.data()) {
            hirc.u8(b);
        }
    }
    BankBuilder bank;
    bank.chunk("BKHD", bank_header_v135(1)).chunk("HIRC", hirc);
    auto root = parse(bank);
    CHECK(root->error_count() == 0);
    CHECK(hirc_items(*root).size() == kItems);
}

TEST_CASE("replace_media and add_media preserve 16-byte DIDX entries in v176") {
    BankBuilder header;
    header.u32(176).u32(1).u32(0).u32(16).u32(0).u32(30).zeros(16);

    BankBuilder didx;
    didx.u32(5005).u32(0).u32(4).u32(0);
    didx.u32(6006).u32(16).u32(5).u32(0);

    BankBuilder data;
    data.tag("RIFF").zeros(12).tag("WAVE!");

    BankBuilder bank;
    bank.chunk("BKHD", header).chunk("DIDX", didx).chunk("DATA", data);

    auto root = parse(bank);
    REQUIRE(root->error_count() == 0);

    const std::vector<std::uint8_t> replacement(20, 0xCC);
    REQUIRE(replace_media(*root, 5005, replacement));
    const std::vector<std::uint8_t> added(8, 0xDD);
    REQUIRE(add_media(*root, 7007, added));

    const auto again = reparse(*root);
    REQUIRE(again->error_count() == 0);
    const auto media = bank_media(*again);
    REQUIRE(media.size() == 3);
    CHECK(media[0].id == 5005);
    CHECK(media[0].offset == 0);
    CHECK(media[0].size == 20);
    CHECK(media[1].id == 6006);
    CHECK(media[1].offset == 32);
    CHECK(media[1].size == 5);
    CHECK(media[2].id == 7007);
    CHECK(media[2].offset == 48);
    CHECK(media[2].size == 8);

    const Object& index = object_of(*again, "MediaIndex");
    CHECK(field_of(index, "dwChunkSize").int_value() == 48);
    const Node& entries = child_of(index, NodeKind::List, "pLoadedMedia");
    REQUIRE(entries.children().size() == 3);
    for (std::size_t i = 0; i < 3; ++i) {
        CHECK(field_of(child_object(entries, i), "uPadding").int_value() == 0);
    }
    CHECK(text_of(media_bytes(*again, media[0])) == std::string(20, '\xCC'));
    CHECK(text_of(media_bytes(*again, media[1])) == "WAVE!");
    CHECK(text_of(media_bytes(*again, media[2])) == std::string(8, '\xDD'));
}

TEST_CASE("add_media creates 16-byte DIDX entries in a v176 bank without DIDX") {
    BankBuilder header;
    header.u32(176).u32(1).u32(0).u32(16).u32(0).u32(30).zeros(16);
    BankBuilder bank;
    bank.chunk("BKHD", header);

    auto root = parse(bank);
    REQUIRE(root->error_count() == 0);
    const std::vector<std::uint8_t> first(6, 0xAA);
    const std::vector<std::uint8_t> second(10, 0xBB);
    REQUIRE(add_media(*root, 1111, first));
    REQUIRE(add_media(*root, 2222, second));

    const auto in_memory = bank_media(*root);
    REQUIRE(in_memory.size() == 2);
    CHECK(in_memory[0].id == 1111);
    CHECK(in_memory[1].id == 2222);

    const auto again = reparse(*root);
    REQUIRE(again->error_count() == 0);
    const auto media = bank_media(*again);
    REQUIRE(media.size() == 2);
    CHECK(media[0].offset == 0);
    CHECK(media[0].size == 6);
    CHECK(media[1].offset == 16);
    CHECK(media[1].size == 10);
    const Object& index = object_of(*again, "MediaIndex");
    CHECK(field_of(index, "dwChunkSize").int_value() == 32);
    const Node& entries = child_of(index, NodeKind::List, "pLoadedMedia");
    REQUIRE(entries.children().size() == 2);
    CHECK(field_of(child_object(entries, 0), "uPadding").int_value() == 0);
    CHECK(field_of(child_object(entries, 1), "uPadding").int_value() == 0);
    CHECK(text_of(media_bytes(*again, media[0])) == std::string(6, '\xAA'));
    CHECK(text_of(media_bytes(*again, media[1])) == std::string(10, '\xBB'));
}
