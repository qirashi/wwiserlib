#include <wwiser/value.h>

#include <bit>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <format>
#include <limits>
#include <stdexcept>

namespace wwiser {
namespace {

template <class... Ts>
struct Overloaded : Ts... {
    using Ts::operator()...;
};

struct ShortestDigits {
    std::string digits;  // significant digits without the decimal point
    int exponent = 0;    // scientific exponent of the first digit
};

// Shortest round-trip digits, the same ones Python's repr() uses.
ShortestDigits shortest_digits(double magnitude) {
    char buffer[64];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), magnitude, std::chars_format::scientific);
    if (result.ec != std::errc{}) {
        throw std::runtime_error("float formatting failed");
    }
    const std::string_view text(buffer, static_cast<std::size_t>(result.ptr - buffer));
    const auto exponent_pos = text.find('e');

    ShortestDigits out;
    for (const char c : text.substr(0, exponent_pos)) {
        if (c != '.') {
            out.digits += c;
        }
    }
    out.exponent = std::atoi(std::string(text.substr(exponent_pos + 1)).c_str());
    return out;
}

}  // namespace

std::string_view type_name(FieldType type) noexcept {
    switch (type) {
        case FieldType::FourCC: return "4cc";
        case FieldType::D64: return "d64";
        case FieldType::S64: return "s64";
        case FieldType::U64: return "u64";
        case FieldType::S32: return "s32";
        case FieldType::U32: return "u32";
        case FieldType::F32: return "f32";
        case FieldType::Sid: return "sid";
        case FieldType::Tid: return "tid";
        case FieldType::Uni: return "uni";
        case FieldType::S16: return "s16";
        case FieldType::U16: return "u16";
        case FieldType::S8: return "s8";
        case FieldType::U8: return "u8";
        case FieldType::Var: return "var";
        case FieldType::Gap: return "gap";
        case FieldType::Str: return "str";
        case FieldType::Stz: return "stz";
        case FieldType::Bit: return "bit";
    }
    return "?";
}

std::int64_t nominal_size(FieldType type) noexcept {
    switch (type) {
        case FieldType::D64:
        case FieldType::S64:
        case FieldType::U64: return 8;
        case FieldType::FourCC:
        case FieldType::S32:
        case FieldType::U32:
        case FieldType::F32:
        case FieldType::Sid:
        case FieldType::Tid:
        case FieldType::Uni: return 4;
        case FieldType::S16:
        case FieldType::U16: return 2;
        case FieldType::S8:
        case FieldType::U8:
        case FieldType::Var: return 1;
        case FieldType::Gap:
        case FieldType::Str:
        case FieldType::Stz: return -1;
        case FieldType::Bit: return 0;
    }
    return 0;
}

std::optional<std::int64_t> as_int(const FieldValue& value) noexcept {
    return std::visit(Overloaded{
                          [](std::int64_t v) -> std::optional<std::int64_t> { return v; },
                          [](std::uint64_t v) -> std::optional<std::int64_t> {
                              if (v > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
                                  return std::nullopt;
                              }
                              return static_cast<std::int64_t>(v);
                          },
                          [](double v) -> std::optional<std::int64_t> {
                              constexpr double kLimit = 9.2e18;
                              if (!std::isfinite(v) || std::trunc(v) != v || std::abs(v) > kLimit) {
                                  return std::nullopt;
                              }
                              return static_cast<std::int64_t>(v);
                          },
                          [](const auto&) -> std::optional<std::int64_t> { return std::nullopt; },
                      },
                      value);
}

std::optional<double> as_number(const FieldValue& value) noexcept {
    return std::visit(Overloaded{
                          [](std::int64_t v) -> std::optional<double> { return static_cast<double>(v); },
                          [](std::uint64_t v) -> std::optional<double> { return static_cast<double>(v); },
                          [](double v) -> std::optional<double> { return v; },
                          [](const auto&) -> std::optional<double> { return std::nullopt; },
                      },
                      value);
}

std::uint32_t union_bits(const FieldValue& value) noexcept {
    return std::visit(Overloaded{
                          [](std::int64_t v) { return static_cast<std::uint32_t>(v); },
                          [](std::uint64_t v) { return static_cast<std::uint32_t>(v); },
                          [](double v) { return std::bit_cast<std::uint32_t>(static_cast<float>(v)); },
                          [](const auto&) { return std::uint32_t{0}; },
                      },
                      value);
}

std::string python_float_repr(double value) {
    if (std::isnan(value)) {
        return "nan";
    }
    if (std::isinf(value)) {
        return value < 0 ? "-inf" : "inf";
    }
    if (value == 0.0) {
        return std::signbit(value) ? "-0.0" : "0.0";
    }

    const ShortestDigits number = shortest_digits(std::abs(value));
    const std::string& digits = number.digits;
    const int point = number.exponent + 1;  // digits before the decimal point
    const auto digit_count = static_cast<int>(digits.size());

    std::string out = value < 0 ? "-" : "";
    if (point <= -4 || point > 16) {
        out += digits[0];
        if (digit_count > 1) {
            out += '.';
            out += digits.substr(1);
        }
        out += std::format("e{}{:02}", number.exponent < 0 ? '-' : '+', std::abs(number.exponent));
    } else if (point <= 0) {
        out += "0.";
        out.append(static_cast<std::size_t>(-point), '0');
        out += digits;
    } else if (point >= digit_count) {
        out += digits;
        out.append(static_cast<std::size_t>(point - digit_count), '0');
        out += ".0";
    } else {
        out += digits.substr(0, static_cast<std::size_t>(point));
        out += '.';
        out += digits.substr(static_cast<std::size_t>(point));
    }
    return out;
}

std::string python_bytes_repr(std::span<const std::uint8_t> bytes) {
    bool has_single = false;
    bool has_double = false;
    for (const auto b : bytes) {
        has_single = has_single || b == '\'';
        has_double = has_double || b == '"';
    }
    const char quote = (has_single && !has_double) ? '"' : '\'';

    std::string out = "b";
    out += quote;
    for (const auto b : bytes) {
        if (b == static_cast<std::uint8_t>(quote) || b == '\\') {
            out += '\\';
            out += static_cast<char>(b);
        } else if (b == '\t') {
            out += "\\t";
        } else if (b == '\n') {
            out += "\\n";
        } else if (b == '\r') {
            out += "\\r";
        } else if (b < 0x20 || b >= 0x7F) {
            out += std::format("\\x{:02x}", b);
        } else {
            out += static_cast<char>(b);
        }
    }
    out += quote;
    return out;
}

std::string python_str(const FieldValue& value) {
    return std::visit(Overloaded{
                          [](std::int64_t v) { return std::to_string(v); },
                          [](std::uint64_t v) { return std::to_string(v); },
                          [](double v) { return python_float_repr(v); },
                          [](const std::string& v) { return v; },
                          [](const FourCC& v) { return python_bytes_repr(v.bytes); },
                      },
                      value);
}

}  // namespace wwiser
