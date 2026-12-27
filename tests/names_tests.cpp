#include "sample_banks.h"

#include <wwiser/fnv.h>
#include <wwiser/names.h>
#include <wwiser/parser.h>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace wwiser;

TEST_CASE("fnv hashes names like Wwise") {
    CHECK(fnv::hash("Init") == 1355168291u);
    CHECK(fnv::hash("Master Audio Bus") == 3803692087u);
    CHECK(fnv::hash("INIT") == fnv::hash_lower("init"));

    CHECK(fnv::is_hashable("play_thing_01"));
    CHECK_FALSE(fnv::is_hashable("01_thing"));
    CHECK_FALSE(fnv::is_hashable("master audio bus"));
    CHECK(fnv::is_hashable_extended("master audio bus"));
    CHECK(fnv::is_hashable_extended("english(us)"));
}

TEST_CASE("fnv finds a name that differs in the last char") {
    const auto id = fnv::hash("bgm_7");
    CHECK(fnv::unfuzzy(id, "bgm_0") == "bgm_7");
    CHECK(fnv::unfuzzy(fnv::hash("BGM_Z"), "BGM_A") == "BGM_Z");  // all caps stays caps
    CHECK_FALSE(fnv::unfuzzy(id, "other"));
}

TEST_CASE("names tell hashnames from guidnames") {
    Names names;
    const auto init = fnv::hash("Init");

    const NameRow* row = names.add(std::nullopt, "Init");
    REQUIRE(row);
    CHECK(row->id == init);
    CHECK(row->hashname == "Init");

    // same name again keeps the caps and, as in wwiser, becomes the guidname
    names.add(init, "init");
    CHECK(names.row(init)->hashname == "Init");
    CHECK(names.row(init)->guidname == "init");

    // any name for an id that isn't its hash is a guidname
    const NameRow* sound = names.add(12345, "Gun Shot 01", "\\Actor-Mixer\\Gun", "SFX\\gun.wav");
    REQUIRE(sound);
    CHECK_FALSE(sound->hashname);
    CHECK(sound->guidname == "Gun Shot 01");
    CHECK(sound->objpath == "\\Actor-Mixer\\Gun");
    CHECK(sound->path == "SFX\\gun.wav");

    CHECK_FALSE(names.add(std::nullopt, "not hashable!"));
    CHECK(names.add(std::nullopt, "Master Audio Bus", {}, {}, OnRepeat::NoCaps, true)->extended);
}

TEST_CASE("names lookup uses close hashnames") {
    Names names;
    names.add(std::nullopt, "bgm_0");
    const auto id = fnv::hash("bgm_5");

    CHECK_FALSE(names.find(id, HashType::None));  // no hashnames for "none" fields
    const NameRow* row = names.find(id);
    REQUIRE(row);
    CHECK(row->hashname == "bgm_5");
    CHECK(names.row(id) == row);  // added to the list

    names.set_fuzzy(false);
    CHECK_FALSE(names.find(fnv::hash("bgm_6")));
    CHECK_FALSE(names.find(0));
    CHECK_FALSE(names.find(-1));
}

namespace {

std::filesystem::path write_json(const std::string& file, const std::string& text) {
    const auto path = std::filesystem::temp_directory_path() / file;
    std::ofstream(path, std::ios::binary) << text;
    return path;
}

}  // namespace

