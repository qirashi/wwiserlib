#include <wwiser/errors.h>
#include <wwiser/fnv.h>
#include <wwiser/names.h>
#include <wwiser/parser.h>

#include "text.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <format>
#include <optional>
#include <regex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

// Companion files with names. Files are scanned line by line with regular
// expressions instead of being fully parsed: they
// can be huge and their schema changes between Wwise versions. JSON keeps
// track of its objects, as the order of their fields isn't fixed.

namespace wwiser {
namespace {

using std::regex;

// Python re.match: the pattern must match at the start of the line.
using Groups = std::match_results<std::string_view::const_iterator>;

bool match(const regex& pattern, std::string_view line, Groups& groups) {
    return std::regex_search(line.begin(), line.end(), groups, pattern, std::regex_constants::match_continuous);
}

std::string group(const Groups& groups, std::size_t index) {
    return groups[index].matched ? groups[index].str() : std::string();
}

std::int64_t parse_id(std::string_view text) {
    std::int64_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc() || end != text.data() + text.size()) {
        throw Error(std::format("invalid id {}", text));
    }
    return value;
}

std::int64_t resolve_sync_id(std::string_view id_text, std::string_view name) {
    if (!id_text.empty()) {
        std::int64_t value = 0;
        const auto [end, error] = std::from_chars(id_text.data(), id_text.data() + id_text.size(), value);
        if (error != std::errc() || end != id_text.data() + id_text.size() || value <= 0) {
            return 0;
        }
        if (!name.empty()) {
            const std::string low = detail::ascii_lower(name);
            if (!fnv::is_hashable(low) || fnv::hash_lower(low) != static_cast<std::uint32_t>(value)) {
                return 0;
            }
        }
        return value;
    }
    if (!name.empty()) {
        const std::string low = detail::ascii_lower(name);
        if (fnv::is_hashable(low)) {
            return fnv::hash_lower(low);
        }
    }
    return 0;
}

bool contains(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

// ------------------------------------------------------------------ SoundbanksInfo.xml

// Attribute value inside an XML opening tag on a single line, e.g. Id="12345".
std::string_view xml_attr(std::string_view line, std::string_view key) {
    std::size_t pos = line.find('<');
    if (pos == std::string_view::npos) {
        return {};
    }
    const std::size_t tag_end = line.find('>', pos);
    const std::string_view tag = tag_end == std::string_view::npos ? line.substr(pos) : line.substr(pos, tag_end - pos);
    std::size_t search = 0;
    while (search < tag.size()) {
        const auto found = tag.find(key, search);
        if (found == std::string_view::npos) {
            return {};
        }
        const std::size_t after_key = found + key.size();
        const bool word_start = found > 0 && (tag[found - 1] == ' ' || tag[found - 1] == '\t');
        if (word_start && after_key + 1 < tag.size() && tag[after_key] == '=' && tag[after_key + 1] == '"') {
            const std::size_t val_start = after_key + 2;
            const std::size_t val_end = tag.find('"', val_start);
            return val_end == std::string_view::npos ? std::string_view{} : tag.substr(val_start, val_end - val_start);
        }
        search = after_key;
    }
    return {};
}

// Text of a single-line XML element, e.g. <ShortName>a/b.wav</ShortName>.
std::string_view xml_element_text(std::string_view line, std::string_view tag) {
    const std::size_t open = line.find('<');
    if (open == std::string_view::npos) {
        return {};
    }
    const std::size_t start = line.find(tag, open + 1);
    if (start == std::string_view::npos || start != open + 1) {
        // Also allow nested or leading-space tags by searching "<tag".
        std::size_t pos = 0;
        std::size_t matched = std::string_view::npos;
        while ((pos = line.find('<', pos)) != std::string_view::npos) {
            const std::size_t name_start = pos + 1;
            if (line.substr(name_start).starts_with(tag)) {
                const std::size_t after = name_start + tag.size();
                if (after < line.size() && (line[after] == '>' || line[after] == ' ' || line[after] == '\t')) {
                    matched = pos;
                    break;
                }
            }
            ++pos;
        }
        if (matched == std::string_view::npos) {
            return {};
        }
        const std::size_t gt = line.find('>', matched + 1 + tag.size());
        if (gt == std::string_view::npos || (gt > 0 && line[gt - 1] == '/')) {
            return {};
        }
        const std::size_t close = line.find("</", gt + 1);
        if (close == std::string_view::npos || !line.substr(close + 2).starts_with(tag)) {
            return {};
        }
        const std::size_t val_start = gt + 1;
        return close > val_start ? line.substr(val_start, close - val_start) : std::string_view{};
    }
    const std::size_t after = start + tag.size();
    if (after >= line.size() || (line[after] != '>' && line[after] != ' ' && line[after] != '\t')) {
        return {};
    }
    const std::size_t gt = line.find('>', after);
    if (gt == std::string_view::npos || (gt > 0 && line[gt - 1] == '/')) {
        return {};
    }
    const std::size_t close = line.find("</", gt + 1);
    if (close == std::string_view::npos || !line.substr(close + 2).starts_with(tag)) {
        return {};
    }
    const std::size_t val_start = gt + 1;
    return close > val_start ? line.substr(val_start, close - val_start) : std::string_view{};
}

bool is_ascii_digits(std::string_view text) {
    return !text.empty() && std::ranges::all_of(text, [](unsigned char c) { return c >= '0' && c <= '9'; });
}

bool is_xml_ident(std::string_view text, bool bus_hash) {
    if (text.empty()) {
        return false;
    }
    for (unsigned char c : text) {
        const bool base = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        if (base) {
            continue;
        }
        if (bus_hash && (c == '(' || c == ')' || c == '-' || c == ' ' || c == ',')) {
            continue;
        }
        return false;
    }
    return true;
}

bool ends_with_wav(std::string_view text) {
    return text.size() > 4 && detail::iequals(text.substr(text.size() - 4), ".wav");
}

ReportKind soundbanks_report_kind(const std::filesystem::path& file) {
    const auto stem = detail::ascii_lower(path_to_utf8(file.stem()));
    return stem == "soundbanksinfo" ? ReportKind::SoundbanksInfo : ReportKind::BankReport;
}

// ------------------------------------------------------------------ SoundbanksInfo.json

// The fields of one JSON object ({...}) that name something. Views point
// into the file text; escaped strings are decoded only when needed.
enum class JsonArrayKind : std::uint8_t { Other, States, Switches, StateGroups, SwitchGroups };

struct JsonObject {
    std::string_view id, name, objpath, path;
    std::string_view wav, language;
    JsonArrayKind array_kind = JsonArrayKind::Other;
    std::vector<std::int64_t> state_children;
    std::vector<std::int64_t> switch_children;

    void clear(JsonArrayKind kind) noexcept {
        id = {};
        name = {};
        objpath = {};
        path = {};
        wav = {};
        language = {};
        array_kind = kind;
        state_children.clear();
        switch_children.clear();
    }
};

// The JSON string whose opening quote is at text[pos], as written (escapes
// are kept: "\\Events\\Thing"); pos ends after its closing quote, or at the
// end of the line/text if it isn't closed (cut files).
std::string_view json_string(std::string_view text, std::size_t& pos) {
    const std::size_t start = ++pos;
    while (pos < text.size()) {
        const char c = text[pos];
        if (c == '"') {
            const auto out = text.substr(start, pos - start);
            ++pos;  // closing quote
            return out;
        }
        if (c == '\n' || c == '\r') {
            return text.substr(start, pos - start);
        }
        pos += (c == '\\' && pos + 1 < text.size() && text[pos + 1] != '\n' && text[pos + 1] != '\r') ? 2 : 1;
    }
    return text.substr(start, pos - start);
}

JsonArrayKind json_array_kind(std::string_view key) noexcept {
    if (key == "States") {
        return JsonArrayKind::States;
    }
    if (key == "Switches") {
        return JsonArrayKind::Switches;
    }
    if (key == "StateGroups") {
        return JsonArrayKind::StateGroups;
    }
    if (key == "SwitchGroups") {
        return JsonArrayKind::SwitchGroups;
    }
    return JsonArrayKind::Other;
}

void set_json_field(JsonObject& object, std::string_view key, std::string_view value) {
    if (key == "Id") {
        object.id = value;
    } else if (key == "Name" || key == "ShortName") {  // a ShortName becomes a guidname when it doesn't hash
        if (key == "ShortName" && ends_with_wav(value)) {
            object.wav = value;
        }
        object.name = value;
    } else if (key == "ObjectPath") {
        object.objpath = value;
    } else if (key == "Path") {
        object.path = value;
    } else if (key == "Language") {
        object.language = value;
    }
}

// Reads JSON in a single pass and hands over each object when it closes, inner
// objects first. Only string_view slices of kept fields are stored until close,
// avoiding millions of allocations on large SoundbanksInfo.json files.
class JsonObjects {
public:
    explicit JsonObjects(bool unescape) : unescape_(unescape) {
        open_.reserve(16);
        frames_.reserve(16);
    }

    template <class OnObject>
    void feed(std::string_view text, OnObject&& on_object) {
        std::size_t pos = 0;
        while (pos < text.size()) {
            const char c = text[pos];
            if (c == '{') {
                const JsonArrayKind array_kind =
                    (!frames_.empty() && frames_.back().is_array) ? frames_.back().kind : JsonArrayKind::Other;
                if (depth_ == open_.size()) {
                    open_.emplace_back();
                }
                open_[depth_++].clear(array_kind);
                frames_.push_back({false, JsonArrayKind::Other});
                key_ = {};
                ++pos;
            } else if (c == '}') {
                if (!frames_.empty() && !frames_.back().is_array) {
                    frames_.pop_back();
                }
                close(on_object);
                ++pos;
            } else if (c == '[') {
                frames_.push_back({true, json_array_kind(key_)});
                key_ = {};
                ++pos;
            } else if (c == ']') {
                if (!frames_.empty() && frames_.back().is_array) {
                    frames_.pop_back();
                }
                key_ = {};
                ++pos;
            } else if (c == '"') {
                read_string(text, pos);
            } else if (c == '-' || (c >= '0' && c <= '9')) {
                read_number(text, pos);
            } else {
                if (c == ',') {
                    key_ = {};
                }
                ++pos;
            }
        }
    }

    // Objects left open at the end of a cut file.
    template <class OnObject>
    void finish(OnObject&& on_object) {
        while (depth_ > 0) {
            close(on_object);
        }
    }

private:
    template <class OnObject>
    void close(OnObject& on_object) {
        key_ = {};
        if (depth_ == 0) {
            return;
        }
        JsonObject& object = open_[--depth_];
        if (depth_ > 0 && (object.array_kind == JsonArrayKind::States || object.array_kind == JsonArrayKind::Switches)) {
            std::string_view name_view = object.name;
            std::string name_buf;
            if (unescape_ && name_view.find('\\') != std::string_view::npos) {
                name_buf = detail::json_unescape(name_view);
                name_view = name_buf;
            }
            if (const std::int64_t child_id = resolve_sync_id(object.id, name_view); child_id > 0) {
                JsonObject& parent = open_[depth_ - 1];
                auto& target = object.array_kind == JsonArrayKind::States ? parent.state_children : parent.switch_children;
                target.push_back(child_id);
            }
        }
        on_object(object);
    }

    void read_string(std::string_view text, std::size_t& pos) {
        const std::string_view value = json_string(text, pos);
        while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\t')) {
            ++pos;
        }
        if (pos < text.size() && text[pos] == ':') {
            key_ = value;
            ++pos;
            return;
        }
        if (depth_ > 0 && !key_.empty()) {
            set_json_field(open_[depth_ - 1], key_, value);
        }
        key_ = {};
    }

    void read_number(std::string_view text, std::size_t& pos) {
        const std::size_t start = pos;
        while (pos < text.size() && text[pos] != ',' && text[pos] != '}' && text[pos] != ']' && text[pos] != ' ' &&
               text[pos] != '\t' && text[pos] != '\r' && text[pos] != '\n') {
            ++pos;
        }
        if (key_ == "Id" && depth_ > 0) {
            open_[depth_ - 1].id = text.substr(start, pos - start);
        }
        key_ = {};
    }

    struct ContainerFrame {
        bool is_array = false;
        JsonArrayKind kind = JsonArrayKind::Other;
    };

    std::vector<JsonObject> open_;
    std::size_t depth_ = 0;
    std::vector<ContainerFrame> frames_;
    std::string_view key_;
    bool unescape_ = false;
};

// ------------------------------------------------------------------ others

// "	1234155799	Play_Thing			\Default Work Unit\Play_Thing	"
const regex& txt_entry() {
    static const regex pattern("^\t([0-9]+)\t([^\t]+)[\t ]*([^\t]*)[\t ]*([^\t]*)");
    return pattern;
}
// "static const AkUniqueID THING = 12345U;"
const regex& header_constant() {
    static const regex pattern(R"re(^.+ AkUniqueID ([a-zA-Z_][a-zA-Z0-9_]*) = ([0-9]+).*)re");
    return pattern;
}
// "namespace THING" (indented or at column 0)
const regex& header_namespace() {
    static const regex pattern(R"re(^\s*namespace\s+([a-zA-Z_][a-zA-Z0-9_]*))re");
    return pattern;
}
// "name(thing) = id" (e.g. "8bit", "English(US)", "3D-Submix_Bus")
const regex& list_name_id() {
    static const regex pattern(R"re(^[\t]*([a-zA-Z_0-9][a-zA-Z0-9_()\- ]*)( = )([0-9]+)[ ]*$)re");
    return pattern;
}

// Characters that can't be part of a hashname; list lines are split at them.
constexpr std::u32string_view kListSeparators = U"\t\n\r .<>,;:{}[]()'\"$&/=!\\#@+^`´¨?|~";

bool is_txt_objpath(std::string_view info) {
    return info.starts_with('\\') || info.starts_with("//");
}

bool is_txt_path(std::string_view info) {
    return info.size() > 2 && info[1] == ':' && info[2] == '\\';
}

// Formats "bgm_%02d"-style names like Python's % operator.
std::string format_counter(const std::string& name, std::size_t pos, std::size_t spec_size, char conversion,
                           std::size_t width, int value) {
    std::string number = conversion == 'x'   ? std::format("{:x}", value)
                         : conversion == 'X' ? std::format("{:X}", value)
                                             : std::format("{}", value);
    if (number.size() < width) {
        number.insert(0, width - number.size(), '0');
    }
    return name.substr(0, pos) + number + name.substr(pos + spec_size);
}

std::filesystem::path sibling(const std::filesystem::path& bank, std::string_view extension) {
    auto file = bank;
    return file.replace_extension(utf8_to_path(extension));
}

// The same file under any spelling of its path.
std::string file_key(const std::filesystem::path& file) {
    std::error_code error;
    auto real = std::filesystem::weakly_canonical(file, error);
    if (error) {
        real = std::filesystem::absolute(file);
    }
    return path_to_utf8(real);
}

bool is_file(const std::filesystem::path& file) {
    std::error_code error;
    return std::filesystem::is_regular_file(file, error);
}

std::string entry_key(std::string name) {
#ifdef _WIN32
    return detail::ascii_lower(name);
#else
    return name;
#endif
}

// Companion filenames (.json/.xml/.txt/.h) of each directory, scanned once so
// big Unreal games don't pay hundreds of thousands of is_file() syscalls.
class FolderFiles {
public:
    bool contains(const std::filesystem::path& folder, std::string_view filename) {
        return files_in(folder).contains(entry_key(std::string(filename)));
    }

