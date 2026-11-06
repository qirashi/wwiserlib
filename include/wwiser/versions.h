#pragma once

#include <cstdint>
#include <optional>
#include <span>

namespace wwiser {

// Versions up to this one have incomplete support.
inline constexpr std::uint32_t kAncientVersionMax = 25;

// Bank versions checked against Wwise SDKs or real games.
std::span<const std::uint32_t> known_bank_versions() noexcept;
bool is_known_bank_version(std::uint32_t version) noexcept;

// Maps vendor-specific versions (Total War series) to the standard layout.
std::optional<std::uint32_t> custom_bank_version(std::uint32_t raw_version) noexcept;

}  // namespace wwiser