TEST_CASE("SoundbanksInfo.json with the Id first") {
    const auto path = write_json("wwiser_names_id_first.json", R"({
  "SoundBanksInfo": {
    "SoundBanks": [
      {
        "Id": "1355168291",
        "Language": "SFX",
        "ShortName": "Init",
        "Path": "Init.bnk",
        "IncludedEvents": [
          {
            "Id": "2527907250",
            "Name": "Play_Thing",
            "ObjectPath": "\\Events\\Default Work Unit\\Play_Thing"
          }
        ]
      },
      {
        "Id": "12345",
        "Language": "SFX",
        "ShortName": "Gun Shot 01",
        "Path": "SFX\\gun.wem"
      }
    ]
  }
}
)");
    Names names;
    CHECK(names.load_soundbanks_json(path));
    CHECK(names.row(fnv::hash("Init"))->hashname == "Init");
    const NameRow* event = names.row(fnv::hash("Play_Thing"));
    REQUIRE(event);
    CHECK(event->hashname == "Play_Thing");
    CHECK(event->objpath == R"(\\Events\\Default Work Unit\\Play_Thing)");  // escapes kept, as in wwiser
    CHECK(names.row(12345)->guidname == "Gun Shot 01");
    CHECK(names.row(12345)->path == R"(SFX\\gun.wem)");
    std::filesystem::remove(path);
}

TEST_CASE("SoundbanksInfo.json with the names before the Id and events without one") {
    // As Tanks Blitz writes it: each bank must keep its own name, not the next one's.
    const auto path = write_json("wwiser_names_name_first.json", R"({
  "SoundBanksInfo": {
    "SoundBanks": [
      {
        "ShortName": "explosions",
        "Path": "explosions.bnk",
        "Language": "SFX",
        "Id": "753483701",
        "GameParameters": [
          {
            "Name": "RTPC_int_tank_explosion_600m"
          }
        ],
        "IncludedEvents": [
          {
            "Name": "hits_tank_death_detonation",
            "MaxAttenuation": "100.",
            "ReferencedStreamedFiles": true
          }
        ]
      },
      {"ShortName": "Gun Shot 01", "Path": "gun.wem", "Id": 12345}
    ]
  }
}
)");
    Names names;
    CHECK(names.load_soundbanks_json(path));
    const NameRow* bank = names.row(fnv::hash("explosions"));
    REQUIRE(bank);
    CHECK(bank->hashname == "explosions");
    CHECK_FALSE(bank->guidname);
    CHECK(bank->path == "explosions.bnk");
    CHECK(names.row(fnv::hash("RTPC_int_tank_explosion_600m"))->hashname == "RTPC_int_tank_explosion_600m");
    CHECK(names.row(fnv::hash("hits_tank_death_detonation"))->hashname == "hits_tank_death_detonation");
    CHECK(names.row(12345)->guidname == "Gun Shot 01");
    std::filesystem::remove(path);
}

TEST_CASE("hash name finder makes a name with the same hash") {
    fnv::HashNameFinder finder;
    for (const std::uint32_t id : {fnv::hash("play_gun_shot"), 1355168291u, 12345u}) {
        const auto name = finder.find(id);
        REQUIRE(name);
        CHECK(name->starts_with("id_"));
        CHECK(name->ends_with("_" + std::to_string(id)));
        CHECK(fnv::hash(*name) == id);
    }
}

TEST_CASE("a copy of the names keeps the rows and the files loaded") {
    const auto path = write_json("wwiser_names_copy.json", R"({"Name": "Play_Copied"})");
    Names names;
    CHECK(names.load_soundbanks_json(path));
    names.add(std::nullopt, "bgm_0");

    Names copy = names;
    CHECK_FALSE(copy.load_soundbanks_json(path));  // not read again
    CHECK(copy.row(fnv::hash("Play_Copied")));
    const NameRow* close = copy.find(fnv::hash("bgm_3"));  // close hashnames work in the copy
    REQUIRE(close);
    CHECK(close->hashname == "bgm_3");
    CHECK_FALSE(names.row(fnv::hash("bgm_3")));  // the original is left as it was
    std::filesystem::remove(path);
}

namespace {

// A folder with a bank, its own report and the shared SoundbanksInfo, each
// naming something else.
struct ReportFolder {
    std::filesystem::path folder = std::filesystem::temp_directory_path() / "wwiser_names_reports";
    std::unique_ptr<Root> bank;

