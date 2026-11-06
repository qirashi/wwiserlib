#include "encode.h"

#include <wwiser/errors.h>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <format>
#include <limits>
#include <string>

namespace wwiser::detail {
namespace {

constexpr std::int64_t kUnionIntMax = 0x10000000;  // bigger raw values are read as floats

void append(std::vector<std::uint8_t>& out, std::uint64_t value, std::size_t size, bool big_endian) {
    for (std::size_t i = 0; i < size; ++i) {
        const std::size_t shift = big_endian ? (size - 1 - i) * 8 : i * 8;
        out.push_back(static_cast<std::uint8_t>(value >> shift));
    }
}

std::int64_t integer(const FieldValue& value, FieldType type) {
    if (const auto* number = std::get_if<std::int64_t>(&value)) {
        return *number;
    }
    if (const auto* number = std::get_if<std::uint64_t>(&value)) {
        if (*number <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
            return static_cast<std::int64_t>(*number);
        }
    }
    throw Error(std::format("{} needs an integer value", type_name(type)));
}

double floating(const FieldValue& value, FieldType type) {
    if (const auto* number = std::get_if<double>(&value)) {
        return *number;
    }
    return static_cast<double>(integer(value, type));
}

template <class T>
std::uint64_t checked(const FieldValue& value, FieldType type) {
    const auto number = integer(value, type);
    if (number < std::numeric_limits<T>::min() || number > std::numeric_limits<T>::max()) {
        throw Error(std::format("value {} doesn't fit {}", number, type_name(type)));
    }
    return static_cast<std::uint64_t>(number);
}

// 0xFFFFFFFF is read as -1 (such ids are shown as -1).
std::uint64_t unsigned32(const FieldValue& value, FieldType type) {
    return integer(value, type) == -1 ? 0xFFFFFFFFu : checked<std::uint32_t>(value, type);
}

// 7 bits per byte, most significant first; the high bit marks more bytes.
void append_var(std::vector<std::uint8_t>& out, std::int64_t value) {
    if (value < 0) {
        throw Error(std::format("var value {} is negative", value));
    }
    auto rest = static_cast<std::uint64_t>(value);
    const auto start = out.size();
    out.push_back(static_cast<std::uint8_t>(rest & 0x7F));
    while ((rest >>= 7) != 0) {
        out.push_back(static_cast<std::uint8_t>(0x80 | (rest & 0x7F)));
    }
    std::reverse(out.begin() + static_cast<std::ptrdiff_t>(start), out.end());
}

void append_union(std::vector<std::uint8_t>& out, const FieldValue& value, bool big_endian) {
    if (const auto* number = std::get_if<double>(&value)) {
        append(out, std::bit_cast<std::uint32_t>(static_cast<float>(*number)), 4, big_endian);
        return;
    }
    const auto number = integer(value, FieldType::Uni);
    if (number < 0 || number > kUnionIntMax) {
        throw Error(std::format("union int {} would be read as a float", number));
    }
    append(out, static_cast<std::uint64_t>(number), 4, big_endian);
}

const std::string& text(const FieldValue& value, FieldType type) {
    if (const auto* string = std::get_if<std::string>(&value)) {
        return *string;
    }
    throw Error(std::format("{} needs a string value", type_name(type)));
}

void append_fourcc(std::vector<std::uint8_t>& out, const FieldValue& value) {
    const auto* tag = std::get_if<FourCC>(&value);
    if (!tag) {
        throw Error("fourcc needs a FourCC value");
    }
    out.insert(out.end(), tag->bytes.begin(), tag->bytes.end());
}

void append_stz(std::vector<std::uint8_t>& out, const FieldValue& value) {
    const auto& string = text(value, FieldType::Stz);
    if (string.find('\0') != std::string::npos) {
        throw Error("stz can't contain a null");
    }
    out.insert(out.end(), string.begin(), string.end());
    out.push_back(0);
}

std::uint64_t unsigned64(const FieldValue& value) {
    if (const auto* number = std::get_if<std::uint64_t>(&value)) {
        return *number;
    }
    const auto number = integer(value, FieldType::U64);
    if (number < 0) {
        throw Error(std::format("value {} doesn't fit u64", number));
    }
    return static_cast<std::uint64_t>(number);
}

}  // namespace

std::vector<std::uint8_t> encode_value(FieldType type, const FieldValue& value, bool big_endian) {
    std::vector<std::uint8_t> out;
    append_value(out, type, value, big_endian);
    return out;
}

void append_value(std::vector<std::uint8_t>& out, FieldType type, const FieldValue& value, bool big_endian) {
    switch (type) {
        case FieldType::FourCC: append_fourcc(out, value); break;
        case FieldType::Stz: append_stz(out, value); break;
        case FieldType::Str: {
            const auto& string = text(value, type);
            out.insert(out.end(), string.begin(), string.end());
            break;
        }
        case FieldType::S64: append(out, static_cast<std::uint64_t>(integer(value, type)), 8, big_endian); break;
        case FieldType::U64: append(out, unsigned64(value), 8, big_endian); break;
        case FieldType::S32: append(out, checked<std::int32_t>(value, type), 4, big_endian); break;
        case FieldType::U32:
        case FieldType::Sid:
        case FieldType::Tid: append(out, unsigned32(value, type), 4, big_endian); break;
        case FieldType::S16: append(out, checked<std::int16_t>(value, type), 2, big_endian); break;
        case FieldType::U16: append(out, checked<std::uint16_t>(value, type), 2, big_endian); break;
        case FieldType::S8: append(out, checked<std::int8_t>(value, type), 1, big_endian); break;
        case FieldType::U8: append(out, checked<std::uint8_t>(value, type), 1, big_endian); break;
        case FieldType::F32:
            append(out, std::bit_cast<std::uint32_t>(static_cast<float>(floating(value, type))), 4, big_endian);
            break;
        case FieldType::D64: append(out, std::bit_cast<std::uint64_t>(floating(value, type)), 8, big_endian); break;
        case FieldType::Uni: append_union(out, value, big_endian); break;
        case FieldType::Var: append_var(out, integer(value, type)); break;
        case FieldType::Gap:
        case FieldType::Bit: throw Error(std::format("{} has no encoding", type_name(type)));
    }
}

FieldValue normalize_value(FieldType type, FieldValue value) {
    if (type == FieldType::U64) {
        if (const auto* number = std::get_if<std::int64_t>(&value); number && *number >= 0) {
            return static_cast<std::uint64_t>(*number);
        }
        return value;
    }
    if (const auto* number = std::get_if<std::uint64_t>(&value);
        number && *number <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        value = static_cast<std::int64_t>(*number);
    }
    const auto* number = std::get_if<std::int64_t>(&value);
    if (!number) {
        return value;
    }
    const bool unsigned32 = type == FieldType::U32 || type == FieldType::Sid || type == FieldType::Tid;
    if (unsigned32 && *number == 0xFFFFFFFF) {
        return std::int64_t{-1};
    }
    if (type == FieldType::F32 || type == FieldType::D64) {
        return static_cast<double>(*number);
    }
    return value;
}

bool uses_xorpad(FieldType type) noexcept {
    return type != FieldType::FourCC && type != FieldType::Str && type != FieldType::Gap;
}

}  // namespace wwiser::detail
