#pragma once

#include <wwiser/value.h>

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace wwiser {

class LutFormatter;

// Turns a raw field value into a readable "valuefmt" string.
class Formatter {
public:
    virtual ~Formatter() = default;
    virtual std::string format(FieldType type, const FieldValue& value) const = 0;
    // The lookup table of the formatter (the names of the values of the
    // field), or nullptr. Fields of the same name can have different tables
    // (modulators and objects).
    virtual const LutFormatter* lookup_table() const noexcept { return nullptr; }
};

class HexFormatter final : public Formatter {
public:
    explicit HexFormatter(bool fixed = false, int zeropad = 0) noexcept;
    std::string format(FieldType type, const FieldValue& value) const override;

private:
    bool fixed_;
    int zeropad_;
};

constexpr std::int64_t fourcc_key(const char (&tag)[5]) noexcept {
    return FourCC::from(std::string_view(tag, 4)).key();
}

// Hex value plus description from a lookup table: "0x02 [Sound]".
class LutFormatter final : public Formatter {
public:
    struct Entry {
        std::int64_t key;
        std::string_view text;
    };

    LutFormatter(std::initializer_list<Entry> entries, int zeropad = 0);
    std::string format(FieldType type, const FieldValue& value) const override;
    std::optional<std::string_view> find(std::int64_t key) const noexcept;
    // The name of a field value (a number or a tag); nullopt if the table hasn't it.
    std::optional<std::string_view> name_of(const FieldValue& value) const noexcept;
    const std::vector<Entry>& entries() const noexcept { return entries_; }  // sorted by key
    const LutFormatter* lookup_table() const noexcept override { return this; }

private:
    std::vector<Entry> entries_;  // sorted by key
    HexFormatter hex_;
};

// Speaker mask: "0x00003 [FL FR]".
class ChannelConfigFormatter final : public Formatter {
public:
    std::string format(FieldType type, const FieldValue& value) const override;
};

namespace formats {
extern const HexFormatter hex;
extern const HexFormatter hex_fixed;
extern const ChannelConfigFormatter channel_config;
}  // namespace formats

}  // namespace wwiser