    ReportFolder() {
        std::filesystem::remove_all(folder);
        std::filesystem::create_directories(folder);
        const auto write = [this](const char* file, const std::string& text) {
            std::ofstream(folder / file, std::ios::binary) << text;
        };
        write("SoundbanksInfo.json", R"({"Name": "Play_Shared_Json"})");
        write("SoundbanksInfo.xml",
              std::format("<Event Id=\"{}\" Name=\"Play_Shared_Xml\"/>\n", fnv::hash("Play_Shared_Xml")));
        write("a.json", R"({"Name": "Play_Own_Json"})");
        write("a.xml", std::format("<Event Id=\"{}\" Name=\"Play_Own_Xml\"/>\n", fnv::hash("Play_Own_Xml")));
        bank = parse_bank(event_to_media_bank().data(), "a.bnk", path_to_utf8(folder));
    }
    ~ReportFolder() { std::filesystem::remove_all(folder); }

    std::vector<std::string> names_found(CompanionFiles companions) const {
        Names names;
        const std::vector<const Root*> banks = {bank.get()};
        names.load_for_banks(banks, {}, companions);
        std::vector<std::string> found;
        for (const char* name : {"Play_Shared_Json", "Play_Shared_Xml", "Play_Own_Json", "Play_Own_Xml"}) {
            if (names.row(fnv::hash(name))) {
                found.emplace_back(name);
            }
        }
        return found;
    }
};

}  // namespace

TEST_CASE("companion files: all by default, JSON over XML, SoundbanksInfo only when needed") {
    const ReportFolder reports;
    CHECK(has_bank_report(reports.folder / "a.bnk"));
    CHECK_FALSE(has_bank_report(reports.folder / "b.bnk"));
    using Found = std::vector<std::string>;
    CHECK(reports.names_found({}) == Found{"Play_Shared_Json", "Play_Shared_Xml", "Play_Own_Json", "Play_Own_Xml"});
    CHECK(reports.names_found({.json_over_xml = true}) == Found{"Play_Shared_Json", "Play_Own_Json"});
    CHECK(reports.names_found({.shared_only_when_needed = true}) == Found{"Play_Own_Json", "Play_Own_Xml"});
    CHECK(reports.names_found({true, true}) == Found{"Play_Own_Json"});
}

TEST_CASE("PluginInfo companion files keep plugin IDs separate") {
    const ReportFolder reports;
    std::ofstream(reports.folder / "PluginInfo.json") << R"({
        "PluginInfo":{"Plugins":[
            {"Name":"Wwise Silence","ID":"6619138","DLL":"AkSilenceGenerator"},
            {"Id":123,"Name":"Custom"},
            {"ID":"123bad","Name":"Invalid"}
        ]}})";
    std::ofstream(reports.folder / "PluginInfo.xml") << R"(
        <PluginInfo><Plugins>
            <Plugin DLL="CustomDll" Name="Other" ID="123"/>
            <Plugin ID="456" Name="A &amp; B" DLL="AB"/>
        </Plugins></PluginInfo>)";
    Names names;
    names.add(123, "Object");
    const std::vector<const Root*> banks = {reports.bank.get()};
    names.load_for_banks(banks);
    REQUIRE(names.plugin(6619138));
    CHECK(names.plugin(6619138)->name == "Wwise Silence");
    CHECK(names.plugin(6619138)->dll == "AkSilenceGenerator");
    CHECK_FALSE(names.row(6619138));
    REQUIRE(names.plugin(123));
    CHECK(names.plugin(123)->name == "Custom");
    CHECK(names.plugin(123)->dll == "CustomDll");
    CHECK(names.row(123)->guidname == "Object");
    REQUIRE(names.plugin(456));
    CHECK(names.plugin(456)->name == "A & B");
    CHECK_FALSE(names.plugin(0));
    CHECK_FALSE(names.load_plugin_info(reports.folder / "PluginInfo.json"));
    Names preferred;
    preferred.load_for_banks(banks, {}, {.json_over_xml = true, .shared_only_when_needed = true});
    CHECK(preferred.plugin(6619138));
    CHECK(preferred.plugin(456));
    CHECK(Names(names).plugin(123)->dll == "CustomDll");
}

