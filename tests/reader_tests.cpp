#include <wwiser/errors.h>
#include <wwiser/reader.h>

#include <catch2/catch_test_macros.hpp>

using namespace wwiser;

TEST_CASE("reads numbers in both endiannesses") {
    Reader reader({0x01, 0x02, 0x03, 0x04, 0x01, 0x02, 0x03, 0x04});
    CHECK(reader.u32() == 0x04030201u);
    reader.set_big_endian(true);
    CHECK(reader.u32() == 0x01020304u);
    CHECK(reader.eof());
}

TEST_CASE("guesses endianness from a size field") {
    Reader little({0, 0, 0, 0, 0x14, 0, 0, 0});
    little.guess_endian32(4);
    CHECK_FALSE(little.big_endian());

    Reader big({0, 0, 0, 0, 0, 0, 0, 0x14});
    big.guess_endian32(4);
    CHECK(big.big_endian());
    CHECK(big.position() == 0);
}

TEST_CASE("xorpad applies to numeric reads only") {
    Reader reader({0xFF, 0x00, 0x00, 0x00, 'A', 'B', 'C', 'D'});
    reader.set_xorpad({0xFF, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF});
    CHECK(reader.u32() == 0u);
    CHECK(reader.fourcc() == FourCC::from("ABCD"));
}

TEST_CASE("strings drop one trailing null") {
    Reader reader({'i', 'Z', 0, 'x'});
    CHECK(reader.str(3) == "iZ");
    CHECK(reader.str(0).empty());
}

TEST_CASE("reading past the end throws") {
    Reader reader({0x01, 0x02});
    CHECK_THROWS_AS(reader.u32(), ReaderError);
    CHECK_THROWS_AS(reader.gap(3), ReaderError);
    CHECK_THROWS_AS(reader.skip(-1), ReaderError);
}
