#include <wwiser/format.h>

#include <catch2/catch_test_macros.hpp>

using namespace wwiser;

TEST_CASE("hex formatter follows wfmt rules") {
    const FieldValue twenty{std::int64_t{20}};
    CHECK(formats::hex.format(FieldType::U32, twenty) == "0x14");
    CHECK(formats::hex_fixed.format(FieldType::U32, twenty) == "0x00000014");
    CHECK(formats::hex_fixed.format(FieldType::U16, twenty) == "0x0014");
    CHECK(formats::hex_fixed.format(FieldType::U64, FieldValue{std::uint64_t{20}}) == "0x              14");
    CHECK(HexFormatter(false, 8).format(FieldType::U32, twenty) == "0x00000014");
    CHECK(formats::hex.format(FieldType::U32, FieldValue{std::int64_t{-1}}) == "-1");
    CHECK(formats::hex.format(FieldType::Bit, twenty) == "20");
    CHECK(formats::hex.format(FieldType::Sid, twenty) == "20");
}

TEST_CASE("lookup formatter appends description") {
    const LutFormatter lut({{0x01, "State"}, {0x02, "Sound"}});
    CHECK(lut.format(FieldType::U8, FieldValue{std::int64_t{2}}) == "0x02 [Sound]");
    CHECK(lut.format(FieldType::U8, FieldValue{std::int64_t{9}}) == "0x09 [?]");

    const LutFormatter tags({{fourcc_key("BKHD"), "Bank Header"}});
    CHECK(tags.format(FieldType::FourCC, FieldValue{FourCC::from("BKHD")}) == "b'BKHD' [Bank Header]");
}

TEST_CASE("channel config lists speakers") {
    CHECK(formats::channel_config.format(FieldType::U32, FieldValue{std::int64_t{3}}) == "0x00003 [FL FR]");
    CHECK(formats::channel_config.format(FieldType::U32, FieldValue{std::int64_t{0}}) == "0x00000 [None]");
}

TEST_CASE("formatters give their lookup tables") {
    const LutFormatter lut({{0x01, "State"}, {0x02, "Sound"}});
    const Formatter& formatter = lut;
    REQUIRE(formatter.lookup_table() == &lut);
    CHECK(formatter.lookup_table()->find(0x02) == "Sound");
    CHECK_FALSE(static_cast<const Formatter&>(formats::hex).lookup_table());
}

TEST_CASE("lookup tables name field values and list their entries by key") {
    const LutFormatter lut({{0x02, "Sound"}, {0x01, "State"}});
    CHECK(lut.name_of(FieldValue{std::int64_t{1}}) == "State");
    CHECK(lut.name_of(FieldValue{std::uint64_t{2}}) == "Sound");
    CHECK_FALSE(lut.name_of(FieldValue{std::int64_t{9}}));
    REQUIRE(lut.entries().size() == 2);
    CHECK(lut.entries().front().key == 0x01);

    const LutFormatter tags({{fourcc_key("BKHD"), "Bank Header"}});
    CHECK(tags.name_of(FieldValue{FourCC::from("BKHD")}) == "Bank Header");
}