TEST_CASE("Companion XML reports supply only object paths missing from JSON") {
    const ReportFolder reports;
    std::ofstream(reports.folder / "SoundbanksInfo.json") << R"({"SoundBanksInfo":{"SoundBanks":[{"IncludedEvents":[
        {"Id":123,"Name":"Current"},
        {"Id":789,"Name":"Json","ObjectPath":"\\Events\\Json"}
    ]}]}})";
    std::ofstream(reports.folder / "SoundbanksInfo.xml") << R"(
        <SoundBanksInfo><SoundBanks><SoundBank Id="111"><ObjectPath>\SoundBanks\A &amp; B</ObjectPath><IncludedEvents>
            <Event Id="123" Name="Xml" ObjectPath="\Events\Xml Folder\Current"/>
            <Event Id="789" Name="Xml" ObjectPath="\Events\Xml"/>
        </IncludedEvents></SoundBank></SoundBanks></SoundBanksInfo>)";
    std::ofstream(reports.folder / "a.xml") << R"(
        <SoundBanksInfo><SoundBanks><SoundBank><IncludedEvents>
            <Event Id="456" ObjectPath="\Events\PerBank"/>
        </IncludedEvents></SoundBank></SoundBanks></SoundBanksInfo>)";
    Names names;
    names.set_unescape_json(true);
    const std::vector<const Root*> banks = {reports.bank.get()};
    names.load_for_banks(banks, {}, {.json_over_xml = true});
    CHECK_FALSE(names.load_soundbanks_xml_paths(reports.folder / "SoundbanksInfo.xml"));
    CHECK(names.object_path(123) == R"(\Events\Xml Folder\Current)");
    CHECK(names.object_path(456) == R"(\Events\PerBank)");
    CHECK(names.object_path(789) == R"(\Events\Json)");
    CHECK(names.object_path(111) == R"(\SoundBanks\A & B)");
    CHECK_FALSE(names.row(123)->path);
    CHECK(names.row(123)->guidname == "Current");
    CHECK_FALSE(names.row(456));
    Names copy(names);
    copy.add(123, "Current", R"(\Events\Current)");
    CHECK(copy.object_path(123) == R"(\Events\Current)");
    CHECK(names.object_path(123) == R"(\Events\Xml Folder\Current)");
}

TEST_CASE("SoundbanksInfo.json strings as text when asked") {
    const auto path =
        write_json("wwiser_names_unescape.json",
                   R"({"Id": "12345", "ShortName": "Car\\Gun \"A\" \u0436\ud83d\ude00.wav", "Path": "SFX\\gun.wem"})");
    Names escaped;
    CHECK(escaped.load_soundbanks_json(path));
    CHECK(escaped.row(12345)->guidname == R"(Car\\Gun \"A\" \u0436\ud83d\ude00.wav)");  // as in wwiser

    Names unescaped;
    unescaped.set_unescape_json(true);
    CHECK(unescaped.load_soundbanks_json(path));
    CHECK(unescaped.row(12345)->guidname == "Car\\Gun \"A\" \xD0\xB6\xF0\x9F\x98\x80.wav");
    CHECK(unescaped.row(12345)->path == "SFX\\gun.wem");
    std::filesystem::remove(path);
}

