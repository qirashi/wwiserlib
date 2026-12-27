#pragma once

#include <wwiser/log.h>
#include <wwiser/name_db.h>
#include <wwiser/node.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// Names of bank IDs from companion files.
//
// An ID is either the FNV hash of a name (events, game syncs, banks: a
// "hashname") or the hash of a GUID, whose name can be anything (a
// "guidname"). Names can't be told apart by their target, so each name is
// tested against its ID. Wwise also exports object paths and file paths,
// which are kept as hints and are never hashnames.

namespace wwiser {

// Everything known about one ID.
struct NameRow {
    std::int64_t id = 0;
    std::optional<std::string> hashname;  // its FNV hash is the id
    std::vector<std::string> hashnames;   // alternatives seen later
    std::optional<std::string> guidname;
    std::vector<std::string> guidnames;
    std::optional<std::string> path;     // file on disk, e.g. "SFX\\gun.wav"
    std::optional<std::string> objpath;  // object in the Wwise project, e.g. "\\Events\\Default Work Unit\\Play"
    bool extended = false;               // hashname uses the looser rules of buses and languages
};

// What to do when a name is added to an ID that already has a hashname.
enum class OnRepeat : std::uint8_t {
    NoCaps,      // keep the old caps; same name with other caps becomes a guidname
    UpdateCaps,  // take the new caps
    Ignore,      // keep the row as is
};

// Plugin class IDs are not object IDs or name hashes.
struct PluginInfo {
    std::uint32_t id = 0;
    std::string name;
    std::string dll;
};

// Which kind of companion report was loaded.
enum class ReportKind : std::uint8_t { SoundbanksInfo, BankReport, PluginInfo };

struct LoadedReport {
    ReportKind kind = ReportKind::SoundbanksInfo;
    std::filesystem::path file;
};

// Which companion files load_for_banks reads. The defaults read all of
// them; a big game's SoundbanksInfo is hundreds of MB.
struct CompanionFiles {
    // When both formats exist, get names from JSON and use XML to fill
    // missing object paths. JSON keeps escapes unless set_unescape_json.
    bool json_over_xml = false;
    // SoundbanksInfo of a folder is skipped when each bank of that folder
    // has a report of its own (<bank>.json, .xml or .txt).
    bool shared_only_when_needed = false;
};

// The report Wwise writes for one bank, next to it: <bank>.json, .xml or .txt.
bool has_bank_report(const std::filesystem::path& bank);

// A copy holds the same rows and remembers the files already loaded: names of
// more banks can be added to a copy while the original is in use.
class Names {
public:
    explicit Names(Logger logger = {});

    // Bank names, companion files next to each bank
    // (SoundbanksInfo.xml/.json, <bank>.xml/.json/.txt), strings stored in
    // banks, then wwnames.txt and Wwise_IDs.h from the bank folder and its
    // parent. `extra_lists` are more wwnames.txt files, e.g.
    // from the working and program folders. wwnames.db3 is loaded separately.
    // Files loaded before aren't read again.
    void load_for_banks(std::span<const Root* const> banks, std::span<const std::filesystem::path> extra_lists = {},
                        CompanionFiles companions = {});

    // Single companion files. Return false if the file doesn't exist or was
    // already loaded; read errors are logged.
    bool load_soundbanks_xml(const std::filesystem::path& file);   // SoundbanksInfo.xml, <bank>.xml
    bool load_soundbanks_json(const std::filesystem::path& file);  // SoundbanksInfo.json, <bank>.json
    bool load_plugin_info(const std::filesystem::path& file);
    const PluginInfo* plugin(std::uint32_t id) const;
    // Reads only the ObjectPath values of a companion XML report.
    bool load_soundbanks_xml_paths(const std::filesystem::path& file);
    std::string_view object_path(std::int64_t id) const;
    // WAV ShortName from JSON/XML reports, including any source folders.
    std::string_view source_wav(std::int64_t id, std::string_view language) const;
    // Whether any source WAV entry (including a conflict marker) exists for `id`.
    bool has_source_wav(std::int64_t id) const noexcept;
    // Adds a source WAV path without creating a NameRow. Existing entries are kept.
    bool add_source_wav(std::int64_t id, std::string_view wav, std::string_view language = {});
    // Companion reports successfully read (SoundbanksInfo, per-bank reports, PluginInfo).
    std::span<const LoadedReport> loaded_reports() const noexcept { return loaded_reports_; }
    bool load_bank_txt(const std::filesystem::path& file);         // <bank>.txt
    bool load_ids_header(const std::filesystem::path& file);       // Wwise_IDs.h
    bool load_list(const std::filesystem::path& file);             // wwnames.txt