    bool contains(const std::filesystem::path& file) {
        return contains(file.parent_path(), path_to_utf8(file.filename()));
    }

    bool has_bank_report(const std::filesystem::path& bank) {
        const auto folder = bank.parent_path();
        const auto stem = path_to_utf8(bank.stem());
        const auto& files = files_in(folder);
        return files.contains(entry_key(stem + ".json")) || files.contains(entry_key(stem + ".xml")) ||
               files.contains(entry_key(stem + ".txt"));
    }

private:
    const std::unordered_set<std::string>& files_in(const std::filesystem::path& folder) {
        const std::string key = path_to_utf8(folder);
        auto [it, inserted] = folders_.try_emplace(key);
        if (inserted) {
            const auto target = folder.empty() ? std::filesystem::path(".") : folder;
            std::error_code error;
            for (std::filesystem::directory_iterator dir(target, std::filesystem::directory_options::skip_permission_denied,
                                                         error),
                 end;
                 !error && dir != end; dir.increment(error)) {
                std::error_code entry_error;
                if (!dir->is_regular_file(entry_error)) {
                    continue;
                }
                const auto name = path_to_utf8(dir->path().filename());
                const auto ext = detail::ascii_lower(path_to_utf8(dir->path().extension()));
                if (ext == ".json" || ext == ".xml" || ext == ".txt" || ext == ".h") {
                    it->second.insert(entry_key(name));
                }
            }
        }
        return it->second;
    }

