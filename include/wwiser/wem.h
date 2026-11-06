#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

// What the RIFF header of a .wem says: codec, channels, rate, length.
// The format tags are those of vgmstream (wwise.c).

namespace wwiser {

struct WemInfo {
    std::uint16_t format_tag = 0;  // WAVEFORMATEX wFormatTag
    std::uint16_t channels = 0;
    std::uint32_t sample_rate = 0;
    std::uint32_t bytes_per_second = 0;
    std::size_t fmt_offset = 0;  // start of the "fmt " payload
    std::size_t fmt_size = 0;
    std::size_t data_offset = 0;  // start of the "data" payload
    std::size_t data_size = 0;
    std::optional<std::uint32_t> samples;  // known for PCM, IMA ADPCM, PTADPCM, Vorbis and Opus
    bool big_endian = false;               // RIFX

    // "PCM", "Vorbis", "Opus"...; "unknown" for other tags.
    std::string_view codec() const noexcept;
    // Exact when the sample count is known, else estimated from the byte rate.
    std::optional<double> seconds() const noexcept;
    bool exact_length() const noexcept { return samples.has_value(); }
};

// nullopt if the data isn't a RIFF/RIFX WAVE with "fmt " and "data". The
// header is enough: a prefetched start of a .wem is read too.
std::optional<WemInfo> read_wem_info(std::span<const std::uint8_t> data);

}  // namespace wwiser
