#include "tree_helpers.h"

#include <wwiser/versions.h>

#include <bit>
#include <sstream>

using namespace wwiser;

TEST_CASE("parses header, media index and data") {
    BankBuilder media_index;
    media_index.u32(290016793).u32(0).u32(16);
    BankBuilder data;
    data.zeros(16);

    BankBuilder bank;
    bank.chunk("BKHD", bank_header_v135(456382354)).chunk("DIDX", media_index).chunk("DATA", data);

    const auto root = parse(bank);
    REQUIRE(root->version() == 135);
    CHECK(root->id() == 456382354);
    CHECK(root->lang() == 393239870);
    CHECK(root->error_count() == 0);
    CHECK(root->skip_count() == 0);
    REQUIRE(root->children().size() == 3);

    const Object& header = child_object(*root, 0);
    CHECK(header.name() == "BankHeader");
    const Object& bank_header = child_object(header, 2);
    CHECK(field_of(bank_header, "dwSoundBankID").int_value() == 456382354);
    CHECK(field_of(bank_header, "uAltValues").parts().size() == 2);

    const Object& index = child_object(*root, 1);
    CHECK(index.name() == "MediaIndex");
    REQUIRE(index.children().size() > 2);
    const Node& entries = *index.children()[2];
    REQUIRE(entries.children().size() == 1);
    const Object& entry = child_object(entries, 0);
    CHECK(field_of(entry, "id").int_value() == 290016793);
    CHECK(field_of(entry, "uSize").int_value() == 16);

    CHECK(child_object(*root, 2).name() == "DataChunk");
}

TEST_CASE("bank type and hash start at bank version 143") {
    SECTION("v142 uses the original header") {
        BankBuilder header;
        header.u32(142).u32(1).u32(0).u32(16).u32(0).zeros(4);
        BankBuilder bank;
        bank.chunk("BKHD", header);

        const auto root = parse(bank);
        CHECK(root->error_count() == 0);
        const auto& fields = object_of(child_object(*root, 0), "AkBankHeader");
        CHECK(field_of(fields, "padding").size() == 4);
    }

    SECTION("v143 reads the type and hash") {
        BankBuilder header;
        header.u32(143).u32(1).u32(0).u32(16).u32(0).u32(30).zeros(16).zeros(4);
        BankBuilder bank;
        bank.chunk("BKHD", header);

        const auto root = parse(bank);
        CHECK(root->error_count() == 0);
        const auto& fields = object_of(child_object(*root, 0), "AkBankHeader");
        CHECK(field_of(fields, "dwSoundBankType").int_value() == 30);
        CHECK(field_of(fields, "abyBankHash").size() == 16);
        CHECK(field_of(fields, "padding").size() == 4);
    }
}

TEST_CASE("parses all string mapping groups") {
    BankBuilder mappings;
    mappings.u32(1).u32(1).u32(100).u8(5).tag("first");
    mappings.u32(1).u32(1).u32(200).u8(6).tag("second");
    BankBuilder bank;
    bank.chunk("BKHD", bank_header_v135(1)).chunk("STID", mappings);

    const auto root = parse(bank);
    CHECK(root->error_count() == 0);
    CHECK(root->skip_count() == 0);
    CHECK(root->strings() == std::vector<std::string>{"first", "second"});
}

TEST_CASE("accepts an empty string mapping chunk") {
    BankBuilder bank;
    bank.chunk("BKHD", bank_header_v135(1)).chunk("STID", BankBuilder{});

    const auto root = parse(bank);
    CHECK(root->error_count() == 0);
    CHECK(root->strings().empty());
}

TEST_CASE("rejects files that are not banks") {
    BankBuilder not_bank;
    not_bank.tag("RIFF").u32(4).u32(0);
    CHECK_THROWS_AS(parse(not_bank), VersionError);

    BankBuilder unknown_chunk;
    unknown_chunk.chunk("BKHD", bank_header_v135(1)).chunk("ZZZZ", BankBuilder{});
    CHECK_THROWS_AS(parse(unknown_chunk), VersionError);
}

TEST_CASE("rejects truncated banks") {
    BankBuilder bank;
    bank.tag("BKHD").u32(20).u32(135);
    CHECK_THROWS_AS(parse(bank), ReaderError);
}

TEST_CASE("xml dump matches wwiser format") {
    BankBuilder bank;
    bank.chunk("BKHD", bank_header_v135(456382354));
    const auto root = parse(bank);

    std::ostringstream out;
    const Root* banks[] = {root.get()};
    write_xml(banks, out);
    const std::string xml = out.str();

    CHECK(xml.starts_with("<root filename=\"test.bnk\" path=\"\" version=\"135\">\n\t<object name=\"BankHeader\">\n"));
    CHECK(xml.find("\t\t<field type=\"4cc\" name=\"dwTag\" value=\"b&apos;BKHD&apos;\" "
                   "valuefmt=\"b&apos;BKHD&apos; [Bank Header]\"/>\n") != std::string::npos);
    CHECK(xml.find("<field type=\"bit16\" name=\"bDeviceAllocated\" value=\"0\" valuefmt=\"0\"/>") !=
          std::string::npos);
}