    std::unordered_map<std::string, std::unordered_set<std::string>> folders_;
};

// An .xml report is read unless its .json is there and preferred.
bool wants_xml(const std::filesystem::path& xml, const CompanionFiles& companions, FolderFiles& files) {
    return !companions.json_over_xml || !files.contains(sibling(xml, ".json"));
}

// Folders whose SoundbanksInfo is read: all of them, or only those with a
// bank that has no report of its own.
std::unordered_set<std::string> shared_info_folders(std::span<const std::filesystem::path> banks,
                                                    const CompanionFiles& companions, FolderFiles& files) {
    std::unordered_set<std::string> folders;
    for (const auto& bank : banks) {
        if (!companions.shared_only_when_needed || !files.has_bank_report(bank)) {
            folders.insert(path_to_utf8(bank.parent_path()));
        }
    }
    return folders;
}

// The folders of `files`, each once, in the order they first come.
std::vector<std::filesystem::path> unique_folders(std::span<const std::filesystem::path> files) {
    std::vector<std::filesystem::path> folders;
    std::unordered_set<std::string> seen;
    for (const auto& file : files) {
        if (seen.insert(path_to_utf8(file.parent_path())).second) {
            folders.push_back(file.parent_path());
        }
    }
    return folders;
}

}  // namespace