TEST_CASE("JSON reports retain WAV ShortName by media and language") {
    const ReportFolder reports;
    const auto json = reports.folder / "SoundbanksInfo.json";
    std::ofstream(json) << R"json({"Files":[
        {"Id":1,"ShortName":"voices\\line.wav","Language":"English(US)","Path":"English(US)/cached.wem"},
        {"Id":1,"ShortName":"voix/ligne.wav","Language":"French(Canada)"},
        {"Id":1,"ShortName":"voices/line.wav","Language":"English(US)"},
        {"Id":2,"ShortName":"fx\\hit.wav","Name":"Different Name"},
        {"Id":3,"Name":"ignored.wav","Path":"not-a-short-name.wav"},
        {"Id":4,"ShortName":"first.wav","Language":"SFX"},
        {"Id":4,"ShortName":"second.wav","Language":"SFX"}
    ]})json";
    Names names;
    REQUIRE(names.load_soundbanks_json(json));
    CHECK(names.source_wav(1, "english(us)") == R"(voices\line.wav)");
    CHECK(names.source_wav(1, "French(Canada)") == R"(voix\ligne.wav)");
    CHECK(names.source_wav(1, "SFX").empty());
    CHECK(names.source_wav(2, "SFX") == R"(fx\hit.wav)");
    CHECK(names.source_wav(3, "SFX").empty());
    CHECK(names.source_wav(4, "SFX").empty());
}

TEST_CASE("add_source_wav keeps media paths separate from NameRow and respects conflicts") {
    Names names;
    CHECK_FALSE(names.add_source_wav(0, "bad.wav"));
    CHECK_FALSE(names.add_source_wav(-1, "bad.wav"));
    CHECK_FALSE(names.add_source_wav(UINT32_MAX, "bad.wav"));
    CHECK_FALSE(names.add_source_wav(42, "bad.wem"));
    CHECK_FALSE(names.has_source_wav(42));

    CHECK(names.add_source_wav(42, "dir/gun.wav"));
    CHECK_FALSE(names.add_source_wav(42, "dir/other.wav"));
    CHECK(names.has_source_wav(42));
    CHECK_FALSE(names.row(42));
    CHECK(names.source_wav(42, "SFX") == R"(dir\gun.wav)");
    CHECK(names.source_wav(42, "Russian") == R"(dir\gun.wav)");
    CHECK(names.source_wav(42, "") == R"(dir\gun.wav)");

    // Explicit language overrides neutral; conflict marker blocks fallback.
    const ReportFolder reports;
    const auto json = reports.folder / "conflict.json";
    std::ofstream(json) << R"json({"Files":[
        {"Id":10,"ShortName":"first.wav","Language":"SFX"},
        {"Id":10,"ShortName":"second.wav","Language":"SFX"},
        {"Id":11,"ShortName":"shared/line.wav","Language":"English(US)"},
        {"Id":11,"ShortName":"shared\\line.wav","Language":"French(Canada)"},
        {"Id":12,"ShortName":"en/line.wav","Language":"English(US)"},
        {"Id":12,"ShortName":"fr/line.wav","Language":"French(Canada)"},
        {"Id":13,"ShortName":"lang_specific.wav","Language":"English(US)"}
    ]})json";
    REQUIRE(names.load_soundbanks_json(json));
    CHECK(names.add_source_wav(10, "fallback.wav"));
    CHECK(names.has_source_wav(10));
    CHECK(names.source_wav(10, "SFX").empty());
    CHECK(names.source_wav(10, "Russian") == "fallback.wav");
    CHECK(names.source_wav(11, "") == R"(shared\line.wav)");
    CHECK(names.source_wav(12, "").empty());
    CHECK(names.add_source_wav(13, "neutral.wav"));
    CHECK(names.source_wav(13, "English(US)") == "lang_specific.wav");
    CHECK(names.source_wav(13, "Russian") == "neutral.wav");
    CHECK(names.source_wav(13, "") == "neutral.wav");
}

