#include <wwiser/format.h>

#include <algorithm>
#include <array>
#include <format>
#include <utility>

namespace wwiser {
namespace {

// Hex digits per type; types not listed print as plain values.
std::optional<int> hex_width(FieldType type) noexcept {
    switch (type) {
        case FieldType::U64: return 16;
        case FieldType::U32: return 8;
        case FieldType::U16: return 4;
        case FieldType::U8:
        case FieldType::Var:
        case FieldType::Gap: return 2;
        default: return std::nullopt;
    }
}

std::optional<std::uint64_t> as_unsigned(const FieldValue& value) noexcept {
    if (const auto* u = std::get_if<std::uint64_t>(&value)) {
        return *u;
    }
    if (const auto* i = std::get_if<std::int64_t>(&value); i && *i >= 0) {
        return static_cast<std::uint64_t>(*i);
    }
    return std::nullopt;
}

std::optional<std::int64_t> lut_key(const FieldValue& value) noexcept {
    if (const auto* tag = std::get_if<FourCC>(&value)) {
        return tag->key();
    }
    return as_int(value);
}

constexpr std::array<std::string_view, 18> kSpeakerNames = {
    "FL", "FR", "FC", "LFE", "BL", "BR", "FLC", "FRC", "BC", "SL", "SR", "TC", "TFL", "TFC", "TFR", "TBL", "TBC", "TBR",
};

}  // namespace

HexFormatter::HexFormatter(bool fixed, int zeropad) noexcept : fixed_(fixed), zeropad_(zeropad) {}

std::string HexFormatter::format(FieldType type, const FieldValue& value) const {
    const auto width = hex_width(type);
    if (!width) {
        return python_str(value);
    }
    if (const auto* i = std::get_if<std::int64_t>(&value); i && *i < 0) {
        return std::to_string(*i);
    }
    const auto number = as_unsigned(value);
    if (!number) {
        return python_str(value);
    }
    if (zeropad_ > 0) {
        return std::format("0x{:0{}X}", *number, zeropad_);
    }
    if (!fixed_) {
        return std::format("0x{:02X}", *number);
    }
    if (type == FieldType::U64) {
        return std::format("0x{:>16X}", *number);  // u64 is padded with spaces
    }
    return std::format("0x{:0{}X}", *number, *width);
}

LutFormatter::LutFormatter(std::initializer_list<Entry> entries, int zeropad)
    : entries_(entries), hex_(false, zeropad) {
    std::ranges::sort(entries_, {}, &Entry::key);
}

std::optional<std::string_view> LutFormatter::find(std::int64_t key) const noexcept {
    const auto it = std::ranges::lower_bound(entries_, key, {}, &Entry::key);
    if (it == entries_.end() || it->key != key) {
        return std::nullopt;
    }
    return it->text;
}

std::optional<std::string_view> LutFormatter::name_of(const FieldValue& value) const noexcept {
    const auto key = lut_key(value);
    return key ? find(*key) : std::nullopt;
}

std::string LutFormatter::format(FieldType type, const FieldValue& value) const {
    return std::format("{} [{}]", hex_.format(type, value), name_of(value).value_or("?"));
}

std::string ChannelConfigFormatter::format(FieldType /*type*/, const FieldValue& value) const {
    const auto mask = as_unsigned(value).value_or(0);
    std::string speakers;
    for (unsigned bit = 0; bit < 32; ++bit) {
        if ((mask & (std::uint64_t{1} << bit)) == 0) {
            continue;
        }
        if (!speakers.empty()) {
            speakers += ' ';
        }
        speakers += bit < kSpeakerNames.size() ? kSpeakerNames[bit] : "?";
    }
    return std::format("0x{:05X} [{}]", mask, speakers.empty() ? "None" : speakers);
}

namespace formats {
const HexFormatter hex{};
const HexFormatter hex_fixed{true};
const ChannelConfigFormatter channel_config{};
}  // namespace formats

}  // namespace wwiser
