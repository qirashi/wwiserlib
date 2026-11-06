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
