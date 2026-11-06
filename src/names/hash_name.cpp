#include <wwiser/fnv.h>

#include <algorithm>
#include <string>
#include <string_view>

namespace wwiser::fnv {
namespace {

constexpr std::uint32_t kBasis = 2166136261u;
constexpr std::uint32_t kPrime = 16777619u;

// kPrime is odd, so it has an inverse modulo 2^32 (Newton's iteration).
constexpr std::uint32_t inverse(std::uint32_t value) {
    std::uint32_t x = value;
    for (int i = 0; i < 5; ++i) {
        x *= 2 - value * x;
    }
    return x;
}
constexpr std::uint32_t kPrimeInverse = inverse(kPrime);
static_assert(kPrime * kPrimeInverse == 1u);

constexpr std::string_view kAlphabet = "abcdefghijklmnopqrstuvwxyz0123456789";
constexpr std::string_view kPrefix = "id_";
constexpr int kFront = 4;  // chars after the prefix, from the table
constexpr int kBack = 3;   // chars before the "_<id>" tail, searched backwards

std::uint32_t step(std::uint32_t hash, char c) {
    return (hash * kPrime) ^ static_cast<std::uint8_t>(c);
}

std::uint32_t unstep(std::uint32_t hash, char c) {
    return (hash ^ static_cast<std::uint8_t>(c)) * kPrimeInverse;
}

std::string chars(std::uint32_t index, int count) {
    std::string out(static_cast<std::size_t>(count), 'a');
    for (int i = count - 1; i >= 0; --i) {
        out[static_cast<std::size_t>(i)] = kAlphabet[index % kAlphabet.size()];
        index /= static_cast<std::uint32_t>(kAlphabet.size());
    }
    return out;
}

std::uint32_t power(std::uint32_t base, int exponent) {
    std::uint32_t result = 1;
    for (int i = 0; i < exponent; ++i) {
        result *= base;
    }
    return result;
}

}  // namespace

void HashNameFinder::build_table() {
    std::uint32_t start = kBasis;
    for (const char c : kPrefix) {
        start = step(start, c);
    }
    const std::uint32_t count = power(static_cast<std::uint32_t>(kAlphabet.size()), kFront);
    table_.reserve(count);
    for (std::uint32_t index = 0; index < count; ++index) {
        std::uint32_t hash = start;
        for (const char c : chars(index, kFront)) {
            hash = step(hash, c);
        }
        table_.push_back({hash, index});
    }
    std::ranges::sort(
        table_, [](const Entry& a, const Entry& b) { return a.hash != b.hash ? a.hash < b.hash : a.index < b.index; });
}

std::optional<std::string> HashNameFinder::find(std::uint32_t id) {
    if (table_.empty()) {
        build_table();
    }
    // Undo the fixed tail "_<id>", then the back chars, and look for the
    // hash the front part must reach.
    const std::string tail = "_" + std::to_string(id);
    std::uint32_t before_tail = id;
    for (auto it = tail.rbegin(); it != tail.rend(); ++it) {
        before_tail = unstep(before_tail, *it);
    }
    const std::uint32_t count = power(static_cast<std::uint32_t>(kAlphabet.size()), kBack);
    for (std::uint32_t index = 0; index < count; ++index) {
        const std::string back = chars(index, kBack);
        std::uint32_t needed = before_tail;
        for (auto it = back.rbegin(); it != back.rend(); ++it) {
            needed = unstep(needed, *it);
        }
        const auto match = std::ranges::lower_bound(table_, needed, {}, &Entry::hash);
        if (match != table_.end() && match->hash == needed) {
            std::string name = std::string(kPrefix) + chars(match->index, kFront) + back + tail;
            if (hash(name) == id) {
                return name;
            }
        }
    }
    return std::nullopt;
}

}  // namespace wwiser::fnv