bool has_bank_report(const std::filesystem::path& bank) {
    return is_file(sibling(bank, ".json")) || is_file(sibling(bank, ".xml")) || is_file(sibling(bank, ".txt"));
}

// ------------------------------------------------------------------ loading

bool Names::load_file(const std::filesystem::path& file, TextParser parser, bool paths_only,
                      std::optional<ReportKind> report_kind) {
    // A missing file costs one check: the folder of a big
    // game holds tens of thousands of banks without companion files.
    if (!is_file(file)) {
        return false;
    }
    const std::string key = file_key(file);
    auto& loaded = paths_only ? loaded_path_reports_ : loaded_files_;
    if (loaded.contains(key)) {
        return false;
    }
    log(LogLevel::Info, "names: loading " + path_to_utf8(file));

    try {
        if (const auto text = detail::read_text(file)) {
            (this->*parser)(*text);
            if (!paths_only && report_kind) {
                loaded_reports_.push_back({*report_kind, file});
            }
            if (text_hook_ && !paths_only) {
                text_hook_(file, *text);
            }
        } else {
            log(LogLevel::Info, "names: error reading file " + path_to_utf8(file));
        }
    } catch (const std::exception& e) {
        log(LogLevel::Error, std::format("names: error reading name file {}: {}", path_to_utf8(file), e.what()));
    }
    loaded.insert(key);  // even on error, to avoid re-reading a wrong file
    return true;
}

bool Names::load_soundbanks_xml(const std::filesystem::path& file) {
    return load_file(file, &Names::parse_xml, false, soundbanks_report_kind(file));
}

bool Names::load_soundbanks_json(const std::filesystem::path& file) {
    return load_file(file, &Names::parse_json, false, soundbanks_report_kind(file));
}

bool Names::load_plugin_info(const std::filesystem::path& file) {
    const auto extension = detail::ascii_lower(path_to_utf8(file.extension()));
    if (extension == ".xml") {
        return load_file(file, &Names::parse_plugin_xml, false, ReportKind::PluginInfo);
    }
    return extension == ".json" && load_file(file, &Names::parse_plugin_json, false, ReportKind::PluginInfo);
}

bool Names::load_soundbanks_xml_paths(const std::filesystem::path& file) {
    return load_file(file, &Names::parse_xml_paths, true);
}

void Names::add_xml_path(std::string_view id, std::string_view name, std::string_view path) {
    path = detail::trim(path);
    if (path.empty()) {
        return;
    }
    std::uint32_t key = 0;
    if (id.empty()) {
        const auto lower = detail::ascii_lower(name);
        if (fnv::is_hashable(lower)) {
            key = fnv::hash_lower(lower);
        }
    } else {
        const auto [end, error] = std::from_chars(id.data(), id.data() + id.size(), key);
        if (error != std::errc() || end != id.data() + id.size()) {
            return;
        }
    }
    if (key != 0 && key != UINT32_MAX) {
        xml_paths_.try_emplace(key, path);
    }
}

std::string_view Names::object_path(std::int64_t id) const {
    if (const NameRow* current = row(id); current && current->objpath) {
        return *current->objpath;
    }
    const auto xml = xml_paths_.find(id);
    return xml == xml_paths_.end() ? std::string_view{} : std::string_view(xml->second);
}

