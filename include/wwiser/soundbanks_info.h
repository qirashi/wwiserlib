#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The banks a SoundbanksInfo report lists and the events of each, read as
// text: which bank of a game has an event, without parsing the banks. Both
// the shared SoundbanksInfo.json/.xml and a bank's own <bank>.json/.xml
// have this list (SoundBanks / IncludedEvents).
//
// Newer reports (Wwise 2019+) also give each event its SwitchContainers:
// the .wem it plays with each Switch or State value, nested when a value
// leads to another Switch. A value is named there by its GUID only; the
// StateGroups and SwitchGroups of the report give its id and name.

namespace wwiser {

// A Switch or State value of the report's StateGroups / SwitchGroups.
struct InfoGroupValue {
    std::uint32_t id = 0;
    std::string name;  // "Academy_Hospital"
    std::uint32_t group_id = 0;
    std::string group;  // "Special_Radio_Sound"
    bool state = false;
};

// One value of an event's SwitchContainers.
struct InfoSwitchNode {
    std::string guid;                     // SwitchValue: "{FFD3877A-D722-4272-9ECC-986295DB18D0}"
    std::optional<InfoGroupValue> value;  // none when the report doesn't list that GUID
    bool is_default = false;              // the DefaultSwitchValue of its level
    std::vector<std::uint32_t> media;     // the .wem ids played with it
    std::string default_child;            // DefaultSwitchValue of `children`
    std::vector<InfoSwitchNode> children;
};

// How long an event plays, as Wwise works it out from its sounds.
enum class InfoDurationType : std::uint8_t {
    OneShot,   // from min to max seconds (random variants differ)
    Infinite,  // loops until stopped
    Mixed,     // some paths loop, some end
    Unknown,
};

struct InfoDuration {
    InfoDurationType type = InfoDurationType::Unknown;
    std::optional<double> min;  // seconds; OneShot and Mixed
    std::optional<double> max;
};

struct InfoStreamedFile {
    std::uint32_t id = 0;
    std::string language;
};

struct InfoStreamedFiles {
    std::vector<InfoStreamedFile> files;
    // Some reports declare only whether an event uses external media.
    std::optional<bool> present;
};

struct InfoEvent {
    std::uint32_t id = 0;  // FNV-1 of the name when the report has no Id
    std::string name;
    std::string default_switch;            // DefaultSwitchValue of `switches`
    std::vector<InfoSwitchNode> switches;  // SwitchContainers
    std::optional<InfoDuration> duration;  // DurationType, DurationMin, DurationMax (Wwise 2015+)
    std::optional<InfoStreamedFiles> streamed;  // ReferencedStreamedFiles
};

struct InfoBank {
    std::uint32_t id = 0;  // 0 when the report has none
    std::string name;      // ShortName: "AB_Car"
    std::string path;      // Path, relative to the report's folder: "AB_Car.bnk", "Russian(RU)\\vo.bnk"
    std::string language;  // "SFX", "English(US)"
    std::vector<InfoEvent> events;
};

// The banks of a .json or .xml report (by its extension). Text that isn't
// such a report gives none. Throws ReaderError if the file can't be read or
// the JSON is broken.
std::vector<InfoBank> read_info_banks(const std::filesystem::path& file);
// The same from the text of that file, already read (Names::set_text_hook).
std::vector<InfoBank> read_info_banks(const std::filesystem::path& file, std::string_view text);

}  // namespace wwiser