TEST_CASE("companion files record StateGroup and SwitchGroup values") {
    const auto tmp = std::filesystem::temp_directory_path() / "wwiser_group_values_test";
    std::filesystem::remove_all(tmp);
    std::filesystem::create_directories(tmp);
    const auto write = [&](const char* name, const std::string& content) {
        const auto file = tmp / name;
        std::ofstream(file, std::ios::binary) << content;
        return file;
    };
    const auto to_vec = [](std::span<const std::int64_t> values) {
        return std::vector<std::int64_t>(values.begin(), values.end());
    };
    using Ids = std::vector<std::int64_t>;

    // XML: StateGroups, SwitchGroups, self-closing empty group.
    const auto xml = write("SoundbanksInfo.xml", std::format(R"(
<SoundBanksInfo>
  <SoundBanks>
    <SoundBank Id="1">
      <StateGroups>
        <StateGroup Id="{}" Name="SG_Flag" ObjectPath="\States\Default Work Unit\SG_Flag">
          <States>
            <State Id="{}" Name="None"/>
            <State Id="{}" Name="SG_Flag_off"/>
            <State Id="{}" Name="SG_Flag_on"/>
          </States>
        </StateGroup>
        <StateGroup Id="{}" Name="SG_Empty"/>
      </StateGroups>
      <SwitchGroups>
        <SwitchGroup Id="{}" Name="SW_Mode">
          <Switches>
            <Switch Id="{}" Name="SW_Mode_A"/>
            <Switch Id="{}" Name="SW_Mode_B"/>
          </Switches>
        </SwitchGroup>
      </SwitchGroups>
    </SoundBank>
  </SoundBanks>
</SoundBanksInfo>
)",
        fnv::hash("SG_Flag"), fnv::hash("None"), fnv::hash("SG_Flag_off"), fnv::hash("SG_Flag_on"),
        fnv::hash("SG_Empty"), fnv::hash("SW_Mode"), fnv::hash("SW_Mode_A"), fnv::hash("SW_Mode_B")));
    Names xml_names;
    REQUIRE(xml_names.load_soundbanks_xml(xml));
    CHECK(to_vec(xml_names.group_values(fnv::hash("SG_Flag"), true)) ==
          Ids{fnv::hash("None"), fnv::hash("SG_Flag_off"), fnv::hash("SG_Flag_on")});
    CHECK(xml_names.group_values(fnv::hash("SG_Empty"), true).empty());
    CHECK(to_vec(xml_names.group_values(fnv::hash("SW_Mode"), false)) ==
          Ids{fnv::hash("SW_Mode_A"), fnv::hash("SW_Mode_B")});
    CHECK(xml_names.group_values(fnv::hash("SG_Flag"), false).empty());

    // JSON: children before Id/Name, missing Id fallback.
    const auto json = write("SoundbanksInfo.json", R"({
  "SoundBanksInfo": {
    "SoundBanks": [{
      "StateGroups": [{
        "States": [
          {"Name": "None"},
          {"Name": "SG_Json_off"},
          {"Name": "SG_Json_on"}
        ],
        "Name": "SG_Json"
      }],
      "SwitchGroups": [{
        "Switches": [
          {"Id": "10", "Name": "bad_hash"},
          {"Name": "SW_Json_1"}
        ],
        "Name": "SW_Json"
      }]
    }]
  }
})");
    Names json_names;
    REQUIRE(json_names.load_soundbanks_json(json));
    CHECK(to_vec(json_names.group_values(fnv::hash("SG_Json"), true)) ==
          Ids{fnv::hash("None"), fnv::hash("SG_Json_off"), fnv::hash("SG_Json_on")});
    CHECK(to_vec(json_names.group_values(fnv::hash("SW_Json"), false)) == Ids{fnv::hash("SW_Json_1")});

    // <bank>.txt: State/Switch sections use ObjectPath parent; State Group/Switch Group do not.
    const auto txt = write("Init.txt", std::format(
        "State Group\tID\tName\tWwise Object Path\n"
        "\t{}\tSG_Txt\t\\States\\Default Work Unit\\SG_Txt\n"
        "State\tID\tName\tWwise Object Path\n"
        "\t{}\tSG_Txt_off\t\\States\\Default Work Unit\\SG_Txt\\SG_Txt_off\n"
        "\t{}\tSG_Txt_on\t\\States\\Default Work Unit\\SG_Txt\\SG_Txt_on\n"
        "Switch\tID\tName\tWwise Object Path\n"
        "\t{}\tSW_Txt_A\t\\Switches\\Default Work Unit\\SW_Txt\\SW_Txt_A\n",
        fnv::hash("SG_Txt"), fnv::hash("SG_Txt_off"), fnv::hash("SG_Txt_on"), fnv::hash("SW_Txt_A")));
    Names txt_names;
    REQUIRE(txt_names.load_bank_txt(txt));
    CHECK(to_vec(txt_names.group_values(fnv::hash("SG_Txt"), true)) ==
          Ids{fnv::hash("SG_Txt_off"), fnv::hash("SG_Txt_on")});
    CHECK(to_vec(txt_names.group_values(fnv::hash("SW_Txt"), false)) == Ids{fnv::hash("SW_Txt_A")});

    // Wwise_IDs.h: both Allman and single-line braces, comments ignored.
    const auto header = write("Wwise_IDs.h", std::format(R"(
namespace AK
{{
    namespace STATES
    {{
        namespace SG_Hdr
        {{
            static const AkUniqueID GROUP = {}U;
            namespace STATE
            {{
                static const AkUniqueID NONE = {}U;
                static const AkUniqueID SG_HDR_OFF = {}U; // comment
                // static const AkUniqueID IGNORED = 999U;
                static const AkUniqueID SG_HDR_ON = {}U;
            }}
        }}
    }}
    namespace SWITCHES {{
        namespace SW_Hdr {{
            namespace SWITCH {{ static const AkUniqueID SW_HDR_ONE = {}U; }}
        }}
    }}
}}
)",
        fnv::hash("SG_Hdr"), fnv::hash("NONE"), fnv::hash("SG_HDR_OFF"), fnv::hash("SG_HDR_ON"),
        fnv::hash("SW_HDR_ONE")));
    Names hdr_names;
    REQUIRE(hdr_names.load_ids_header(header));
    CHECK(to_vec(hdr_names.group_values(fnv::hash("SG_Hdr"), true)) ==
          Ids{fnv::hash("NONE"), fnv::hash("SG_HDR_OFF"), fnv::hash("SG_HDR_ON")});
    CHECK(to_vec(hdr_names.group_values(fnv::hash("SW_Hdr"), false)) == Ids{fnv::hash("SW_HDR_ONE")});
    CHECK_FALSE(hdr_names.row(999));

    // Copy keeps group values.
    Names copied = xml_names;
    CHECK(to_vec(copied.group_values(fnv::hash("SG_Flag"), true)) ==
          Ids{fnv::hash("None"), fnv::hash("SG_Flag_off"), fnv::hash("SG_Flag_on")});
    CHECK(to_vec(copied.group_values(fnv::hash("SW_Mode"), false)) ==
          Ids{fnv::hash("SW_Mode_A"), fnv::hash("SW_Mode_B")});

    std::filesystem::remove_all(tmp);
}