std::string_view Names::source_wav(std::int64_t id, std::string_view language) const {
    const auto source = source_wavs_.find(id);
    if (source == source_wavs_.end()) {
        return {};
    }
    const auto& paths = source->second;
    if (!language.empty()) {
        if (const auto exact = paths.find(detail::ascii_lower(language)); exact != paths.end()) {
            return exact->second;
        }
        const auto neutral = paths.find("");
        return neutral == paths.end() ? std::string_view{} : std::string_view(neutral->second);
    }
    if (const auto neutral = paths.find(""); neutral != paths.end()) {
        return neutral->second;
    }
    if (const auto sfx = paths.find("sfx"); sfx != paths.end()) {
        return sfx->second;
    }
    std::string_view common;
    for (const auto& [lang, wav] : paths) {
        if (wav.empty()) {
            return {};
        }
        if (common.empty()) {
            common = wav;
        } else if (!detail::iequals(common, wav)) {
            return {};
        }
    }
    return common;
}

bool Names::has_source_wav(std::int64_t id) const noexcept {
    return source_wavs_.contains(id);
}

bool Names::add_source_wav(std::int64_t id, std::string_view wav, std::string_view language) {
    if (id <= 0 || id >= UINT32_MAX || !ends_with_wav(wav)) {
        return false;
    }
    std::string normalized(wav);
    std::ranges::replace(normalized, '/', '\\');
    return source_wavs_[id].try_emplace(detail::ascii_lower(language), std::move(normalized)).second;
}

bool Names::load_bank_txt(const std::filesystem::path& file) {
    return load_file(file, &Names::parse_txt, false, ReportKind::BankReport);
}

bool Names::load_ids_header(const std::filesystem::path& file) {
    return load_file(file, &Names::parse_header);
}

bool Names::load_list(const std::filesystem::path& file) {
    return load_file(file, &Names::parse_list);
}

bool Names::load_database(const std::filesystem::path& file) {
    // The first database found stays loaded
    std::error_code error;
    if (database_) {
        return false;
    }
    if (!std::filesystem::is_regular_file(file, error)) {
        log(LogLevel::Info, "names: couldn't find " + path_to_utf8(file) + " name file");
        return false;
    }
    log(LogLevel::Info, "names: loading " + path_to_utf8(file));
    try {
        database_ = std::make_shared<const NameDb>(NameDb::load(file));
    } catch (const std::exception& e) {
        log(LogLevel::Error, std::format("names: error reading name database: {}", e.what()));
        return false;
    }
    return true;
}

void Names::load_for_banks(std::span<const Root* const> banks, std::span<const std::filesystem::path> extra_lists,
                           CompanionFiles companions) {
    if (banks.empty()) {
        return;
    }
    log(LogLevel::Info, "names: loading names");

    std::vector<std::filesystem::path> files;
    for (const Root* bank : banks) {
        files.push_back(utf8_to_path(bank->path()) / utf8_to_path(bank->filename()));
    }

    // bank names double as hashnames; path parts too, just in case (UE4 event banks)
    std::unordered_set<std::string_view> added_paths;
    for (const Root* bank : banks) {
        add(std::nullopt, bank->bank_name());
        const std::string& path = bank->path();
        if (added_paths.insert(path).second) {
            const char separator = contains(path, "\\") ? '\\' : '/';
            for (const auto& part : detail::split_utf8(path, std::u32string(1, separator))) {
                add(std::nullopt, part);
            }
        }
    }

    // from more to less common; the files of a folder are listed once
    FolderFiles folder_files;
    const auto shared_folders = shared_info_folders(files, companions, folder_files);
    std::unordered_set<std::string> folders_read;
    for (const auto& file : files) {
        const auto folder = file.parent_path();
        const std::string folder_key = path_to_utf8(folder);
        const bool shared = shared_folders.contains(folder_key) && folders_read.insert(folder_key).second;
        const auto shared_xml = folder / "SoundbanksInfo.xml";
        const auto bank_xml = sibling(file, ".xml");
        const auto bank_txt = sibling(file, ".txt");
        const auto shared_json = folder / "SoundbanksInfo.json";
        const auto bank_json = sibling(file, ".json");
        const bool has_shared_xml = shared && folder_files.contains(shared_xml);
        const bool has_bank_xml = folder_files.contains(bank_xml);
        const bool full_shared_xml = has_shared_xml && wants_xml(shared_xml, companions, folder_files);
        const bool full_bank_xml = has_bank_xml && wants_xml(bank_xml, companions, folder_files);
        if (full_shared_xml) {
            load_soundbanks_xml(shared_xml);
        }
        if (full_bank_xml) {
            load_soundbanks_xml(bank_xml);
        }
        if (folder_files.contains(bank_txt)) {
            load_bank_txt(bank_txt);
        }
        if (shared && folder_files.contains(shared_json)) {
            load_soundbanks_json(shared_json);
        }
        if (folder_files.contains(bank_json)) {
            load_soundbanks_json(bank_json);
        }
        if (has_bank_xml && !full_bank_xml) {
            load_soundbanks_xml_paths(bank_xml);
        }
        if (has_shared_xml && !full_shared_xml) {
            load_soundbanks_xml_paths(shared_xml);
        }
    }

    // banks may store some extra hashname strings
    for (const Root* bank : banks) {
        for (const auto& text : bank->strings()) {
            add(std::nullopt, text);
        }
    }

    // generic lists last; parent folders help with localized banks
    const auto folders = unique_folders(files);
    for (const auto& folder : folders) {
        for (const auto& dir : {folder, folder.parent_path()}) {
            if (folder_files.contains(dir, "PluginInfo.json")) {
                load_plugin_info(dir / "PluginInfo.json");
            }
            if (folder_files.contains(dir, "PluginInfo.xml")) {
                load_plugin_info(dir / "PluginInfo.xml");
            }
        }
    }
    for (const auto& folder : folders) {
        if (folder_files.contains(folder, "wwnames.txt")) {
            load_list(folder / "wwnames.txt");
        }
        if (folder_files.contains(folder.parent_path(), "wwnames.txt")) {
            load_list(folder / ".." / "wwnames.txt");
        }
    }
    // names in CAPS, so less priority
    for (const auto& folder : folders) {
        if (folder_files.contains(folder, "Wwise_IDs.h")) {
            load_ids_header(folder / "Wwise_IDs.h");
        }
        if (folder_files.contains(folder.parent_path(), "Wwise_IDs.h")) {
            load_ids_header(folder / ".." / "Wwise_IDs.h");
        }
    }
    for (const auto& list : extra_lists) {
        load_list(list);
    }

    log(LogLevel::Info, "names: done");
}

