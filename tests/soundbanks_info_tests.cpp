#include "testdata_files.h"

#include <catch2/catch_test_macros.hpp>

#include <wwiser/errors.h>
#include <wwiser/fnv.h>
#include <wwiser/names.h>
#include <wwiser/parser.h>
#include <wwiser/soundbanks_info.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

using namespace wwiser;

namespace {

std::filesystem::path write_report(std::string_view name, std::string_view text) {
    const auto file = std::filesystem::temp_directory_path() / name;
    std::ofstream(file, std::ios::binary) << text;
    return file;
}

// Wwise 2021: a bank's own report, the events with their files inside.
constexpr std::string_view kJson = R"json({
 "SoundBanksInfo": {
  "Platform": "Windows",
  "RootPaths": {"ProjectRoot": "Q:\\Project\\"},
  "SoundBanks": [
   {
    "Id": "1099948715",
    "Language": "SFX",
    "ObjectPath": "\\SoundBanks\\Default Work Unit\\AB_Car",
    "ShortName": "AB_Car",
    "Path": "AB_Car.bnk",
    "IncludedEvents": [
     {
      "Id": "1660413049",
      "Name": "A_Car_Hands_SteerAngle",
      "DurationType": "OneShot",
      "DurationMin": "0.5",
      "DurationMax": "3.241125",
      "IncludedMemoryFiles": [
       {"Id": "82373984", "ShortName": "Car\\Rattle.wav", "Path": "SFX\\Rattle.wem"}
      ]
     },
     {"Name": "Play_\u00e9t\u00e9", "ReferencedStreamedFiles": true, "MaxAttenuation": 100.5}
    ],
    "GameParameters": [{"Id": "1", "Name": "Speed"}]
   },
   {"ShortName": "Russian\\vo", "Path": "Russian(RU)\\vo.bnk", "Language": "Russian(RU)"}
  ]
 }
})json";

constexpr std::string_view kXml = R"xml(<?xml version="1.0" encoding="utf-8"?>
<!-- a comment with <SoundBank Id="1"> inside -->
<SoundBanksInfo Platform="Windows" SchemaVersion="12">
	<SoundBanks>
		<SoundBank Id="1099948715" GUID="{418FE2AB}" Language="SFX" Hash="117554493">
			<ObjectPath>\SoundBanks\Default Work Unit\AB_Car</ObjectPath>
			<ShortName>AB_Car</ShortName>
			<Path>AB_Car.bnk</Path>
			<IncludedEvents>
				<Event Id="1660413049" Name="A_Car_Hands_SteerAngle" ObjectPath="\Events\Car" DurationType="Infinite">
					<IncludedMemoryFiles>
						<File Id="82373984" Language="SFX">
							<ShortName>Car\Rattle.wav</ShortName>
							<Path>SFX\Rattle.wem</Path>
						</File>
					</IncludedMemoryFiles>
				</Event>
				<Event Id="2" Name="Tom &amp; Jerry &gt; &#233;"/>
			</IncludedEvents>
		</SoundBank>
		<SoundBank Language="Russian(RU)">
			<ShortName>vo</ShortName>
			<Path>Russian(RU)\vo.bnk</Path>
		</SoundBank>
	</SoundBanks>
</SoundBanksInfo>
)xml";

// Wwise 2019: an event's SwitchContainers, a State group over a Switch group;
// the groups follow the events.
constexpr std::string_view kSwitchJson = R"json({"SoundBanksInfo": {"SoundBanks": [{
 "ShortName": "Radio", "Path": "Radio.bnk",
 "IncludedEvents": [{
  "Id": "697694240", "Name": "Play_Radio",
  "IncludedMemoryFiles": [{"Id": "5"}],
  "DefaultSwitchValue": "{A}",
  "SwitchContainers": [
   {"SwitchValue": "{A}", "DefaultSwitchValue": "{C}", "Children": [
     {"SwitchValue": "{C}", "Media": [{"Id": "1"}, {"Id": "2"}]},
     {"SwitchValue": "{D}", "Media": [{"Id": "3"}]}
   ]},
   {"SwitchValue": "{B}", "Media": [{"Id": "4"}]},
   {"SwitchValue": "{Z}", "Media": []}
  ]
 }],
 "StateGroups": [{"Id": "26", "Name": "Radio_State", "GUID": "{G1}", "States": [
   {"Id": "11", "Name": "On", "GUID": "{A}"}, {"Id": "12", "Name": "Off", "GUID": "{B}"}]}],
 "SwitchGroups": [{"Id": "27", "Name": "Station", "GUID": "{G2}", "Switches": [
   {"Id": "21", "Name": "News", "GUID": "{C}"}, {"Id": "22", "Name": "Songs", "GUID": "{D}"}]}]
}]}})json";

