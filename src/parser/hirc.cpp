#include "hirc/hirc.h"
#include "chunks.h"

#include <wwiser/errors.h>

#include <algorithm>
#include <array>
#include <format>
#include <span>

namespace wwiser::detail {
namespace {

using HircReader = void (*)(Object&);

struct HircType {
    std::int64_t type;
    HircReader reader;
};

// Types 0x01-0x0F are the same in all versions.
constexpr auto kHircTypes = std::to_array<HircType>({
    {0x01, hirc::read_state},
    {0x02, hirc::read_sound},
    {0x03, hirc::read_action},
    {0x04, hirc::read_event},
    {0x05, hirc::read_ran_seq_cntr},
    {0x06, hirc::read_switch_cntr},
    {0x07, hirc::read_actor_mixer},
    {0x08, hirc::read_bus},
    {0x09, hirc::read_layer_cntr},
    {0x0A, hirc::read_music_segment},
    {0x0B, hirc::read_music_track},
    {0x0C, hirc::read_music_switch_cntr},
    {0x0D, hirc::read_music_ran_seq_cntr},
    {0x0E, hirc::read_attenuation},
    {0x0F, hirc::read_dialogue_event},
});

constexpr auto kHircTypes072 = std::to_array<HircType>({
    {0x10, hirc::read_feedback_bus},   // v26+
    {0x11, hirc::read_feedback_node},  // v46+
    {0x12, hirc::read_fx_share_set},   // v52+
    {0x13, hirc::read_fx_custom},      // v52+
    {0x14, hirc::read_aux_bus},        // v72+
});

// 0x10/0x11 use CAkBankReader::Skip in the SDK, but appear in test banks.
constexpr auto kHircTypes126 = std::to_array<HircType>({
    {0x10, hirc::read_feedback_bus},
    {0x11, hirc::read_feedback_node},
    {0x12, hirc::read_fx_share_set},
    {0x13, hirc::read_fx_custom},
    {0x14, hirc::read_aux_bus},
    {0x15, hirc::read_lfo_modulator},       // v112+
    {0x16, hirc::read_envelope_modulator},  // v112+
    {0x17, hirc::read_audio_device},        // v118+
});

constexpr auto kHircTypes128 = std::to_array<HircType>({
    {0x10, hirc::read_fx_share_set},
    {0x11, hirc::read_fx_custom},
    {0x12, hirc::read_aux_bus},
    {0x13, hirc::read_lfo_modulator},
    {0x14, hirc::read_envelope_modulator},
    {0x15, hirc::read_audio_device},
    {0x16, hirc::read_time_modulator},  // v132+
    {0x17, hirc::read_sidechain_mix},   // v168+
});

std::span<const HircType> versioned_hirc_types(std::uint32_t version) noexcept {
    if (version <= 72)
        return kHircTypes072;
    if (version <= 126)
        return kHircTypes126;
    return kHircTypes128;
}

HircReader find_in(std::span<const HircType> types, std::int64_t hirc_type) noexcept {
    const auto it = std::ranges::find(types, hirc_type, &HircType::type);
    return it != types.end() ? it->reader : nullptr;
}

// Reader for each HIRC object type.
// Unknown types are kept as a skipped block.
HircReader find_hirc_reader(std::uint32_t version, std::int64_t hirc_type) noexcept {
    if (const auto reader = find_in(kHircTypes, hirc_type)) {
        return reader;
    }
    return find_in(versioned_hirc_types(version), hirc_type);
}

void read_hirc_item(Object& item, std::uint32_t version) {
    // AkBank::AKBKSubHircSection
    Field& type = version <= 48 ? item.u32x("eHircType") : item.u8x("eHircType");
    const auto hirc_type = type.int_value();
    // Older banks use 0x17 for AudioDevice through v126, then leave it unused until v168.
    const bool unknown_sidechain_type = hirc_type == 0x17 && version > 126 && version < 168;
    if (!unknown_sidechain_type) {
        type.fmt(item.root().defs().hirc_type());
    }
    item.u32x("dwSectionSize").bound_parent();
    if (unknown_sidechain_type) {
        item.consume();
        return;
    }

    try {
        if (const auto reader = find_hirc_reader(version, hirc_type)) {
            reader(item);
        }
    } catch (const ParseError& e) {
        item.add_error(e.what());
    }
    item.consume();
}

}  // namespace

void process_hirc_item(Object& item) {
    read_hirc_item(item, item.root().version());
}

void process_hirc_chunk(Object& chunk) {
    // CAkBankMgr::ProcessHircChunk
    chunk.set_name("HircChunk");
    const auto version = chunk.root().version();

    std::size_t count = 0;
    try {
        chunk.u32("NumReleasableHircItem");
        for (Object& item : chunk.list("listLoadedItem", "AkListLoadedItem", chunk.last_field())) {
            read_hirc_item(item, version);
            ++count;
        }
    } catch (const ReaderError& e) {
        throw ReaderError(std::format("failed parsing HIRC item {}: {}", count, e.what()));
    }
}

}  // namespace wwiser::detail