void Names::add_text_id(std::string_view id, std::string_view name, std::string_view objpath, std::string_view path,
                        bool extended_hash) {
    add(parse_id(id), name, objpath, path, OnRepeat::NoCaps, extended_hash);
}

// ------------------------------------------------------------------ parsers

void Names::record_source_wav(std::int64_t id, std::string_view language, std::string_view wav) {
    if (id <= 0 || id >= UINT32_MAX || !ends_with_wav(wav)) {
        return;
    }
    std::string normalized(wav);
    std::ranges::replace(normalized, '/', '\\');
    auto& paths = source_wavs_[id];
    // Multiple reports for the same source may disagree. Use a
    // generated filename if they supply different original paths.
    const auto [it, inserted] = paths.try_emplace(detail::ascii_lower(language), std::move(normalized));
    if (!inserted && !detail::iequals(it->second, normalized)) {
        it->second.clear();
    }
}

void Names::parse_xml(std::string_view text) {
    // SoundbanksInfo.xml: <(object) Id="(id)" Name="(name)" ...> or Id plus
    // <ShortName>/<Path>/<ObjectPath> elements on the next lines.
    std::string id, name, objpath, path, language;
    bool bus_hash = false;
    bool is_file = false;
    const auto reset = [&] {
        id.clear();
        name.clear();
        objpath.clear();
        path.clear();
        language.clear();
        bus_hash = false;
        is_file = false;
    };
    const auto flush = [&] {
        if (!id.empty() && !name.empty()) {
            const auto parsed_id = parse_id(id);
            add(parsed_id, name, objpath, path, OnRepeat::NoCaps, bus_hash);
            if (is_file) {
                record_source_wav(parsed_id, language, name);
            }
        }
    };
    std::optional<std::pair<std::int64_t, bool>> active_group;  // (group_id, is_state)

    for (const std::string_view line : detail::Lines(text)) {
        if (contains(line, "</StateGroup>") || contains(line, "</SwitchGroup>")) {
            active_group.reset();
        }
        const bool is_state_group = contains(line, "<StateGroup ");
        const bool is_switch_group = contains(line, "<SwitchGroup ");
        if (is_state_group || is_switch_group) {
            std::int64_t group_id = 0;
            const std::string_view attr_id = xml_attr(line, "Id");
            const std::string_view attr_name = xml_attr(line, "Name");
            if (is_ascii_digits(attr_id) && is_xml_ident(attr_name, false)) {
                group_id = resolve_sync_id(attr_id, attr_name);
            } else if (is_xml_ident(attr_name, false)) {
                group_id = resolve_sync_id({}, attr_name);
            }
            if (group_id > 0 && !contains(line, "/>")) {
                active_group = std::pair{group_id, is_state_group};
            } else {
                active_group.reset();
            }
        } else if (active_group &&
                   ((active_group->second && contains(line, "<State ")) ||
                    (!active_group->second && contains(line, "<Switch ")))) {
            std::int64_t value_id = 0;
            const std::string_view attr_id = xml_attr(line, "Id");
            const std::string_view attr_name = xml_attr(line, "Name");
            if (is_ascii_digits(attr_id) && is_xml_ident(attr_name, false)) {
                value_id = resolve_sync_id(attr_id, attr_name);
            } else if (is_xml_ident(attr_name, false)) {
                value_id = resolve_sync_id({}, attr_name);
            }
            if (value_id > 0) {
                add_group_value(active_group->first, value_id, active_group->second);
            }
        }

        const bool line_bus_hash = contains(line, "<Bus ");  // aux buses follow standard rules
        const bool has_id = contains(line, " Id=\"");
        if (has_id) {
            const std::string_view attr_id = xml_attr(line, "Id");
            if (is_ascii_digits(attr_id)) {
                if (contains(line, "Name=\"")) {
                    const std::string_view attr_name = xml_attr(line, "Name");
                    if (is_xml_ident(attr_name, line_bus_hash)) {
                        flush();
                        add_text_id(attr_id, attr_name, xml_attr(line, "ObjectPath"), {}, line_bus_hash);
                        reset();
                        continue;
                    }
                }
                flush();
                reset();
                id = attr_id;
                bus_hash = line_bus_hash;
                is_file = contains(line, "<File ");
                if (is_file) {
                    language = xml_attr(line, "Language");
                }
                continue;
            }
        }

        if (id.empty()) {
            continue;
        }
        if (contains(line, "<ShortName")) {
            if (const auto value = xml_element_text(line, "ShortName"); !value.empty()) {
                name = value;
            }
        } else if (contains(line, "<ObjectPath")) {
            if (const auto value = xml_element_text(line, "ObjectPath"); !value.empty()) {
                objpath = value;
            }
        } else if (contains(line, "<Path")) {
            if (const auto value = xml_element_text(line, "Path"); !value.empty()) {
                path = value;
            }
        }
    }
    flush();
}