constexpr std::string_view kSwitchXml = R"xml(<SoundBanksInfo>
	<SoundBanks>
		<SoundBank Id="1">
			<ShortName>Radio</ShortName>
			<Path>Radio.bnk</Path>
			<IncludedEvents>
				<Event Id="697694240" Name="Play_Radio">
					<IncludedMemoryFiles><File Id="5"/></IncludedMemoryFiles>
					<DefaultSwitchValue>{A}</DefaultSwitchValue>
					<SwitchContainers>
						<SwitchContainer SwitchValue="{A}">
							<DefaultSwitchValue>{C}</DefaultSwitchValue>
							<Children>
								<SwitchContainer SwitchValue="{C}">
									<Media><File Id="1"/><File Id="2"/></Media>
								</SwitchContainer>
								<SwitchContainer SwitchValue="{D}">
									<Media><File Id="3"/></Media>
								</SwitchContainer>
							</Children>
						</SwitchContainer>
						<SwitchContainer SwitchValue="{B}">
							<Media><File Id="4"/></Media>
						</SwitchContainer>
						<SwitchContainer SwitchValue="{Z}"/>
					</SwitchContainers>
				</Event>
				<Event Id="2" Name="Stop_Radio"/>
			</IncludedEvents>
			<StateGroups>
				<StateGroup Id="26" Name="Radio_State" GUID="{G1}">
					<States>
						<State Id="11" Name="On" GUID="{A}"/>
						<State Id="12" Name="Off" GUID="{B}"/>
					</States>
				</StateGroup>
			</StateGroups>
			<SwitchGroups>
				<SwitchGroup Id="27" Name="Station" GUID="{G2}">
					<Switches>
						<Switch Id="21" Name="News" GUID="{C}"/>
						<Switch Id="22" Name="Songs" GUID="{D}"/>
					</Switches>
				</SwitchGroup>
			</SwitchGroups>
		</SoundBank>
	</SoundBanks>
</SoundBanksInfo>
)xml";

void check_switches(const std::vector<InfoBank>& banks) {
    REQUIRE(banks.size() == 1);
    REQUIRE_FALSE(banks[0].events.empty());
    const InfoEvent& event = banks[0].events[0];
    CHECK(event.default_switch == "{A}");
    REQUIRE(event.switches.size() == 3);
    const InfoSwitchNode& on = event.switches[0];
    CHECK(on.is_default);
    REQUIRE(on.value);
    CHECK(on.value->id == 11);
    CHECK(on.value->name == "On");
    CHECK(on.value->group_id == 26);
    CHECK(on.value->group == "Radio_State");
    CHECK(on.value->state);
    CHECK(on.media.empty());
    REQUIRE(on.children.size() == 2);
    CHECK(on.children[0].is_default);
    REQUIRE(on.children[0].value);
    CHECK(on.children[0].value->name == "News");
    CHECK(on.children[0].value->group == "Station");
    CHECK_FALSE(on.children[0].value->state);
    CHECK(on.children[0].media == std::vector<std::uint32_t>{1, 2});
    CHECK_FALSE(on.children[1].is_default);
    CHECK(on.children[1].media == std::vector<std::uint32_t>{3});
    const InfoSwitchNode& off = event.switches[1];
    CHECK_FALSE(off.is_default);
    REQUIRE(off.value);
    CHECK(off.value->id == 12);
    CHECK(off.media == std::vector<std::uint32_t>{4});  // not the event's IncludedMemoryFiles
    CHECK_FALSE(event.switches[2].value);               // a GUID no group lists
    CHECK(event.switches[2].media.empty());
}

}  // namespace

TEST_CASE("SoundbanksInfo SwitchContainers: the .wem of each value, named by the groups") {
    const auto json = write_report("wwiser_info_switches.json", kSwitchJson);
    check_switches(read_info_banks(json));
    const auto xml = write_report("wwiser_info_switches.xml", kSwitchXml);
    const auto banks = read_info_banks(xml);
    check_switches(banks);
    REQUIRE(banks[0].events.size() == 2);
    CHECK(banks[0].events[1].switches.empty());
    for (const auto& file : {json, xml}) {
        std::filesystem::remove(file);
    }
}

