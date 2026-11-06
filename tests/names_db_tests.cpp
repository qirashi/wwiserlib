#include <wwiser/errors.h>
#include <wwiser/fnv.h>
#include <wwiser/name_db.h>
#include <wwiser/names.h>
#include <wwiser/parser.h>

#include <catch2/catch_test_macros.hpp>

#include <format>
#include <memory>
#include <string>

using namespace wwiser;

// tests/data/wwnames_test.db3: a small names database whose table spans several pages.

namespace {

std::filesystem::path test_db() {
    return utf8_to_path(WWISER_TESTS_DATA_DIR) / "wwnames_test.db3";
}

std::shared_ptr<const NameDb> shared_test_db() {
    return std::make_shared<const NameDb>(NameDb::load(test_db()));
}

}  // namespace

TEST_CASE("name database reads every row of the names table") {
    const NameDb db = NameDb::load(test_db());
    CHECK(db.size() == 1404);  // the row without a name is skipped

    for (int i = 0; i < 1500; ++i) {
        const auto name = std::format("name_{:04}", i);
        const auto* entry = db.find(fnv::hash(name));
        if (name.starts_with("name_01")) {
            CHECK_FALSE(entry);  // deleted
        } else {
            REQUIRE(entry);
            CHECK(entry->name == name);
        }
    }

    const std::string long_name = "long_" + std::string(3000, 'x');  // in overflow pages
    REQUIRE(db.find(fnv::hash(long_name)));
    CHECK(db.find(fnv::hash(long_name))->name == long_name);
    CHECK(db.find(777)->name ==
          "\xC3\x9Cn\xC3\xAF"
          "code name");
    CHECK_FALSE(db.find(12345));
}

TEST_CASE("name database finds ids that differ in the last byte") {
    const NameDb db = NameDb::load(test_db());
    const auto id = fnv::hash("bgm_7");
    const auto* close = db.find_close(id);
    REQUIRE(close);
    CHECK((close->id & 0xFFFFFF00) == (id & 0xFFFFFF00));
    CHECK(close->name == "bgm_1");
    CHECK_FALSE(db.find_close(0x10));
}

TEST_CASE("name database rejects other files") {
    CHECK_THROWS_AS(NameDb::from_bytes({'n', 'o', 't'}), Error);
    std::vector<std::uint8_t> header(512, 0);
    const std::string magic("SQLite format 3\0", 16);
    std::ranges::copy(magic, header.begin());
    header[16] = 0x01;  // page size 256: too small
    CHECK_THROWS_AS(NameDb::from_bytes(header), Error);
    CHECK_THROWS_AS(NameDb::load(test_db().parent_path() / "missing.db3"), Error);
}

TEST_CASE("names use the database after the lists") {
    Names names;
    names.set_database(shared_test_db());

    // exact id: added to the list, with the looser bus rules
    const NameRow* bus = names.find(fnv::hash("Master Audio Bus"));
    REQUIRE(bus);
    CHECK(bus->hashname == "Master Audio Bus");
    CHECK(bus->extended);
    CHECK(names.row(bus->id) == bus);

    // close id: the database name with its last char fixed
    const NameRow* bgm = names.find(fnv::hash("bgm_7"));
    REQUIRE(bgm);
    CHECK(bgm->hashname == "bgm_7");

    // "none" fields take no hashnames
    CHECK_FALSE(names.find(fnv::hash("name_0042"), HashType::None));
    CHECK(names.find(fnv::hash("name_0042")));

    // lists come first
    names.add(fnv::hash("name_0060"), "List Name");
    CHECK(names.find(fnv::hash("name_0060"))->guidname == "List Name");
    CHECK_FALSE(names.find(fnv::hash("name_0060"))->hashname);

    names.set_fuzzy(false);
    CHECK_FALSE(names.find(fnv::hash("bgm_8")));
    CHECK(names.find(fnv::hash("name_0070")));
}

TEST_CASE("names load one database") {
    Names names;
    CHECK_FALSE(names.load_database(test_db().parent_path() / "missing.db3"));
    CHECK_FALSE(names.database());
    CHECK(names.load_database(test_db()));
    CHECK(names.database()->size() == 1404);
    CHECK_FALSE(names.load_database(test_db()));  // already loaded

    // a broken file is logged, not thrown
    int errors = 0;
    Names other([&](LogLevel level, std::string_view) { errors += level == LogLevel::Error; });
    CHECK_FALSE(other.load_database(utf8_to_path(WWISER_TESTS_DATA_DIR) / ".." / "names_tests.cpp"));
    CHECK(errors == 1);
}
