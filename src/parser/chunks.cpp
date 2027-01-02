#include "chunks.h"

#include "../defs/luts.h"
#include "plugins.h"

#include <wwiser/errors.h>

#include <algorithm>
#include <array>
#include <format>
#include <utility>

namespace wwiser::detail {
namespace {

using ChunkReader = void (*)(Object&);

constexpr std::uint32_t kBankTypeAndHashVersion = 143;

// Star Fox Zero / Star Fox Guard (v112) set the feedback flag in every bank but
// have no feedback data.
constexpr std::array<std::int64_t, 2> kV112BuggyProjectIds = {0x000004A0, 0x00000950};

// Army of Two: The 40th Day: some v44 banks have one extra v45 field.
constexpr std::array<std::int64_t, 7> kAot2BuggyBankIds = {
    3915989931,  // Amb_Spot_Sparks
    2026489925,  // Destructibles_Car
    3309142066,  // gun_type_m249saw
    4045268090,  // SE_Embassy_Morality_Immoral
    4259715843,  // Trig_CamShake_Debris
    2610742330,  // Global_VO
    2867304520,  // VO_INT_FDI_HEAVIES
};

template <std::size_t N>
bool contains(const std::array<std::int64_t, N>& values, std::int64_t value) {
    return std::ranges::find(values, value) != values.end();
}

// ------------------------------------------------------------------ BKHD

// Autodetects banks whose header flags don't match their real layout.
void detect_buggy_banks(Root& root, std::int64_t project_id) {
    const auto version = root.version();
    if (version == 112 && root.big_endian() && contains(kV112BuggyProjectIds, project_id)) {
        root.set_feedback(false);
    }
    if (version == 44 && project_id == 0 && !root.feedback() && root.big_endian() && root.id() &&
        contains(kAot2BuggyBankIds, *root.id())) {
        root.set_subversion(45);
    }
    // Dance on Broadway (Wii) v45 has one field less than Army of Two v45
    if (version == 45 && !root.feedback()) {
        root.set_subversion(45);
    }
}

std::int64_t header_padding(std::uint32_t version, std::int64_t chunk_size) {
    if (version <= 26)
        return chunk_size - 0x18;
    if (version <= 76)
        return chunk_size - 0x10;
    if (version < kBankTypeAndHashVersion)
        return chunk_size - 0x14;
    return chunk_size - 0x14 - 0x04 - 0x10;
}

void process_bank_header(Object& chunk) {
    // CAkBankMgr::ProcessBankHeader
    chunk.set_name("BankHeader");
    Root& root = chunk.root();
    const auto version = root.version();
    const auto chunk_size = chunk.last_int();

    Object& obj = chunk.node("AkBankHeader");

    if (version <= 26) {
        obj.u32x("bInitializationBank");
        obj.u32x("unknown");
        obj.u32("dwBankGeneratorVersion");
        root.set_feedback(!root.big_endian());  // Too Human has no feedback
    } else {
        if (root.custom()) {
            obj.u32x("dwBankGeneratorVersion");
        } else {
            obj.u32("dwBankGeneratorVersion");
        }
        obj.sid("dwSoundBankID").fnv(HashType::Bank);
        root.set_id(obj.last_int());
    }

    if (version <= 122) {
        obj.u32("dwLanguageID").fmt(luts::language_id);
    } else {
        obj.sid("dwLanguageID").fnv(HashType::Language);
    }
    root.set_lang(obj.last_int());

    if (version <= 26) {
        obj.u64("timestamp?");
        root.set_id(obj.last_int());  // no real id, timestamp is used instead
    } else if (version <= 126) {
        obj.u32x("bFeedbackInBank");
        root.set_feedback((obj.last_int() & 1) != 0);
    } else {
        Field& alt_values = obj.u32x("uAltValues");
        const auto value = alt_values.int_value();
        alt_values.bit(version <= 134 ? "bUnused" : "uAlignment", value, 0, 0xFFFF)
            .bit("bDeviceAllocated", value, 16, 0xFFFF);
    }

    std::int64_t project_id = 0;
    if (version > 76) {
        obj.u32("dwProjectID");
        project_id = obj.last_int();
    }

    if (version >= kBankTypeAndHashVersion) {
        obj.u32("dwSoundBankType").fmt(luts::AkBankTypeEnum);
        obj.gap("abyBankHash", 0x10);
    }

    // rest is padding, sometimes used to align DATA to the sector size
    if (const auto padding = header_padding(version, chunk_size); padding > 0) {
        obj.gap("padding", padding);
    }

    detect_buggy_banks(root, project_id);
}

// ------------------------------------------------------------------ DATA

// Ancient banks mix the media index into DATA.
void parse_old_data(Object& chunk, std::int64_t chunk_size) {
    Object& index = chunk.node("MediaIndex");
    index.u32("uNumMedias");
    const auto count = index.last_int();
    index.u32x("unknown");  // null / optional header size?
    index.u32x("uMediasSize");
    index.u32x("uPaddingSize");  // after entries, before data
    const auto padding = index.last_int();

    index.u32x("uChunkSize");
    index.u32x("unknown");
    index.u32x("uDataOffset");
    index.u32x("uDataSize");
    chunk_size -= 0x20;

    for (Object& media : index.list("pLoadedMedia", "MediaHeader", count)) {
        media.u32("unknown");   // always -1
        media.u32x("unknown");  // always 0
        media.u32("trackID?");  // usually entry number, or -1
        media.u32x("unknown");  // 5 or -1?
        media.u32x("uOffset");  // from DATA, or -1 if none
        media.u32x("uSize");    // 0 if none
        chunk_size -= 0x18;
    }

    index.gap("pPadding", padding);
    chunk_size -= padding;

    chunk.node("Data").gap("pData", chunk_size);
}

void process_data_chunk(Object& chunk) {
    // CAkBankMgr::ProcessDataChunk
    chunk.set_name("DataChunk");
    const auto chunk_size = chunk.last_int();
    if (chunk.root().version() <= 26) {
        parse_old_data(chunk, chunk_size);
    } else {
        chunk.gap("pData", chunk_size);
    }
}

// ------------------------------------------------------------------ STID

void parse_old_string_entries(Object& obj, std::int64_t size) {
    obj.u32("entries");
    const auto count = obj.last_int();

    Object& offsets = obj.node("Offsets");
    for (std::int64_t i = 0; i < count; ++i) {
        offsets.u32x("offset");  // points after all offsets, can be -1
    }
    obj.gap("strings", size - 0x04 - count * 0x04);
}

std::int64_t parse_old_string_subchunks(Object& obj, std::int64_t chunk_size) {
    Object& strings = obj.node("StringChunk");
    strings.u32x("uiType");
    const auto type = strings.last_int();
    chunk_size -= 0x04;

    for (Object& sub : strings.list("pSub", "StringSubchunk", type)) {
        sub.tid("ulStateGroupID");
        sub.u32x("uiSize");
        const auto size = sub.last_int();
        parse_old_string_entries(sub, size);
        chunk_size -= size + 0x08;
    }
    return chunk_size;
}

std::int64_t parse_old_string_chunk(Object& obj, std::int64_t chunk_size) {
    Object& strings = obj.node("StringChunk");
    strings.u32x("uiType");
    const auto type = strings.last_int();
    chunk_size -= 0x04;

    strings.u32x("uiSize");
    const auto size = strings.last_int();
    parse_old_string_entries(strings, size);
    chunk_size -= size + 0x04;

    if (type == 2 || type == 5 || type == 9) {
        chunk_size = parse_old_string_subchunks(strings, chunk_size);
    }
    return chunk_size;
}

// Layout of ancient string tables is only partially understood.
void parse_old_string_mapping(Object& chunk) {
    auto chunk_size = chunk.last_int();
    while (chunk_size != 0) {
        chunk_size = parse_old_string_chunk(chunk, chunk_size);
    }
}

void read_string_mapping_group(Object& group) {
    group.u32x("uiType").fmt(luts::AKBKStringType);
    group.u32x("uiSize");
    for (Object& entry : group.list("BankIDToFileName", "AKBKHashHeader", group.last_field())) {
        entry.tid("bankID").fnv(HashType::Bank);
        entry.u8("stringsize");
        entry.str("FileName", entry.last_int());
        group.root().add_string(std::get<std::string>(entry.lastval()));
    }
}

void process_string_mapping_chunk(Object& chunk) {
    // CAkBankMgr::ProcessStringMappingChunk
    chunk.set_name("StringMappingChunk");
    if (chunk.root().version() <= 26) {
        parse_old_string_mapping(chunk);
        return;
    }

    const auto end = *chunk.bound_end();
    if (chunk.position() == end) {
        return;
    }

    // Keep the existing tree layout for the first group.
    read_string_mapping_group(chunk);
    while (chunk.position() < end) {
        read_string_mapping_group(chunk.node("StringMappingGroup"));
    }
}

// ------------------------------------------------------------------ DIDX, PLAT, INIT

void load_media_index(Object& chunk) {
    // CAkBankMgr::LoadMediaIndex
    chunk.set_name("MediaIndex");
    const bool has_padding = chunk.root().version() > 172;
    const std::int64_t entry_size = has_padding ? 0x10 : 0x0C;
    const auto count = chunk.last_int() / entry_size;

    for (Object& media : chunk.list("pLoadedMedia", "MediaHeader", count)) {
        media.sid("id").fnv(HashType::None);
        media.u32x("uOffset");
        media.u32x("uSize");
        if (has_padding) {
            media.u32x("uPadding");
        }
    }
}

// Strings before v137 are prefixed with their size, later ones end with a null.
void read_bank_string(Object& obj, std::string size_name, std::string name) {
    if (obj.root().version() <= 136) {
        obj.u32(std::move(size_name));
        obj.str(std::move(name), obj.last_int());
    } else {
        obj.stz(std::move(name));
    }
}

void process_custom_platform_chunk(Object& chunk) {
    // CAkBankMgr::ProcessCustomPlatformChunk
    chunk.set_name("CustomPlatformChunk");
    read_bank_string(chunk, "uStringSize", "pCustomPlatformName");
}

void process_plugin_chunk(Object& chunk) {
    // CAkBankMgr::ProcessPluginChunk
    chunk.set_name("PluginChunk");
    chunk.u32("count");
    for (Object& plugin : chunk.list("pAKPluginList", "IAkPlugin", chunk.last_field())) {
        parse_plugin(plugin);
        read_bank_string(plugin, "uStringSize", "pDLLName");  // AK::ReadBankStringUtf8
    }
}

// ------------------------------------------------------------------ dispatch

struct ChunkEntry {
    FourCC tag;
    ChunkReader reader;
};

constexpr std::array<ChunkEntry, 10> kChunkReaders = {{
    {FourCC::from("BKHD"), process_bank_header},
    {FourCC::from("HIRC"), process_hirc_chunk},
    {FourCC::from("DATA"), process_data_chunk},
    {FourCC::from("FXPR"), process_fx_params_chunk},
    {FourCC::from("ENVS"), process_env_settings_chunk},
    {FourCC::from("STID"), process_string_mapping_chunk},
    {FourCC::from("STMG"), process_global_settings_chunk},
    {FourCC::from("DIDX"), load_media_index},               // 034>=
    {FourCC::from("PLAT"), process_custom_platform_chunk},  // 113>=
    {FourCC::from("INIT"), process_plugin_chunk},           // 118>=
}};

ChunkReader find_chunk_reader(const FourCC& tag) noexcept {
    const auto it = std::ranges::find(kChunkReaders, tag, &ChunkEntry::tag);
    return it == kChunkReaders.end() ? nullptr : it->reader;
}

}  // namespace

void parse_chunk(Object& chunk) {
    std::string tag_text = "None";
    try {
        chunk.fourcc("dwTag").fmt(luts::chunk_type);
        const FourCC tag = std::get<FourCC>(chunk.lastval());
        tag_text = python_bytes_repr(tag.bytes);
        chunk.u32x("dwChunkSize").bound_parent();

        const auto reader = find_chunk_reader(tag);
        if (!reader) {
            if (tag == FourCC{}) {
                throw VersionError("error, padding chunk found (maybe incorrectly ripped, recheck tools)");
            }
            throw VersionError(std::format("error, unknown chunk type {}", tag_text));
        }
        reader(chunk);
    } catch (const ParseError& e) {
        chunk.add_error(e.what());
    } catch (const ReaderError& e) {
        throw ReaderError(std::format("failed parsing chunk {}: {}", tag_text, e.what()));
    }
    chunk.consume();
}

void parse_akbk_chunk(Object& chunk) {
    try {
        chunk.fourcc("dwTag").fmt(luts::chunk_type);
        chunk.u32x("unknown");
        chunk.u32x("unknown");
    } catch (const ParseError& e) {
        chunk.add_error(e.what());
    }
}

}  // namespace wwiser::detail