void Names::parse_json(std::string_view text) {
    // SoundbanksInfo.json, read object by object. Taking an "Id" and the
    // fields after it until the next "Id" would give each bank the name of the
    // next one when "ShortName" comes before "Id" (Tanks Blitz), and give the
    // bank the names of its events when they have no "Id". Here the fields of
    // an object belong to it in any order, and an object with a name but no
    // "Id" (such events, game parameters) adds the name as a hashname.
    std::string scratch_name, scratch_objpath, scratch_path, scratch_wav, scratch_lang;
    const auto as_view = [](std::string_view raw, bool unescape, std::string& buf) -> std::string_view {
        if (unescape && raw.find('\\') != std::string_view::npos) {
            buf = detail::json_unescape(raw);
            return buf;
        }
        return raw;
    };
    const auto add_object = [&](const JsonObject& object) {
        if (object.name.empty()) {
            return;
        }
        const std::string_view name = as_view(object.name, unescape_json_, scratch_name);
        const std::string_view objpath = as_view(object.objpath, unescape_json_, scratch_objpath);
        const std::string_view path = as_view(object.path, unescape_json_, scratch_path);
        if (object.id.empty()) {
            add(std::nullopt, name, objpath, path, OnRepeat::NoCaps);
        } else {
            const auto id = parse_id(object.id);
            add(id, name, objpath, path, OnRepeat::NoCaps);
            if (!object.wav.empty()) {
                const std::string_view wav = as_view(object.wav, true, scratch_wav);
                if (ends_with_wav(wav)) {
                    const std::string_view language = as_view(object.language, true, scratch_lang);
                    record_source_wav(id, language, wav);
                }
            }
        }
        if (object.array_kind == JsonArrayKind::StateGroups && !object.state_children.empty()) {
            if (const std::int64_t group_id = resolve_sync_id(object.id, name); group_id > 0) {
                for (const std::int64_t child_id : object.state_children) {
                    add_group_value(group_id, child_id, true);
                }
            }
        } else if (object.array_kind == JsonArrayKind::SwitchGroups && !object.switch_children.empty()) {
            if (const std::int64_t group_id = resolve_sync_id(object.id, name); group_id > 0) {
                for (const std::int64_t child_id : object.switch_children) {
                    add_group_value(group_id, child_id, false);
                }
            }
        }
    };
    JsonObjects objects(unescape_json_);
    objects.feed(text, add_object);
    objects.finish(add_object);
}

void Names::parse_txt(std::string_view text) {
    // <bank>.txt: sections like "Event", "In Memory Audio", then "\t(id)\t(name)\t...\t(path)"
    constexpr std::array<std::string_view, 3> kBusSections = {"Bus", "Audio Bus", "Auxiliary Bus"};
    enum class TxtSection { Other, Bus, State, Switch };
    TxtSection section = TxtSection::Other;
    Groups groups;

    for (const std::string_view line : detail::Lines(text)) {
        if (!line.starts_with('\t')) {
            if (std::ranges::any_of(kBusSections, [&](std::string_view s) { return line.starts_with(s); })) {
                section = TxtSection::Bus;
            } else if (line.starts_with("State\t")) {
                section = TxtSection::State;
            } else if (line.starts_with("Switch\t")) {
                section = TxtSection::Switch;
            } else {
                section = TxtSection::Other;
            }
        }
        if (!match(txt_entry(), line, groups)) {
            continue;
        }

        std::string path, objpath;
        for (const std::string& info : {group(groups, 3), group(groups, 4)}) {
            if (is_txt_objpath(info)) {
                objpath = info;
            } else if (is_txt_path(info)) {
                path = info;
            }
        }
        const std::string id_str = group(groups, 1);
        const std::string name_str = group(groups, 2);
        add_text_id(id_str, name_str, objpath, path, section == TxtSection::Bus);
        if ((section == TxtSection::State || section == TxtSection::Switch) && !objpath.empty()) {
            const char separator = objpath.starts_with("//") ? '/' : '\\';
            std::vector<std::string_view> parts;
            std::size_t pos = 0;
            while (pos < objpath.size()) {
                const std::size_t next = objpath.find(separator, pos);
                const std::string_view part =
                    std::string_view(objpath).substr(pos, next == std::string_view::npos ? objpath.size() - pos : next - pos);
                if (!part.empty()) {
                    parts.push_back(part);
                }
                if (next == std::string_view::npos) {
                    break;
                }
                pos = next + 1;
            }
            if (parts.size() >= 2 && detail::iequals(parts.back(), name_str)) {
                const std::string low = detail::ascii_lower(parts[parts.size() - 2]);
                if (fnv::is_hashable(low)) {
                    add_group_value(fnv::hash_lower(low), parse_id(id_str), section == TxtSection::State);
                }
            }
        }
    }
}