TEST_CASE("XML reports retain WAV ShortName by media and language") {
    const ReportFolder reports;
    const auto xml = reports.folder / "SoundbanksInfo.xml";
    std::ofstream(xml, std::ios::binary) << std::format(R"xml(<?xml version="1.0" encoding="utf-8"?>
<SoundBanksInfo>
  <SoundBanks>
    <SoundBank Id="10" Language="SFX">
      <ShortName>test_bank</ShortName>
      <Media>
        <File Id="1" Language="English(US)">
          <ShortName>voices\line.wav</ShortName>
          <Path>English(US)/cached.wem</Path>
        </File>
        <File Id="1" Language="French(Canada)">
          <ShortName>voix/ligne.wav</ShortName>
        </File>
        <File Id="1" Language="English(US)">
          <ShortName>voices/line.wav</ShortName>
        </File>
        <File Id="2" Language="SFX">
          <ShortName>fx\hit.wav</ShortName>
        </File>
        <File Id="3" Language="SFX">
          <ShortName>not_a_wav</ShortName>
        </File>
        <File Id="4" Language="SFX">
          <ShortName>first.wav</ShortName>
        </File>
        <File Id="4" Language="SFX">
          <ShortName>second.wav</ShortName>
        </File>
      </Media>
      <Busses>
        <Bus Id="{}" Name="Master Audio Bus"/>
      </Busses>
    </SoundBank>
  </SoundBanks>
</SoundBanksInfo>
)xml",
        fnv::hash("Master Audio Bus"));
    Names names;
    REQUIRE(names.load_soundbanks_xml(xml));
    CHECK(names.source_wav(1, "english(us)") == R"(voices\line.wav)");
    CHECK(names.source_wav(1, "French(Canada)") == R"(voix\ligne.wav)");
    CHECK(names.source_wav(1, "SFX").empty());
    CHECK(names.source_wav(2, "SFX") == R"(fx\hit.wav)");
    CHECK(names.source_wav(3, "SFX").empty());
    CHECK(names.source_wav(4, "SFX").empty());
    const auto bus_id = fnv::hash("Master Audio Bus");
    REQUIRE(names.row(bus_id));
    CHECK(names.row(bus_id)->extended);
    CHECK(names.row(bus_id)->hashname == "Master Audio Bus");
    CHECK(names.row(10)->guidname == "test_bank");
}

