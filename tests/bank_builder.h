#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

// Builds little-endian bank bytes for tests.
class BankBuilder {
public:
    BankBuilder& u8(std::uint8_t value) {
        data_.push_back(value);
        return *this;
    }

    BankBuilder& u16(std::uint16_t value) {
        data_.push_back(static_cast<std::uint8_t>(value));
        data_.push_back(static_cast<std::uint8_t>(value >> 8));
        return *this;
    }

    BankBuilder& u32(std::uint32_t value) {
        for (int shift = 0; shift < 32; shift += 8) {
            data_.push_back(static_cast<std::uint8_t>(value >> shift));
        }
        return *this;
    }

    BankBuilder& tag(std::string_view text) {
        data_.insert(data_.end(), text.begin(), text.end());
        return *this;
    }

    BankBuilder& zeros(std::size_t count) {
        data_.insert(data_.end(), count, 0);
        return *this;
    }

    BankBuilder& chunk(std::string_view name, const BankBuilder& body) {
        tag(name);
        u32(static_cast<std::uint32_t>(body.data_.size()));
        data_.insert(data_.end(), body.data_.begin(), body.data_.end());
        return *this;
    }

    const std::vector<std::uint8_t>& data() const { return data_; }

private:
    std::vector<std::uint8_t> data_;
};

// BKHD body of a v135 bank (Wwise 2019.2, World of Tanks Blitz).
inline BankBuilder bank_header_v135(std::uint32_t bank_id) {
    BankBuilder body;
    body.u32(135).u32(bank_id).u32(393239870).u32(16).u32(0);
    return body;
}
