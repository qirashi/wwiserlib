#include "bank_builder.h"

#include <wwiser/wem.h>

#include <catch2/catch_test_macros.hpp>

using namespace wwiser;

namespace {

// RIFF WAVE with a PCM "fmt " and `data_size` bytes of data.
BankBuilder pcm_wem(std::uint16_t channels, std::uint32_t rate, std::uint32_t data_size) {
    BankBuilder fmt;
    fmt.u16(0x0001)
        .u16(channels)
        .u32(rate)
        .u32(rate * channels * 2)
        .u16(static_cast<std::uint16_t>(channels * 2))
        .u16(16);
    BankBuilder body;
    body.tag("WAVE").chunk("fmt ", fmt);
    body.tag("data").u32(data_size).zeros(data_size);
    BankBuilder wem;
    wem.chunk("RIFF", body);
    return wem;
}

}  // namespace

TEST_CASE("wem header gives codec, format and length") {
    const auto wem = pcm_wem(2, 48000, 400);
    const auto info = read_wem_info(wem.data());
    REQUIRE(info);
    CHECK(info->codec() == "PCM");
    CHECK(info->channels == 2);
    CHECK(info->sample_rate == 48000);
    CHECK(info->samples == 100u);
    CHECK(info->exact_length());
    CHECK(info->fmt_offset == 20);
    CHECK(info->data_offset == 44);
    CHECK(info->data_size == 400);
    CHECK(info->seconds() == 100.0 / 48000);
    CHECK_FALSE(info->big_endian);
}

TEST_CASE("wem header is enough, the data may be cut") {
    auto bytes = pcm_wem(1, 24000, 4000).data();
    bytes.resize(100);  // a prefetched start
    const auto info = read_wem_info(bytes);
    REQUIRE(info);
    CHECK(info->data_size == 4000);
    CHECK(info->samples == 2000u);
}

TEST_CASE("wem length of ADPCM and Opus") {
    // PTADPCM stereo: frames of 0x24 bytes per channel, 64 samples each
    BankBuilder pt;
    pt.u16(0x8311).u16(2).u32(32000).u32(36000).u16(0x48).u16(4).u16(6).u16(0).u32(0x3102);
    BankBuilder pt_body;
    pt_body.tag("WAVE").chunk("fmt ", pt);
    pt_body.tag("data").u32(0x48 * 3).zeros(0x48 * 3);
    BankBuilder pt_wem;
    pt_wem.chunk("RIFF", pt_body);
    const auto pt_info = read_wem_info(pt_wem.data());
    REQUIRE(pt_info);
    CHECK(pt_info->samples == 3u * 64);

    // Opus: the count is in "fmt "
    BankBuilder opus;
    opus.u16(0x3040).u16(1).u32(48000).u32(5000).u16(0).u16(0).u16(16).u16(0).u32(0x4101);
    opus.u32(4321).u32(0).u32(4321 + 312);
    BankBuilder opus_body;
    opus_body.tag("WAVE").chunk("fmt ", opus);
    opus_body.tag("data").u32(4).zeros(4);
    BankBuilder opus_wem;
    opus_wem.chunk("RIFF", opus_body);
    const auto opus_info = read_wem_info(opus_wem.data());
    REQUIRE(opus_info);
    CHECK(opus_info->codec() == "Opus");
    CHECK(opus_info->samples == 4321u);
}

TEST_CASE("other files are not wem") {
    BankBuilder text;
    text.tag("BKHD").u32(0).zeros(16);
    CHECK_FALSE(read_wem_info(text.data()));

    BankBuilder no_data;
    no_data.tag("RIFF").u32(4).tag("WAVE");
    CHECK_FALSE(read_wem_info(no_data.data()));
}