    // wwnames.db3. Only one is used: returns false if one is already set or
    // the file doesn't exist; read errors are logged.
    bool load_database(const std::filesystem::path& file);
    void set_database(std::shared_ptr<const NameDb> database) noexcept { database_ = std::move(database); }
    const NameDb* database() const noexcept { return database_.get(); }

    // Adds a name. Without an id the name must be
    // hashable and its hash is used. Returns nullptr if nothing was added.
    const NameRow* add(std::optional<std::int64_t> id, std::string_view name, std::string_view objpath = {},
                       std::string_view path = {}, OnRepeat on_repeat = OnRepeat::NoCaps, bool extended_hash = false);

    // Row for a field value. IDs missing from the list
    // are looked up as a close hashname that differs in the last char, then
    // in wwnames.db3 (exact, then close); names found so are added, so
    // lookups change the list. HashType::None fields don't accept hashnames,
    // only rows that already exist.
    const NameRow* find(std::int64_t id, HashType type = HashType::Default);

    // Records that `value_id` belongs to `group_id` (a State or Switch group).
    void add_group_value(std::int64_t group_id, std::int64_t value_id, bool state);
    std::span<const std::int64_t> group_values(std::int64_t group_id, bool state) const noexcept;

    // Exact row, without fuzzy search.
    const NameRow* row(std::int64_t id) const;
    std::size_t size() const noexcept { return rows_.size(); }
    const std::unordered_map<std::int64_t, NameRow>& rows() const noexcept { return rows_; }

    // "#@no-fuzzy" in wwnames.txt; also settable directly.
    void set_fuzzy(bool enabled) noexcept { fuzzy_ = enabled; }
    // Strings of SoundbanksInfo.json as their text ("Car\\Gun.wav" becomes
    // "Car\Gun.wav"), as the .xml of the same report writes them. Off by
    // default (escapes kept); set it with CompanionFiles::json_over_xml.
    void set_unescape_json(bool enabled) noexcept { unescape_json_ = enabled; }

    // Called with the text of each name file read, after its names: the
    // caller can read the same report for more than names without reading
    // the file again (read_info_banks). A copy of Names keeps it.
    using TextHook = std::function<void(const std::filesystem::path& file, std::string_view text)>;
    void set_text_hook(TextHook hook) { text_hook_ = std::move(hook); }

private:
    using TextParser = void (Names::*)(std::string_view text);  // the whole file, line by line

    bool load_file(const std::filesystem::path& file, TextParser parser, bool paths_only = false,
                   std::optional<ReportKind> report_kind = std::nullopt);
    void record_source_wav(std::int64_t id, std::string_view language, std::string_view wav);
    void parse_xml(std::string_view text);
    void parse_json(std::string_view text);
    void parse_plugin_json(std::string_view text);
    void parse_plugin_xml(std::string_view text);
    void add_plugins(std::vector<PluginInfo> plugins);
    void parse_xml_paths(std::string_view text);
    void add_xml_path(std::string_view id, std::string_view name, std::string_view path);
    void parse_txt(std::string_view text);
    void parse_header(std::string_view text);
    void parse_list(std::string_view text);
    void parse_list_part(std::string part, std::unordered_set<std::string>& processed);
    void add_list_name(const std::string& name, std::unordered_set<std::string>& processed);
    void add_text_id(std::string_view id, std::string_view name, std::string_view objpath, std::string_view path,
                     bool extended_hash = false);
    void log(LogLevel level, std::string_view message) const;
    const NameRow* add_close_name(std::int64_t id, const std::string& close_name, bool extended_hash);

    Logger logger_;
    std::shared_ptr<const NameDb> database_;
    std::unordered_map<std::int64_t, NameRow> rows_;
    std::unordered_map<std::int64_t, std::vector<std::int64_t>> state_group_values_;
    std::unordered_map<std::int64_t, std::vector<std::int64_t>> switch_group_values_;
    std::unordered_map<std::uint32_t, PluginInfo> plugins_;
    std::unordered_map<std::int64_t, std::string> xml_paths_;
    std::unordered_map<std::int64_t, std::unordered_map<std::string, std::string>> source_wavs_;
    std::unordered_set<std::string> loaded_path_reports_;
    std::unordered_map<std::int64_t, std::int64_t> fuzzy_ids_;  // by id & 0xFFFFFF00, latest hashname
    std::unordered_set<std::string> loaded_files_;
    std::vector<LoadedReport> loaded_reports_;
    bool fuzzy_ = true;
    bool repeats_update_caps_ = false;  // "#@repeats-update-caps"
    bool unescape_json_ = false;
    TextHook text_hook_;
};

}  // namespace wwiser
