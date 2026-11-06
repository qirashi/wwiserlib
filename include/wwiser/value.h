#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>

namespace wwiser {

struct FourCC {
    std::array<std::uint8_t, 4> bytes{};

    static constexpr FourCC from(std::string_view tag) noexcept {
        FourCC result;
        for (std::size_t i = 0; i < result.bytes.size() && i < tag.size(); ++i) {
            result.bytes[i] = static_cast<std::uint8_t>(tag[i]);
        }
        return result;
    }

    // Packs bytes in reading order, same as fourcc_key().
    constexpr std::int64_t key() const noexcept {
        return (std::int64_t{bytes[0]} << 24) | (std::int64_t{bytes[1]} << 16) | (std::int64_t{bytes[2]} << 8) |
               std::int64_t{bytes[3]};
    }

    friend constexpr bool operator==(const FourCC&, const FourCC&) = default;
};

// A field value: integer, float, string or fourcc.
using FieldValue = std::variant<std::int64_t, std::uint64_t, double, std::string, FourCC>;

// Physical field types. Bit is the type of a bit part of a field (FieldPart).
enum class FieldType : std::uint8_t {
    FourCC,
    D64,
    S64,
    U64,
    S32,
    U32,
    F32,
    Sid,
    Tid,
    Uni,
    S16,
    U16,
    S8,
    U8,
    Var,
    Gap,
    Str,
    Stz,
    Bit,
};

// Short type name used in dumps ("u32", "sid", ...). Bit returns "bit".
std::string_view type_name(FieldType type) noexcept;

// Bytes a field occupies for bounds checks: -1 when variable.
std::int64_t nominal_size(FieldType type) noexcept;

// Integer view of a value: ints, and floats with an integral value (Python equality).
std::optional<std::int64_t> as_int(const FieldValue& value) noexcept;

// Number view of a value: ints and floats; nullopt for text and fourcc.
std::optional<double> as_number(const FieldValue& value) noexcept;

// The 32 bits of an AkPropValue union (FieldType::Uni) as the bank stores
// them. The parser reads the union as an int or a float by its value,
// so an int prop with a big or negative value, an id,
// comes as a float: the bits give it back either way.
std::uint32_t union_bits(const FieldValue& value) noexcept;

// Python str() of a value: its text in the XML dump.
std::string python_str(const FieldValue& value);
std::string python_float_repr(double value);
std::string python_bytes_repr(std::span<const std::uint8_t> bytes);

}  // namespace wwiser