void Names::parse_header(std::string_view text) {
    // Wwise_IDs.h: "NAME = ID" constants inside namespaces. Pseudo-namespaces
    // like GROUP take the parent namespace's id, so namespaces are hashed and
    // repeated ids ignored.
    std::vector<std::string> ns_stack;
    std::string pending_ns;
    const auto scan_braces = [&](std::string_view span) {
        for (const char c : span) {
            if (c == '{') {
                ns_stack.push_back(std::move(pending_ns));
                pending_ns.clear();
            } else if (c == '}') {
                if (!ns_stack.empty()) {
                    ns_stack.pop_back();
                }
                pending_ns.clear();
            }
        }
    };
    Groups groups;
    for (const std::string_view line : detail::Lines(text)) {
        const std::size_t comment = line.find("//");
        const std::string_view code = comment == std::string_view::npos ? line : line.substr(0, comment);
        if (contains(code, "namespace ") && match(header_namespace(), code, groups)) {
            pending_ns = group(groups, 1);
            add(std::nullopt, pending_ns);
        }
        const std::size_t const_pos = code.find(" AkUniqueID ");
        if (const_pos == std::string_view::npos) {
            scan_braces(code);
            continue;
        }
        scan_braces(code.substr(0, const_pos));
        if (match(header_constant(), code, groups)) {
            const std::int64_t id = parse_id(group(groups, 2));
            add(id, group(groups, 1), {}, {}, OnRepeat::Ignore);
            if (ns_stack.size() >= 3) {
                const std::string_view root = ns_stack[ns_stack.size() - 3];
                const std::string_view grp = ns_stack[ns_stack.size() - 2];
                const std::string_view leaf = ns_stack[ns_stack.size() - 1];
                const bool is_state = detail::iequals(root, "STATES") && detail::iequals(leaf, "STATE");
                const bool is_switch = detail::iequals(root, "SWITCHES") && detail::iequals(leaf, "SWITCH");
                if (is_state || is_switch) {
                    const std::string low = detail::ascii_lower(grp);
                    if (fnv::is_hashable(low)) {
                        add_group_value(fnv::hash_lower(low), id, is_state);
                    }
                }
            }
        }
        scan_braces(code.substr(const_pos));
    }
}

void Names::parse_list(std::string_view text) {
    // wwnames.txt: "name = id", or any text that is split into possible names
    std::unordered_set<std::string> processed;
    Groups groups;

    for (const std::string_view line : detail::Lines(text)) {
        if (line.empty()) {
            continue;
        }
        if (line.front() == '#') {
            if (line.starts_with("#@no-fuzzy") || line.starts_with("#@nofuzzy")) {
                fuzzy_ = false;
            } else if (line.starts_with("#@repeats-update-caps")) {
                repeats_update_caps_ = true;
            }
            continue;
        }

        if (match(list_name_id(), line, groups)) {
            const std::string name = group(groups, 1);
            if (processed.contains(name)) {
                continue;
            }
            if (group(groups, 3) == "0") {  // id 0: "extended hash" (buses, languages)
                processed.insert(name);
                add(std::nullopt, name, {}, {}, OnRepeat::NoCaps, true);
                continue;
            }
        }

        // e.g. "C_PlayMusic( bgm_01 )" in scripts or XML attributes
        for (auto& part : detail::split_utf8(line, kListSeparators)) {
            parse_list_part(std::move(part), processed);
        }
    }
}

void Names::parse_list_part(std::string part, std::unordered_set<std::string>& processed) {
    if (part.empty() || (part[0] >= '0' && part[0] <= '9') || detail::utf8_length(part) > 100) {
        return;
    }
    if (contains(part, "|") || contains(part, "?")) {
        return;
    }
    std::ranges::replace(part, '-', '_');

    // names built at runtime like "bgm_%d": try a few values
    if (const auto pos = part.find('%'); pos != std::string::npos) {
        if (pos == 0 || std::ranges::count(part, '%') > 1 || pos + 1 >= part.size()) {
            return;
        }
        char conversion = part[pos + 1];
        int digits = 2;
        std::size_t width = 0;
        std::size_t spec_size = 2;
        if (conversion == '0') {
            if (pos + 3 >= part.size() || part[pos + 2] < '0' || part[pos + 2] > '9') {
                return;
            }
            width = static_cast<std::size_t>(part[pos + 2] - '0');
            digits = std::min(static_cast<int>(width), 4);  // avoid too many names
            conversion = part[pos + 3];
            spec_size = 4;
        }
        int base = 0;
        if (conversion == 'd' || conversion == 'i' || conversion == 'u') {
            base = 10;
        } else if (conversion == 'x' || conversion == 'X') {
            base = 16;
        } else {
            return;
        }
        int limit = 1;
        for (int i = 0; i < digits; ++i) {
            limit *= base;
        }
        for (int value = 0; value < limit; value += base) {  // step is the base
            add_list_name(format_counter(part, pos, spec_size, conversion, width, value), processed);
        }
        return;
    }

    // some games end names with _ but shouldn't; vars often start with _
    if (part.ends_with('_')) {
        add_list_name(part.substr(0, part.size() - 1), processed);
    }
    if (part.starts_with('_')) {
        add_list_name(part.substr(1), processed);
    }
    add_list_name(part, processed);
}

void Names::add_list_name(const std::string& name, std::unordered_set<std::string>& processed) {
    if (!processed.insert(name).second) {
        return;
    }
    add(std::nullopt, name, {}, {}, repeats_update_caps_ ? OnRepeat::UpdateCaps : OnRepeat::NoCaps);
}

}  // namespace wwiser