TEST_CASE("SoundbanksInfo JSON lists the banks and their events") {
    const auto file = write_report("wwiser_info_banks.json", kJson);
    const auto banks = read_info_banks(file);
    REQUIRE(banks.size() == 2);
    CHECK(banks[0].id == 1099948715);
    CHECK(banks[0].name == "AB_Car");
    CHECK(banks[0].path == "AB_Car.bnk");
    CHECK(banks[0].language == "SFX");
    REQUIRE(banks[0].events.size() == 2);
    CHECK(banks[0].events[0].id == 1660413049);
    CHECK(banks[0].events[0].name == "A_Car_Hands_SteerAngle");
    REQUIRE(banks[0].events[0].duration);
    CHECK(banks[0].events[0].duration->type == InfoDurationType::OneShot);
    CHECK(banks[0].events[0].duration->min == 0.5);
    CHECK(banks[0].events[0].duration->max == 3.241125);
    CHECK(banks[0].events[1].name == "Play_\xC3\xA9t\xC3\xA9");
    CHECK(banks[0].events[1].id == fnv::hash(banks[0].events[1].name));  // no Id: from the name
    CHECK_FALSE(banks[0].events[1].duration);
    CHECK(banks[1].path == "Russian(RU)\\vo.bnk");
    CHECK(banks[1].id == fnv::hash("Russian\\vo"));
    CHECK(banks[1].events.empty());
    std::filesystem::remove(file);
}

TEST_CASE("SoundbanksInfo XML lists the same") {
    const auto file = write_report("wwiser_info_banks.xml", kXml);
    const auto banks = read_info_banks(file);
    REQUIRE(banks.size() == 2);
    CHECK(banks[0].id == 1099948715);
    CHECK(banks[0].name == "AB_Car");
    CHECK(banks[0].path == "AB_Car.bnk");
    REQUIRE(banks[0].events.size() == 2);
    CHECK(banks[0].events[0].id == 1660413049);
    REQUIRE(banks[0].events[0].duration);
    CHECK(banks[0].events[0].duration->type == InfoDurationType::Infinite);
    CHECK_FALSE(banks[0].events[0].duration->min);
    CHECK(banks[0].events[1].name == "Tom & Jerry > \xC3\xA9");
    CHECK(banks[1].name == "vo");
    CHECK(banks[1].language == "Russian(RU)");
    CHECK(banks[1].path == "Russian(RU)\\vo.bnk");
    std::filesystem::remove(file);
}

TEST_CASE("reports without a bank list give no banks") {
    const auto events_only =
        write_report("wwiser_info_events.json", R"({"SoundBanksInfo": {"Events": [{"Id": "1", "Name": "a"}]}})");
    CHECK(read_info_banks(events_only).empty());
    const auto broken = write_report("wwiser_info_broken.json", R"({"SoundBanksInfo": {"SoundBanks": [{"Id": )");
    CHECK_THROWS_AS(read_info_banks(broken), ReaderError);
    const auto old_xml =
        write_report("wwiser_info_old.xml", R"(<SoundBanksInfo><Event Id="1" Name="a"/></SoundBanksInfo>)");
    CHECK(read_info_banks(old_xml).empty());
    CHECK_THROWS_AS(read_info_banks(std::filesystem::temp_directory_path() / "wwiser_no_such_report.json"),
                    ReaderError);
    for (const auto& file : {events_only, broken, old_xml}) {
        std::filesystem::remove(file);
    }
}

TEST_CASE("a report the names read is read again from their text") {
    const auto file = write_report("wwiser_info_hook.json", kJson);
    Names names;
    std::filesystem::path seen_file;
    std::string seen_text;
    names.set_text_hook([&](const std::filesystem::path& read, std::string_view text) {
        seen_file = read;
        seen_text = text;
    });
    REQUIRE(names.load_soundbanks_json(file));
    CHECK(seen_file == file);
    CHECK(seen_text == kJson);
    CHECK_FALSE(names.load_soundbanks_json(file));  // read once: no second call

    const auto from_file = read_info_banks(file);
    const auto from_text = read_info_banks(file, seen_text);
    REQUIRE(from_text.size() == from_file.size());
    for (std::size_t i = 0; i < from_file.size(); ++i) {
        CHECK(from_text[i].id == from_file[i].id);
        CHECK(from_text[i].name == from_file[i].name);
        REQUIRE(from_text[i].events.size() == from_file[i].events.size());
        for (std::size_t k = 0; k < from_file[i].events.size(); ++k) {
            CHECK(from_text[i].events[k].id == from_file[i].events[k].id);
            CHECK(from_text[i].events[k].duration.has_value() == from_file[i].events[k].duration.has_value());
        }
    }
    CHECK_THROWS_AS(read_info_banks(file, R"({"SoundBanksInfo": {"SoundBanks": [{"Id": )"), ReaderError);
    std::filesystem::remove(file);
}

TEST_CASE("testdata SoundbanksInfo", "[testdata]") {
    const auto file = testdata_dir() / "wotb" / "SoundbanksInfo.json";
    if (!std::filesystem::exists(file)) {
        SKIP("no " << path_to_utf8(file));
    }
    const auto banks = read_info_banks(file);
    CHECK(banks.size() > 100);
    std::size_t events = 0;
    for (const auto& bank : banks) {
        CHECK_FALSE(bank.name.empty());
        CHECK(bank.path.ends_with(".bnk"));
        events += bank.events.size();
    }
    CHECK(events > 1000);
}
