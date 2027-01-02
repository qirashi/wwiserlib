#include <wwiser/versions.h>

#include <algorithm>
#include <array>
#include <utility>

namespace wwiser {
namespace {

// Wwise release -> bank version.
constexpr std::uint32_t kKnownVersions[] = {
    26,   // 2007.3?
    29,   // 2007.4?
    34,   // 2008.1?
    35,   // 2008.2?
    36,   // 2008.3?
    38,   // 2008.4
    44,   // 2009.1?
    45,   // 2009.2?
    46,   // 2009.3
    48,   // 2010.1
    52,   // 2010.2
    53,   // 2010.3
    56,   // 2011.1
    62,   // 2011.2
    65,   // 2011.3?
    70,   // 2012.1?
    72,   // 2012.2
    88,   // 2013.1/2
    89,   // 2013.2-B?
    112,  // 2014.1
    113,  // 2015.1
    118,  // 2016.1
    120,  // 2016.2
    122,  // 2017.1-B?
    125,  // 2017.1
    126,  // 2017.1-B?
    128,  // 2017.2
    129,  // 2017.2-B?
    132,  // 2018.1
    134,  // 2019.1
    135,  // 2019.2 (World of Tanks Blitz)
    136,  // 2019.2-B?
    140,  // 2021.1
    141,  // 2021.1-B?
    144,  // 2022.1-B
    145,  // 2022.1
    150,  // 2023.1 (World of Tanks)
    152,  // 2024.1-B
    154,  // 2024.1
    160,  // 2025.1.0-B
    168,  // 2025.1.0-B
    169,  // 2025.1.1-B
    171,  // 2025.1.2-B
    172,  // 2025.1.3
    176,  // 2026.1
};

constexpr std::array<std::pair<std::uint32_t, std::uint32_t>, 5> kCustomVersions = {{
    {0x8000007A, 122},
    {0x8000007E, 126},
    {0x80000081, 129},
    {0x80000087, 135},
    {0x80000088, 136},
}};

}  // namespace

std::span<const std::uint32_t> known_bank_versions() noexcept {
    return kKnownVersions;
}

bool is_known_bank_version(std::uint32_t version) noexcept {
    return std::ranges::binary_search(known_bank_versions(), version);
}

std::optional<std::uint32_t> custom_bank_version(std::uint32_t raw_version) noexcept {
    for (const auto& [raw, version] : kCustomVersions) {
        if (raw == raw_version) {
            return version;
        }
    }
    return std::nullopt;
}

}  // namespace wwiser
