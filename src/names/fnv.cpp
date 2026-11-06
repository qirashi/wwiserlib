#include <wwiser/fnv.h>

#include "text.h"

#include <algorithm>

namespace wwiser::fnv {
namespace {

constexpr std::uint32_t kOffsetBasis = 2166136261u;
constexpr std::uint32_t kPrime = 16777619u;
constexpr std::string_view kLastChars = "0123456789abcdefghijklmnopqrstuvwxyz_";

constexpr std::uint32_t step(std::uint32_t hash, unsigned char byte) noexcept {
    return (hash * kPrime) ^ byte;
}

bool is_lower_alpha(char c) noexcept {
    return c >= 'a' && c <= 'z';
}

bool is_digit(char c) noexcept {
    return c >= '0' && c <= '9';
}

}  // namespace

std::uint32_t hash_lower(std::string_view lowname) noexcept {
    std::uint32_t result = kOffsetBasis;
    for (const char c : lowname) {
        result = step(result, static_cast<unsigned char>(c));
    }
    return result;
}

std::uint32_t hash(std::string_view name) noexcept {
    std::uint32_t result = kOffsetBasis;
    for (const char c : name) {
        result = step(result, static_cast<unsigned char>(detail::ascii_lower(c)));
    }
    return result;
}

bool is_hashable(std::string_view lowname) noexcept {
    if (lowname.empty() || !(is_lower_alpha(lowname[0]) || lowname[0] == '_')) {
        return false;
    }
    return std::ranges::all_of(lowname, [](char c) { return is_lower_alpha(c) || is_digit(c) || c == '_'; });
}

bool is_hashable_extended(std::string_view lowname) noexcept {
    if (lowname.empty()) {
        return false;
    }
    const char first = lowname[0];
    if (!(is_lower_alpha(first) || is_digit(first) || first == '_')) {
        return false;
    }
    return std::ranges::all_of(lowname, [](char c) {
        return is_lower_alpha(c) || is_digit(c) || c == '_' || c == '(' || c == ')' || c == '-' || c == ' ' || c == ',';
    });
}

std::optional<std::string> unfuzzy(std::uint32_t id, std::string_view hashname) {
    if (id == 0 || hashname.empty()) {
        return std::nullopt;
    }
    const std::string lowname = detail::ascii_lower(hashname);
    const std::uint32_t base = hash_lower(std::string_view(lowname).substr(0, lowname.size() - 1));

    for (const char c : kLastChars) {
        if (step(base, static_cast<unsigned char>(c)) != id) {
            continue;
        }
        // uppercase only if the whole name is uppercase
        const bool has_lower = std::ranges::any_of(hashname, [](char h) { return h >= 'a' && h <= 'z'; });
        std::string result(hashname);
        result.back() = has_lower ? c : detail::ascii_upper(c);
        return result;
    }
    // possible with wrong (manually input) ids: not all 255 values are in the dictionary
    return std::nullopt;
}

}  // namespace wwiser::fnv
