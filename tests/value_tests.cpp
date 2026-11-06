#include <wwiser/value.h>

#include <catch2/catch_test_macros.hpp>

#include <limits>

using namespace wwiser;

TEST_CASE("floats print like Python repr") {
    CHECK(python_float_repr(1.0) == "1.0");
    CHECK(python_float_repr(-2.5) == "-2.5");
    CHECK(python_float_repr(0.0) == "0.0");
    CHECK(python_float_repr(-0.0) == "-0.0");
    CHECK(python_float_repr(static_cast<double>(0.1f)) == "0.10000000149011612");
    CHECK(python_float_repr(100000.0) == "100000.0");
    CHECK(python_float_repr(1e15) == "1000000000000000.0");
    CHECK(python_float_repr(1e16) == "1e+16");
    CHECK(python_float_repr(0.0001) == "0.0001");
    CHECK(python_float_repr(0.00001) == "1e-05");
    CHECK(python_float_repr(1.5e-7) == "1.5e-07");
    CHECK(python_float_repr(std::numeric_limits<double>::infinity()) == "inf");
    CHECK(python_float_repr(std::numeric_limits<double>::quiet_NaN()) == "nan");
}

TEST_CASE("bytes print like Python repr") {
    CHECK(python_str(FourCC::from("BKHD")) == "b'BKHD'");
    CHECK(python_str(FourCC{}) == "b'\\x00\\x00\\x00\\x00'");
    CHECK(python_str(FourCC::from("a'b\\")) == "b\"a'b\\\\\"");
}

TEST_CASE("integer view of values") {
    CHECK(as_int(FieldValue{std::int64_t{-1}}) == -1);
    CHECK(as_int(FieldValue{2.0}) == 2);
    CHECK_FALSE(as_int(FieldValue{2.5}).has_value());
    CHECK_FALSE(as_int(FieldValue{std::string("x")}).has_value());
    CHECK_FALSE(as_int(FieldValue{std::numeric_limits<std::uint64_t>::max()}).has_value());
}

TEST_CASE("numbers and union bits of values") {
    CHECK(as_number(FieldValue{std::int64_t{-3}}) == -3.0);
    CHECK(as_number(FieldValue{std::uint64_t{7}}) == 7.0);
    CHECK(as_number(FieldValue{2.5}) == 2.5);
    CHECK_FALSE(as_number(FieldValue{std::string("text")}));

    CHECK(union_bits(FieldValue{std::int64_t{-1}}) == 0xFFFFFFFFu);
    CHECK(union_bits(FieldValue{std::uint64_t{0x12345678}}) == 0x12345678u);
    CHECK(union_bits(FieldValue{1.0}) == 0x3F800000u);  // 1.0f
    CHECK(union_bits(FieldValue{FourCC::from("BKHD")}) == 0u);
}
