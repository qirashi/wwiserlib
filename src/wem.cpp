#include <wwiser/wem.h>

#include <algorithm>

namespace wwiser {
namespace {

// Format tags of .wem (vgmstream wwise.c).
constexpr std::uint16_t kPcm = 0x0001;
constexpr std::uint16_t kImaAdpcm = 0x0002;
constexpr std::uint16_t kPcmExtensible = 0xFFFE;
constexpr std::uint16_t kVorbis = 0xFFFF;
constexpr std::uint16_t kOpusNx = 0x3039;
constexpr std::uint16_t kOpus = 0x3040;
constexpr std::uint16_t kOpusWem = 0x3041;
constexpr std::uint16_t kPtAdpcm = 0x8311;
constexpr std::uint16_t kXma2 = 0x0166;
constexpr std::uint16_t kAac = 0xAAC0;

// Vorbis "fmt " of size 0x42 keeps the vorb data at 0x18 of the chunk.
constexpr std::size_t kVorbisFmtSize = 0x42;
constexpr std::size_t kVorbisFmtVorb = 0x18;
// Opus "fmt " (0x3040 and 0x3041) keeps the sample count at 0x18.
constexpr std::size_t kOpusFmtSamples = 0x18;
// A PTADPCM frame: two whole samples and the step index, then two per byte.
constexpr std::size_t kPtAdpcmHeader = 5;

class Bytes {
public:
    Bytes(std::span<const std::uint8_t> data, bool big_endian) noexcept : data_(data), big_endian_(big_endian) {}

    bool has(std::size_t offset, std::size_t size) const noexcept {
        return offset <= data_.size() && size <= data_.size() - offset;
    }
    std::uint32_t u32(std::size_t offset) const noexcept { return value(offset, 4); }
    std::uint16_t u16(std::size_t offset) const noexcept { return static_cast<std::uint16_t>(value(offset, 2)); }
    bool tag(std::size_t offset, std::string_view text) const noexcept {
        return has(offset, 4) &&
               std::equal(text.begin(), text.end(), data_.begin() + static_cast<std::ptrdiff_t>(offset),
                          [](char a, std::uint8_t b) { return static_cast<std::uint8_t>(a) == b; });
    }

private:
    std::uint32_t value(std::size_t offset, std::size_t size) const noexcept {
        std::uint32_t result = 0;
        for (std::size_t i = 0; i < size; ++i) {
            const std::size_t index = big_endian_ ? offset + i : offset + size - 1 - i;
            result = (result << 8) | data_[index];
        }
        return result;
    }

    std::span<const std::uint8_t> data_;
    bool big_endian_;
};

void read_fmt(const Bytes& bytes, std::size_t offset, std::size_t size, WemInfo& info) {
    info.format_tag = bytes.u16(offset);
    info.channels = bytes.u16(offset + 2);
    info.sample_rate = bytes.u32(offset + 4);
    info.bytes_per_second = bytes.u32(offset + 8);
    if (info.format_tag == kVorbis && size == kVorbisFmtSize && bytes.has(offset + kVorbisFmtVorb, 4)) {
        info.samples = bytes.u32(offset + kVorbisFmtVorb);
    }
    if ((info.format_tag == kOpus || info.format_tag == kOpusWem) && size >= kOpusFmtSamples + 4 &&
        bytes.has(offset + kOpusFmtSamples, 4)) {
        info.samples = bytes.u32(offset + kOpusFmtSamples);
    }
}

void count_samples(const Bytes& bytes, std::size_t fmt_offset, WemInfo& info) {
    if (info.samples || info.channels == 0) {
        return;
    }
    const std::uint16_t block_align = bytes.u16(fmt_offset + 12);
    const std::uint16_t bits = bytes.u16(fmt_offset + 14);
    if ((info.format_tag == kPcm || info.format_tag == kPcmExtensible) && bits != 0) {
        info.samples = static_cast<std::uint32_t>(info.data_size / (info.channels * (bits / 8u)));
    } else if (info.format_tag == kImaAdpcm && block_align != 0) {
        // 4 header bytes per channel and block, then two samples per byte; the
        // header sample takes the place of the last nibble (vgmstream WWISE_IMA)
        const std::size_t per_block = (block_align / info.channels - 4) * 2;
        info.samples = static_cast<std::uint32_t>(info.data_size / block_align * per_block);
    } else if (info.format_tag == kPtAdpcm && block_align / info.channels > kPtAdpcmHeader) {
        const std::size_t frame = block_align / info.channels;
        const std::size_t per_block = 2 + (frame - kPtAdpcmHeader) * 2;
        info.samples = static_cast<std::uint32_t>(info.data_size / block_align * per_block);
    }
}

}  // namespace

std::string_view WemInfo::codec() const noexcept {
    switch (format_tag) {
        case kPcm:
        case kPcmExtensible: return "PCM";
        case kImaAdpcm: return "IMA ADPCM";
        case kVorbis: return "Vorbis";
        case kOpusNx:
        case kOpus:
        case kOpusWem: return "Opus";
        case kPtAdpcm: return "PTADPCM";
        case kXma2: return "XMA2";
        case kAac: return "AAC";
        default: return "unknown";
    }
}

std::optional<double> WemInfo::seconds() const noexcept {
    if (samples && sample_rate != 0) {
        return static_cast<double>(*samples) / sample_rate;
    }
    if (bytes_per_second != 0) {
        return static_cast<double>(data_size) / bytes_per_second;
    }
    return std::nullopt;
}

std::optional<WemInfo> read_wem_info(std::span<const std::uint8_t> data) {
    const Bytes probe(data, false);
    const bool big_endian = probe.tag(0, "RIFX");
    if (!(probe.tag(0, "RIFF") || big_endian) || !probe.tag(8, "WAVE")) {
        return std::nullopt;
    }
    const Bytes bytes(data, big_endian);
    WemInfo info;
    info.big_endian = big_endian;
    std::optional<std::size_t> fmt_offset;
    std::size_t offset = 12;
    while (bytes.has(offset, 8)) {
        const std::size_t size = bytes.u32(offset + 4);
        const std::size_t body = offset + 8;
        if (bytes.tag(offset, "fmt ") && bytes.has(body, 16)) {
            fmt_offset = body;
            info.fmt_offset = body;
            info.fmt_size = size;
            read_fmt(bytes, body, size, info);
        } else if (bytes.tag(offset, "vorb") && bytes.has(body, 4)) {
            info.samples = bytes.u32(body);
        } else if (bytes.tag(offset, "data")) {
            info.data_offset = body;
            info.data_size = size;
            break;  // the payload may be cut (prefetch), nothing after it is needed
        }
        offset = body + size + (size & 1);
    }
    if (!fmt_offset || info.data_offset == 0) {
        return std::nullopt;
    }
    count_samples(bytes, *fmt_offset, info);
    return info;
}

}  // namespace wwiser
