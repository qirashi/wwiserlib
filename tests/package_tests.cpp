#include "testdata_files.h"
#include "tree_helpers.h"

#include <wwiser/package.h>

#include <filesystem>
#include <fstream>
#include <string_view>

using namespace wwiser;

namespace {

std::string_view text_of(std::span<const std::uint8_t> bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

// Little-endian package with all four tables, like Wwise 2019 on Windows.
// Data: bank 111 at 0x90 (16-byte blocks), sound 222 at 0x98, external at 0x9C.
BankBuilder package_le() {
    BankBuilder languages;  // 0x24 bytes
    languages.u32(2).u32(0x14).u32(0).u32(0x1C).u32(1);
    languages.u16('s').u16('f').u16('x').u16(0);
    languages.u16(0x0440).u16(0x0443).u16(0);  // "ру"
    languages.u16(0);                          // padding

    BankBuilder banks;
    banks.u32(1).u32(111).u32(16).u32(8).u32(0x90 / 16).u32(0);
    BankBuilder sounds;
    sounds.u32(1).u32(222).u32(1).u32(4).u32(0x98).u32(1);
    BankBuilder externals;
    externals.u32(1).u32(5).u32(1).u32(1).u32(2).u32(0x9C).u32(0);  // id 0x100000005

    BankBuilder pck;
    pck.tag("AKPK").u32(0x14 + 0x24 + 0x18 + 0x18 + 0x1C).u32(1);
    pck.u32(0x24).u32(0x18).u32(0x18).u32(0x1C);
    for (const BankBuilder* table : {&languages, &banks, &sounds, &externals}) {
        for (const auto byte : table->data()) {
            pck.u8(byte);
        }
    }
    pck.zeros(4).tag("BKHDdata").tag("RIFF").tag("ab");
    return pck;
}

// Big-endian package without the externals table and with 8-bit names.
std::vector<std::uint8_t> package_be() {
    std::vector<std::uint8_t> data;
    const auto u32 = [&data](std::uint32_t value) {
        for (int shift = 24; shift >= 0; shift -= 8) {
            data.push_back(static_cast<std::uint8_t>(value >> shift));
        }
    };
    const auto text = [&data](std::string_view value) { data.insert(data.end(), value.begin(), value.end()); };

    text("AKPK");
    for (const std::uint32_t value : {0x10u + 0x10 + 0x04 + 0x18, 1u, 0x10u, 0x04u, 0x18u}) {
        u32(value);  // header size, version, language map, banks and sounds sizes
    }
    for (const std::uint32_t value : {1u, 0x0Cu, 0u}) {
        u32(value);  // language map: one entry
    }
    text("sfx");
    data.push_back(0);
    u32(0);  // no banks
    for (const std::uint32_t value : {1u, 333u, 1u, 4u, 0x50u, 0u}) {
        u32(value);  // sounds
    }
    data.resize(0x50, 0);
    text("RIFX");
    return data;
}

}  // namespace

TEST_CASE("package tables, languages and data") {
    const Package package(package_le().data());
    CHECK(package.version() == 1);
    CHECK_FALSE(package.big_endian());
    CHECK(package.languages().at(0) == "sfx");
    CHECK(package.languages().at(1) == "\xD1\x80\xD1\x83");
    REQUIRE(package.entries().size() == 3);

    const PackageEntry* bank = package.find(PackageTable::Banks, 111);
    REQUIRE(bank);
    CHECK(bank->offset == 0x90);
    CHECK(text_of(package.bytes(*bank)) == "BKHDdata");

    const PackageEntry* sound = package.find(PackageTable::Sounds, 222, 1);
    REQUIRE(sound);
    CHECK(text_of(package.bytes(*sound)) == "RIFF");
    CHECK_FALSE(package.find(PackageTable::Sounds, 222, 0));

    const PackageEntry* external = package.find(PackageTable::Externals, 0x100000005);
    REQUIRE(external);
    CHECK(text_of(package.bytes(*external)) == "ab");

    CHECK(package.entry_path(*bank) == "111.bnk");
    CHECK(package.entry_path(*sound) == utf8_to_path("\xD1\x80\xD1\x83") / "222.wem");
}

TEST_CASE("big-endian package without externals") {
    const Package package(package_be());
    CHECK(package.big_endian());
    CHECK(package.languages().at(0) == "sfx");
    REQUIRE(package.entries().size() == 1);
    CHECK(package.entries()[0].id == 333);
    CHECK(text_of(package.bytes(package.entries()[0])) == "RIFX");
}

TEST_CASE("broken packages are rejected") {
    CHECK_THROWS_AS(Package(std::vector<std::uint8_t>(0x20, 0)), VersionError);

    auto truncated = package_le().data();
    truncated.resize(truncated.size() - 1);
    CHECK_THROWS_AS(Package(truncated), ReaderError);
}

namespace {

void write_test_file(const std::filesystem::path& file, std::span<const std::uint8_t> data) {
    std::ofstream(file, std::ios::binary)
        .write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
}

}  // namespace

TEST_CASE("package entries are read from the header alone") {
    namespace fs = std::filesystem;
    const fs::path file = fs::temp_directory_path() / "wwiser_package_entries.pck";
    auto data = package_le().data();
    write_test_file(file, data);
    const auto entries = Package::read_entries(file);
    const auto loaded = Package::load(file).entries();
    REQUIRE(entries.size() == loaded.size());
    for (std::size_t i = 0; i < entries.size(); ++i) {
        CHECK(entries[i].id == loaded[i].id);
        CHECK(entries[i].table == loaded[i].table);
        CHECK(entries[i].language_id == loaded[i].language_id);
        CHECK(entries[i].size == loaded[i].size);
    }

    data.resize(0x90);  // the data cut off, like load()
    write_test_file(file, data);
    CHECK_THROWS_AS(Package::read_entries(file), ReaderError);
    data.resize(0x20);  // inside the header
    write_test_file(file, data);
    CHECK_THROWS_AS(Package::read_entries(file), ReaderError);
    std::ofstream(file, std::ios::binary) << "not a package at all";
    CHECK_THROWS_AS(Package::read_entries(file), VersionError);
    fs::remove(file);
}

TEST_CASE("opened packages read their entries from the file") {
    namespace fs = std::filesystem;
    const fs::path file = fs::temp_directory_path() / "wwiser_package_open.pck";
    const auto data = package_le().data();
    write_test_file(file, data);

    auto package = Package::open(file);
    REQUIRE(package.entries().size() == 3);
    CHECK(text_of(package.bytes(*package.find(PackageTable::Banks, 111))) == "BKHDdata");
    CHECK(package.write() == data);

    // saved elsewhere: still reads the original
    REQUIRE(package.replace(PackageTable::Sounds, 222, {'R', 'I', 'F', 'F', '!'}));
    const fs::path copy = fs::temp_directory_path() / "wwiser_package_open_copy.pck";
    package.save(copy);
    CHECK(package.edited());
    CHECK(Package::load(copy).write() == package.write());

    // saved over its own file: that file is the original now
    package.save(file);
    CHECK_FALSE(package.edited());
    CHECK_FALSE(fs::exists(fs::path(file).concat(".tmp")));
    CHECK(text_of(package.bytes(*package.find(PackageTable::Sounds, 222))) == "RIFF!");
    CHECK(text_of(package.bytes(*package.find(PackageTable::Externals, 0x100000005))) == "ab");
    CHECK(read_bytes(file) == read_bytes(copy));

    // the file changed by someone else
    write_test_file(file, data);
    CHECK_THROWS_AS(package.bytes(package.entries().front()), ReaderError);
    CHECK_THROWS_AS(package.write(), ReaderError);

    std::vector<std::uint8_t> cut(data.begin(), data.begin() + 0x98);  // the data of the bank only
    write_test_file(file, cut);
    CHECK_THROWS_AS(Package::open(file), ReaderError);
    fs::remove(file);
    fs::remove(copy);
}

TEST_CASE("package load_from_disk and write_to keep edits and aliases valid") {
    namespace fs = std::filesystem;
    const fs::path file = fs::temp_directory_path() / "wwiser_package_alias.pck";
    const fs::path temp = fs::temp_directory_path() / "wwiser_package_alias.staged.tmp";
    const auto data = package_le().data();
    write_test_file(file, data);

    auto first = Package::open(file);
    auto second = Package::open(file);
    CHECK_FALSE(first.source().empty());
    REQUIRE(first.replace(PackageTable::Sounds, 222, {'R', 'I', 'F', 'F', '!'}));

    // Preloading the second handle lets the first overwrite the file safely.
    second.load_from_disk();
    CHECK(second.source().empty());
    CHECK_FALSE(second.edited());

    first.write_to(temp);
    first.commit_temp(temp, file);
    CHECK_FALSE(first.edited());
    CHECK_FALSE(fs::exists(temp));
    CHECK(text_of(first.bytes(*first.find(PackageTable::Sounds, 222))) == "RIFF!");
    CHECK(text_of(second.bytes(*second.find(PackageTable::Sounds, 222))).size() == 4);

    // Preloading preserves edits when overwriting its own source file without reloading.
    REQUIRE(first.replace(PackageTable::Sounds, 222, {'W', 'A', 'V', 'E', '1', '2'}));
    first.load_from_disk();
    CHECK(first.edited());
    CHECK(first.source().empty());
    first.save(file);
    CHECK(first.edited());
    CHECK(text_of(first.bytes(*first.find(PackageTable::Sounds, 222))) == "WAVE12");

    // No stray .tmp files left next to `file`.
    for (const auto& entry : fs::directory_iterator(file.parent_path())) {
        const auto name = entry.path().filename().string();
        CHECK_FALSE((name.starts_with("wwiser_package_alias.pck.") && entry.path().extension() == ".tmp"));
    }
    fs::remove(file);
}

TEST_CASE("package extraction writes every entry") {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "wwiser_package_test";
    fs::remove_all(dir);

    const Package package(package_le().data());
    CHECK(package.extract(dir) == 3);
    CHECK(read_bytes(dir / "111.bnk") == std::vector<std::uint8_t>{'B', 'K', 'H', 'D', 'd', 'a', 't', 'a'});
    CHECK(read_bytes(dir / utf8_to_path("\xD1\x80\xD1\x83") / "222.wem").size() == 4);
    CHECK(fs::exists(dir / "4294967301.wem"));
    fs::remove_all(dir);
}

TEST_CASE("testdata packages", "[testdata]") {
    const auto files = testdata_files(".pck");
    if (files.empty()) {
        SKIP("no packages in " << WWISER_TESTDATA_DIR);
    }
    std::size_t banks = 0;
    for (const auto& file : files) {
        INFO(path_to_utf8(file));
        const auto package = Package::load(file);
        CHECK_FALSE(package.entries().empty());
        for (const PackageEntry& entry : package.entries(PackageTable::Sounds)) {
            CHECK(text_of(std::span<const std::uint8_t>(package.bytes(entry)).first(4)) == "RIFF");
        }
        for (const PackageEntry& entry : package.entries(PackageTable::Banks)) {
            const auto bytes = package.bytes(entry);
            const std::vector<std::uint8_t> data(bytes.begin(), bytes.end());
            const auto root = parse_bank(data, package.entry_path(entry).filename().string());
            CHECK(root->error_count() == 0);
            CHECK(write_bank(*root) == data);
            ++banks;
        }
    }
    CHECK(banks > 0);
}

TEST_CASE("unedited packages are written byte for byte") {
    const auto le = package_le().data();
    CHECK(Package(le).write() == le);
    const auto be = package_be();
    CHECK(Package(be).write() == be);
}

TEST_CASE("replaced entries move the data after them, aligned to their blocks") {
    Package package(package_le().data());
    CHECK_FALSE(package.replace(PackageTable::Sounds, 999, {}));
    REQUIRE(package.replace(PackageTable::Banks, 111, std::vector<std::uint8_t>(20, 0xBB)));
    REQUIRE(package.replace(PackageTable::Sounds, 222, {'R', 'I', 'F', 'F', '!'}, 1));
    CHECK(package.edited());
    CHECK(package.find(PackageTable::Banks, 111)->size == 20);
    CHECK(text_of(package.bytes(*package.find(PackageTable::Sounds, 222))) == "RIFF!");

    const Package again(package.write());
    const PackageEntry* bank = again.find(PackageTable::Banks, 111);
    const PackageEntry* sound = again.find(PackageTable::Sounds, 222);
    const PackageEntry* external = again.find(PackageTable::Externals, 0x100000005);
    REQUIRE((bank && sound && external));
    CHECK(bank->offset == 0x90);
    CHECK(bank->offset % 16 == 0);
    CHECK(text_of(again.bytes(*bank)) == std::string(20, '\xBB'));
    CHECK(sound->offset == 0x90 + 20);
    CHECK(text_of(again.bytes(*sound)) == "RIFF!");
    CHECK(external->offset == sound->offset + 5);
    CHECK(text_of(again.bytes(*external)) == "ab");
    CHECK(again.languages() == package.languages());
}

TEST_CASE("testdata packages are written byte for byte and edited", "[testdata]") {
    const auto files = testdata_files(".pck");
    if (files.empty()) {
        SKIP("no packages in " << WWISER_TESTDATA_DIR);
    }
    for (const auto& file : files) {
        INFO(path_to_utf8(file));
        CHECK(Package::open(file).write() == read_bytes(file));
        auto package = Package::load(file);
        CHECK(package.write() == read_bytes(file));

        // a modded bank (a bigger .wem inside) and a bigger streamed .wem
        const auto entries = package.entries();
        for (const PackageEntry& entry : entries) {
            auto data = package.bytes(entry);
            if (entry.table == PackageTable::Banks) {
                auto bank = parse_bank(data, "bank.bnk");
                if (const auto media = bank_media(*bank); !media.empty()) {
                    REQUIRE(
                        replace_media(*bank, media.front().id, std::vector<std::uint8_t>(media.front().size + 99, 7)));
                }
                REQUIRE(add_media(*bank, 0x7FFF0002, std::vector<std::uint8_t>(10, 1)));
                data = write_bank(*bank);
            } else {
                data.insert(data.end(), 33, 0);
            }
            REQUIRE(package.replace(entry.table, entry.id, data, entry.language_id));
        }

        const Package again(package.write());
        REQUIRE(again.entries().size() == entries.size());
        for (const PackageEntry& entry : again.entries()) {
            CHECK(entry.offset % std::max<std::uint32_t>(entry.block_size, 1) == 0);
            CHECK(text_of(again.bytes(entry)) == text_of(package.bytes(entry)));
            if (entry.table == PackageTable::Banks) {
                const auto bytes = again.bytes(entry);
                const auto bank = parse_bank({bytes.begin(), bytes.end()}, "bank.bnk");
                CHECK(bank->error_count() == 0);
                CHECK(bank_media(*bank).size() >= 1);
            }
        }
    }
}

TEST_CASE("added entries go into the tables by id and their data last") {
    Package package(package_le().data());
    REQUIRE(package.add(PackageTable::Sounds, 100, {'R', 'I', 'F', 'F', '1'}, 1));
    REQUIRE(package.add(PackageTable::Sounds, 300, {'R', 'I', 'F', 'F', '3'}, 0, 2048));
    REQUIRE(package.add(PackageTable::Banks, 50, std::vector<std::uint8_t>(3, 0xB5)));
    CHECK_FALSE(package.add(PackageTable::Sounds, 222, {}, 1));                   // already there
    CHECK(package.add(PackageTable::Sounds, 222, {'R', 'I', 'F', 'F', '0'}, 0));  // same id, other language
    CHECK_THROWS_AS(package.add(PackageTable::Sounds, 400, {}, 7), Error);        // no such language
    CHECK_THROWS_AS(package.add(PackageTable::Sounds, 0x100000000, {}), Error);   // 32-bit table
    CHECK(package.edited());

    const auto written = package.write();
    const Package again(written);
    REQUIRE(again.entries().size() == 7);
    std::vector<std::pair<std::uint64_t, std::uint32_t>> sounds;
    for (const PackageEntry& entry : again.entries(PackageTable::Sounds)) {
        sounds.emplace_back(entry.id, entry.language_id);
    }
    CHECK(sounds == std::vector<std::pair<std::uint64_t, std::uint32_t>>{{100, 1}, {222, 0}, {222, 1}, {300, 0}});

    const PackageEntry* bank = again.find(PackageTable::Banks, 50);
    REQUIRE(bank);
    CHECK(bank->block_size == 16);  // like the other banks
    CHECK(bank->offset % 16 == 0);
    CHECK(text_of(again.bytes(*bank)) == "\xB5\xB5\xB5");
    const PackageEntry* big_block = again.find(PackageTable::Sounds, 300);
    REQUIRE(big_block);
    CHECK(big_block->block_size == 2048);
    CHECK(big_block->offset % 2048 == 0);
    CHECK(text_of(again.bytes(*big_block)) == "RIFF3");
    CHECK(text_of(again.bytes(*again.find(PackageTable::Sounds, 100))) == "RIFF1");

    // old data first, in its order
    const PackageEntry* old_bank = again.find(PackageTable::Banks, 111);
    const PackageEntry* old_sound = again.find(PackageTable::Sounds, 222, 1);
    const PackageEntry* external = again.find(PackageTable::Externals, 0x100000005);
    REQUIRE((old_bank && old_sound && external));
    CHECK(text_of(again.bytes(*old_bank)) == "BKHDdata");
    CHECK(text_of(again.bytes(*old_sound)) == "RIFF");
    CHECK(text_of(again.bytes(*external)) == "ab");
    CHECK(old_bank->offset < old_sound->offset);
    CHECK(external->offset < bank->offset);
    CHECK(again.languages() == package.languages());

    // the written package is a plain package again
    CHECK(again.write() == written);
}

TEST_CASE("removed entries leave the tables and their data is dropped") {
    Package package(package_le().data());
    CHECK_FALSE(package.remove(PackageTable::Sounds, 999));
    REQUIRE(package.remove(PackageTable::Sounds, 222));
    CHECK_FALSE(package.find(PackageTable::Sounds, 222));
    REQUIRE(package.remove(PackageTable::Externals, 0x100000005));

    const auto written = package.write();
    const Package again(written);
    REQUIRE(again.entries().size() == 1);
    const PackageEntry* bank = again.find(PackageTable::Banks, 111);
    REQUIRE(bank);
    CHECK(text_of(again.bytes(*bank)) == "BKHDdata");
    CHECK(written.size() == bank->offset + bank->size);  // no leftovers of the removed data
    CHECK(text_of(std::span(written).subspan(0x14, 4)) == std::string_view("\x04\x00\x00\x00", 4));  // empty sounds

    // all entries removed, then one added back
    REQUIRE(package.remove(PackageTable::Banks, 111));
    CHECK(Package(package.write()).entries().empty());
    REQUIRE(package.add(PackageTable::Externals, 0x200000007, {'x'}));
    const Package external(package.write());
    REQUIRE(external.find(PackageTable::Externals, 0x200000007));
    CHECK(text_of(external.bytes(*external.find(PackageTable::Externals, 0x200000007))) == "x");
}

TEST_CASE("big-endian packages get entries added") {
    Package package(package_be());
    CHECK_THROWS_AS(package.add(PackageTable::Externals, 1, {}), Error);  // no externals table
    REQUIRE(package.add(PackageTable::Banks, 444, {'B', 'K', 'H', 'D'}));
    const Package again(package.write());
    CHECK(again.big_endian());
    REQUIRE(again.find(PackageTable::Banks, 444));
    CHECK(text_of(again.bytes(*again.find(PackageTable::Banks, 444))) == "BKHD");
    CHECK(text_of(again.bytes(*again.find(PackageTable::Sounds, 333))) == "RIFX");
}

TEST_CASE("testdata packages get entries added and removed", "[testdata]") {
    const auto files = testdata_files(".pck");
    if (files.empty()) {
        SKIP("no packages in " << WWISER_TESTDATA_DIR);
    }
    for (const auto& file : files) {
        INFO(path_to_utf8(file));
        auto package = Package::load(file);
        const auto original = package.entries();
        REQUIRE(package.add(PackageTable::Sounds, 1, std::vector<std::uint8_t>(77, 1)));
        REQUIRE(package.add(PackageTable::Sounds, 0xFFFFFFFF, std::vector<std::uint8_t>(5, 2)));
        REQUIRE(package.remove(original.front().table, original.front().id, original.front().language_id));

        const Package again(package.write());
        REQUIRE(again.entries().size() == original.size() + 1);
        CHECK_FALSE(again.find(original.front().table, original.front().id, original.front().language_id));
        for (const PackageEntry& entry : again.entries()) {
            CHECK(entry.offset % std::max<std::uint32_t>(entry.block_size, 1) == 0);
            CHECK(text_of(again.bytes(entry)) == text_of(package.bytes(entry)));
        }
        const auto sounds = again.entries(PackageTable::Sounds);
        CHECK(std::ranges::is_sorted(sounds, {}, [](const PackageEntry& e) { return std::pair(e.id, e.language_id); }));
    }
}