TEST_CASE("Names records loaded SoundbanksInfo, bank reports and PluginInfo") {
    const ReportFolder reports;
    const auto sbi_json = reports.folder / "SoundbanksInfo.json";
    const auto sbi_xml = reports.folder / "SoundbanksInfo.xml";
    const auto bank_txt = reports.folder / "Test.txt";
    const auto plugin_xml = reports.folder / "PluginInfo.xml";
    const auto plugin_json = reports.folder / "PluginInfo.json";
    std::ofstream(sbi_json) << R"({"SoundBanksInfo":{}})";
    std::ofstream(sbi_xml) << "<SoundBanksInfo/>";
    std::ofstream(bank_txt) << "Event\tID\tName\n";
    std::ofstream(plugin_xml) << "<PluginInfo/>";
    std::ofstream(plugin_json) << R"({"PluginInfo":{"Plugins":[]}})";

    Names names;
    CHECK(names.loaded_reports().empty());
    CHECK_FALSE(names.load_soundbanks_xml(reports.folder / "Missing.xml"));
    CHECK(names.loaded_reports().empty());

    REQUIRE(names.load_soundbanks_json(sbi_json));
    REQUIRE(names.load_soundbanks_xml(sbi_xml));
    REQUIRE(names.load_bank_txt(bank_txt));
    REQUIRE(names.load_plugin_info(plugin_xml));
    REQUIRE(names.load_plugin_info(plugin_json));
    CHECK_FALSE(names.load_soundbanks_json(sbi_json));  // duplicate skipped

    const auto loaded = names.loaded_reports();
    REQUIRE(loaded.size() == 5);
    CHECK(loaded[0].kind == ReportKind::SoundbanksInfo);
    CHECK(loaded[0].file == sbi_json);
    CHECK(loaded[1].kind == ReportKind::SoundbanksInfo);
    CHECK(loaded[1].file == sbi_xml);
    CHECK(loaded[2].kind == ReportKind::BankReport);
    CHECK(loaded[2].file == bank_txt);
    CHECK(loaded[3].kind == ReportKind::PluginInfo);
    CHECK(loaded[3].file == plugin_xml);
    CHECK(loaded[4].kind == ReportKind::PluginInfo);
    CHECK(loaded[4].file == plugin_json);

    // Copy preserves loaded_reports.
    Names copied = names;
    CHECK(copied.loaded_reports().size() == 5);
}