TEST_CASE("parses Wwise 2026.1 v176 DIDX, MusicTrack, and 40-byte Meter") {
    CHECK(is_known_bank_version(176));

    BankBuilder header;
    header.u32(176).u32(1).u32(0).u32(16).u32(0).u32(30).zeros(16);

    BankBuilder didx;
    didx.u32(5005).u32(0).u32(4).u32(0);

    BankBuilder data;
    data.tag("RIFF");

    const auto f32_bits = [](float v) { return std::bit_cast<std::uint32_t>(v); };
    BankBuilder meter;
    meter.u8(1).u8(0).u32(0).u8(0).u8(0);  // mode, scope, mixdownCfg, applyDownstream, infiniteHold
    meter.u32(f32_bits(1.5f));             // fInputGain
    meter.u32(777);                        // uGameParamID
    meter.u32(f32_bits(0.1f)).u32(f32_bits(0.2f)).u32(f32_bits(0.3f));
    meter.u32(f32_bits(-48.0f)).u32(f32_bits(6.0f)).u32(f32_bits(-3.0f));
    REQUIRE(meter.data().size() == 40);

    BankBuilder fx;
    fx.u32(9001);       // ulID
    fx.u32(0x00810003); // Wwise Meter
    fx.u32(static_cast<std::uint32_t>(meter.data().size()));
    for (const std::uint8_t b : meter.data()) {
        fx.u8(b);
    }
    fx.u8(0).u16(0).u8(0).u8(0).u16(0);  // media, rtpc, state chunk, propertyValues

    BankBuilder track;
    track.u32(9002);           // ulID
    track.u32(0);              // numSources
    track.u8(0);               // uFlags (v153+)
    track.u32(0);              // numPlaylistItem
    track.u32(0);              // numClipAutomationItem
    // NodeBaseParams (v146+)
    track.u8(0).u8(0);                     // fx
    track.u8(0).u8(0);                     // metadata
    track.u32(0).u32(0);                   // OverrideBusId, DirectParentID
    track.u8(0);                           // byBitVector
    track.u8(0).u8(0);                     // NodeInitialParams
    track.u8(0);                           // PositioningParams
    track.u8(0).u32(0);                    // AuxParams, reflectionsAuxBus
    track.u8(0).u8(0).u16(0).u8(0).u8(0);  // AdvSettingsParams
    track.u8(0).u8(0);                     // StateChunk
    track.u16(0);                          // InitialRTPC
    track.u8(0);                           // eTrackType (normal, no iLookAheadTime in v176)

    BankBuilder hirc;
    hirc.u32(2);
    hirc.u8(0x11).u32(static_cast<std::uint32_t>(fx.data().size()));
    for (const std::uint8_t b : fx.data()) {
        hirc.u8(b);
    }
    hirc.u8(0x0B).u32(static_cast<std::uint32_t>(track.data().size()));
    for (const std::uint8_t b : track.data()) {
        hirc.u8(b);
    }

    BankBuilder bank;
    bank.chunk("BKHD", header).chunk("DIDX", didx).chunk("DATA", data).chunk("HIRC", hirc);

    const auto root = parse(bank);
    CHECK(root->version() == 176);
    CHECK(root->error_count() == 0);
    CHECK(root->skip_count() == 0);

    const Object& index = object_of(*root, "MediaIndex");
    const Node& entries = child_of(index, NodeKind::List, "pLoadedMedia");
    REQUIRE(entries.children().size() == 1);
    const Object& entry = child_object(entries, 0);
    CHECK(field_of(entry, "id").int_value() == 5005);
    CHECK(field_of(entry, "uSize").int_value() == 4);
    CHECK(field_of(entry, "uPadding").int_value() == 0);

    const auto items = hirc_items(*root);
    REQUIRE(items.size() == 2);
    const Object& meter_params = object_of(object_of(*items[0], "FxBaseInitialValues"), "AkMeterFXParams");
    CHECK(as_number(field_of(meter_params, "MeterParams.fInputGain").value()) == 1.5);
    CHECK(field_of(meter_params, "BallisticParams.uGameParamID").int_value() == 777);
    CHECK(as_number(field_of(meter_params, "BallisticParams.fGain").value()) == -3.0);

    const Object& track_init = object_of(*items[1], "MusicTrackInitialValues");
    CHECK(find_field(track_init, "iLookAheadTime") == nullptr);
}
