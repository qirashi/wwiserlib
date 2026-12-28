#include <wwiser/errors.h>
#include <wwiser/fnv.h>
#include <wwiser/names.h>
#include <wwiser/parser.h>
#include <wwiser/soundbanks_info.h>

#include "text.h"

#include <charconv>
#include <format>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <utility>

// SoundBanksInfo.SoundBanks[].IncludedEvents[] of the JSON report, and
// SoundBanksInfo/SoundBanks/SoundBank/IncludedEvents/Event of the XML one,
// with each event's duration and SwitchContainers and the StateGroups / SwitchGroups of
// each bank. Both are walked by their structure, the rest skipped without
// being kept: the report of a big game is hundreds of MB.

namespace wwiser {
namespace {

// The values of a report by their GUID.
using GroupValues = std::unordered_map<std::string, InfoGroupValue>;

std::uint32_t parse_u32(std::string_view text) {
    std::uint32_t value = 0;
    std::from_chars(text.data(), text.data() + text.size(), value);
    return value;
}

std::optional<double> parse_seconds(std::string_view text) {
    double value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc() || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

InfoDurationType parse_duration_type(std::string_view text) {
    if (text == "OneShot") {
        return InfoDurationType::OneShot;
    }
    if (text == "Infinite") {
        return InfoDurationType::Infinite;
    }
    if (text == "Mixed") {
        return InfoDurationType::Mixed;
    }
    return InfoDurationType::Unknown;
}

// One of DurationType, DurationMin, DurationMax; false for other keys.
bool read_duration(std::string_view key, std::string_view value, std::optional<InfoDuration>& duration) {
    if (key != "DurationType" && key != "DurationMin" && key != "DurationMax") {
        return false;
    }
    if (!duration) {
        duration.emplace();
    }
    if (key == "DurationType") {
        duration->type = parse_duration_type(value);
    } else {
        (key == "DurationMin" ? duration->min : duration->max) = parse_seconds(value);
    }
    return true;
}

// The id and name of each SwitchValue GUID, and which one is its level's default.
void resolve_switches(std::vector<InfoSwitchNode>& nodes, const std::string& default_guid, const GroupValues& values) {
    for (InfoSwitchNode& node : nodes) {
        if (const auto it = values.find(node.guid); it != values.end()) {
            node.value = it->second;
        }
        node.is_default = !default_guid.empty() && node.guid == default_guid;
        resolve_switches(node.children, node.default_child, values);
    }
}

void resolve_switches(std::vector<InfoBank>& banks, const GroupValues& values) {
    for (InfoBank& bank : banks) {
        for (InfoEvent& event : bank.events) {
            resolve_switches(event.switches, event.default_switch, values);
        }
    }
}

// Ids left out by older reports: Wwise makes them from the names.
void fill_ids(std::vector<InfoBank>& banks) {
    for (InfoBank& bank : banks) {
        if (bank.id == 0 && !bank.name.empty()) {
            bank.id = fnv::hash(bank.name);
        }
        for (InfoEvent& event : bank.events) {
            if (event.id == 0 && !event.name.empty()) {
                event.id = fnv::hash(event.name);
            }
        }
    }
}

// ------------------------------------------------------------------ JSON

class JsonReader {
public:
    explicit JsonReader(std::string_view text) : text_(text) {}

    char peek() {
        while (pos_ < text_.size() && is_space(text_[pos_])) {
            ++pos_;
        }
        return pos_ < text_.size() ? text_[pos_] : '\0';
    }

    // on_key(key) reads or skips the value of each key.
    template <class OnKey>
    void object(OnKey&& on_key) {
        expect('{');
        if (peek() == '}') {
            ++pos_;
            return;
        }
        while (true) {
            if (peek() != '"') {
                fail("a key");
            }
            const auto key = raw_string();
            expect(':');
            on_key(key);
            if (peek() == ',') {
                ++pos_;
                continue;
            }
            expect('}');
            return;
        }
    }

    // on_item() reads or skips each item.
    template <class OnItem>
    void array(OnItem&& on_item) {
        expect('[');
        if (peek() == ']') {
            ++pos_;
            return;
        }
        while (true) {
            on_item();
            if (peek() == ',') {
                ++pos_;
                continue;
            }
            expect(']');
            return;
        }
    }

    // A string, unescaped, or a number or literal as written.
    std::string text_value() {
        if (peek() == '"') {
            return detail::json_unescape(raw_string());
        }
        const std::size_t start = pos_;
        skip_literal();
        return std::string(text_.substr(start, pos_ - start));
    }

    void skip_value() {
        const char c = peek();
        if (c == '"') {
            raw_string();
        } else if (c == '{' || c == '[') {
            skip_container();
        } else {
            skip_literal();
        }
    }

private:
    static bool is_space(char c) noexcept { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

    [[noreturn]] void fail(std::string_view what) const {
        throw ReaderError(std::format("JSON: {} expected at {}", what, pos_));
    }

    void expect(char c) {
        if (peek() != c) {
            fail(std::string(1, c));
        }
        ++pos_;
    }

    // The string at pos_ as written between its quotes.
    std::string_view raw_string() {
        const std::size_t start = ++pos_;
        while (pos_ < text_.size() && text_[pos_] != '"') {
            pos_ += text_[pos_] == '\\' ? 2 : 1;
        }
        if (pos_ >= text_.size()) {
            fail("the end of a string");
        }
        return text_.substr(start, pos_++ - start);
    }

    void skip_literal() {
        while (pos_ < text_.size() && !is_space(text_[pos_]) && text_[pos_] != ',' && text_[pos_] != '}' &&
               text_[pos_] != ']') {
            ++pos_;
        }
    }

    void skip_container() {
        std::size_t depth = 0;
        do {
            const char c = text_[pos_];
            if (c == '"') {
                raw_string();
                continue;
            }
            if (c == '{' || c == '[') {
                ++depth;
            } else if (c == '}' || c == ']') {
                --depth;
            }
            ++pos_;
        } while (depth > 0 && pos_ < text_.size());
        if (depth > 0) {
            fail("the end of an object");
        }
    }

    std::string_view text_;
    std::size_t pos_ = 0;
};

// on_item() for each object of an array; other items are skipped.
template <class OnObject>
void json_objects(JsonReader& json, OnObject&& on_object) {
    if (json.peek() != '[') {
        json.skip_value();
        return;
    }
    json.array([&] {
        if (json.peek() == '{') {
            on_object();
        } else {
            json.skip_value();
        }
    });
}

// {"Id": "82373984", ...}
std::uint32_t read_json_id(JsonReader& json) {
    std::uint32_t id = 0;
    json.object([&](std::string_view key) {
        if (key == "Id") {
            id = parse_u32(json.text_value());
        } else {
            json.skip_value();
        }
    });
    return id;
}

// {"SwitchValue": "{GUID}", "DefaultSwitchValue": ..., "Children": [...], "Media": [{"Id": ...}]}
InfoSwitchNode read_json_switch_node(JsonReader& json) {
    InfoSwitchNode node;
    json.object([&](std::string_view key) {
        if (key == "SwitchValue") {
            node.guid = json.text_value();
        } else if (key == "DefaultSwitchValue") {
            node.default_child = json.text_value();
        } else if (key == "Children") {
            json_objects(json, [&] { node.children.push_back(read_json_switch_node(json)); });
        } else if (key == "Media") {
            json_objects(json, [&] { node.media.push_back(read_json_id(json)); });
        } else {
            json.skip_value();
        }
    });
    return node;
}

// StateGroups or SwitchGroups: [{"Id", "Name", "States" or "Switches": [{"Id", "Name", "GUID"}]}]
void read_json_groups(JsonReader& json, bool state, GroupValues& values) {
    json_objects(json, [&] {
        std::uint32_t group_id = 0;
        std::string group;
        std::vector<std::pair<std::string, InfoGroupValue>> members;
        json.object([&](std::string_view key) {
            if (key == "Id") {
                group_id = parse_u32(json.text_value());
            } else if (key == "Name") {
                group = json.text_value();
            } else if (key == (state ? "States" : "Switches")) {
                json_objects(json, [&] {
                    auto& [guid, member] = members.emplace_back();
                    json.object([&](std::string_view member_key) {
                        if (member_key == "Id") {
                            member.id = parse_u32(json.text_value());
                        } else if (member_key == "Name") {
                            member.name = json.text_value();
                        } else if (member_key == "GUID") {
                            guid = json.text_value();
                        } else {
                            json.skip_value();
                        }
                    });
                });
            } else {
                json.skip_value();
            }
        });
        for (auto& [guid, member] : members) {
            member.group_id = group_id;
            member.group = group;
            member.state = state;
            values.emplace(std::move(guid), std::move(member));
        }
    });
}

std::optional<InfoStreamedFiles> read_json_streamed(JsonReader& json) {
    if (json.peek() == '[') {
        InfoStreamedFiles streamed;
        json_objects(json, [&] {
            InfoStreamedFile file;
            json.object([&](std::string_view key) {
                if (key == "Id") {
                    file.id = parse_u32(json.text_value());
                } else if (key == "Language") {
                    file.language = json.text_value();
                } else {
                    json.skip_value();
                }
            });
            if (file.id != 0) {
                streamed.files.push_back(std::move(file));
            }
        });
        return streamed;
    }
    const char first = json.peek();
    if (first == 't' || first == 'f' || first == '"') {
        const auto value = json.text_value();
        if (value == "true" || value == "false") {
            return InfoStreamedFiles{{}, value == "true"};
        }
    } else {
        json.skip_value();
    }
    return std::nullopt;
}

InfoEvent read_json_event(JsonReader& json) {
    InfoEvent event;
    json.object([&](std::string_view key) {
        if (key == "Id") {
            event.id = parse_u32(json.text_value());
        } else if (key == "Name") {
            event.name = json.text_value();
        } else if (key == "DefaultSwitchValue") {
            event.default_switch = json.text_value();
        } else if (key == "SwitchContainers") {
            json_objects(json, [&] { event.switches.push_back(read_json_switch_node(json)); });
        } else if (key == "ReferencedStreamedFiles") {
            event.streamed = read_json_streamed(json);
        } else if (key.starts_with("Duration")) {
            const auto value = json.text_value();
            read_duration(key, value, event.duration);
        } else {
            json.skip_value();
        }
    });
    return event;
}

InfoBank read_json_bank(JsonReader& json, GroupValues& values) {
    InfoBank bank;
    json.object([&](std::string_view key) {
        if (key == "Id") {
            bank.id = parse_u32(json.text_value());
        } else if (key == "ShortName") {
            bank.name = json.text_value();
        } else if (key == "Path") {
            bank.path = json.text_value();
        } else if (key == "Language") {
            bank.language = json.text_value();
        } else if (key == "IncludedEvents") {
            json_objects(json, [&] { bank.events.push_back(read_json_event(json)); });
        } else if (key == "StateGroups" || key == "SwitchGroups") {
            read_json_groups(json, key == "StateGroups", values);
        } else {
            json.skip_value();
        }
    });
    return bank;
}

std::vector<InfoBank> read_json(std::string_view text, GroupValues& values) {
    std::vector<InfoBank> banks;
    JsonReader json(text);
    if (json.peek() != '{') {
        return banks;
    }
    json.object([&](std::string_view key) {
        if (key != "SoundBanksInfo" || json.peek() != '{') {
            json.skip_value();
            return;
        }
        json.object([&](std::string_view info_key) {
            if (info_key != "SoundBanks" || json.peek() != '[') {
                json.skip_value();
                return;
            }
            json_objects(json, [&] { banks.push_back(read_json_bank(json, values)); });
        });
    });
    return banks;
}

// ------------------------------------------------------------------ XML

// &amp; &lt; &gt; &quot; &apos; &#nn; &#xhh;
std::string xml_unescape(std::string_view text) {
    if (text.find('&') == std::string_view::npos) {
        return std::string(text);
    }
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto end = text[i] == '&' ? text.find(';', i) : std::string_view::npos;
        if (end == std::string_view::npos) {
            out += text[i];
            continue;
        }
        const auto entity = text.substr(i + 1, end - i - 1);
        if (entity == "amp") {
            out += '&';
        } else if (entity == "lt") {
            out += '<';
        } else if (entity == "gt") {
            out += '>';
        } else if (entity == "quot") {
            out += '"';
        } else if (entity == "apos") {
            out += '\'';
        } else if (entity.starts_with('#')) {
            const bool hex = entity.starts_with("#x") || entity.starts_with("#X");
            const auto digits = entity.substr(hex ? 2 : 1);
            std::uint32_t code = 0;
            std::from_chars(digits.data(), digits.data() + digits.size(), code, hex ? 16 : 10);
            detail::append_utf8(out, code);
        } else {
            out += text[i];
            continue;
        }
        i = end;
    }
    return out;
}

// One tag: its name, its attributes as written and where it ends.
struct XmlTag {
    std::string_view name;
    std::vector<std::pair<std::string_view, std::string_view>> attributes;
    bool closing = false;
    bool empty = false;   // <Event ... />
    std::size_t end = 0;  // after '>'

    std::string attribute(std::string_view key) const {
        for (const auto& [attribute_name, value] : attributes) {
            if (attribute_name == key) {
                return xml_unescape(value);
            }
        }
        return {};
    }
};

bool is_name_end(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '/' || c == '>';
}

// The tag at text[pos] == '<'; attributes only if `with_attributes`.
std::optional<XmlTag> read_tag(std::string_view text, std::size_t pos, bool with_attributes) {
    XmlTag tag;
    std::size_t i = pos + 1;
    if (i < text.size() && text[i] == '/') {
        tag.closing = true;
        ++i;
    }
    const std::size_t name_start = i;
    while (i < text.size() && !is_name_end(text[i])) {
        ++i;
    }
    tag.name = text.substr(name_start, i - name_start);
    while (i < text.size() && text[i] != '>') {
        const char c = text[i];
        if (c == '"' || c == '\'') {
            const auto close = text.find(c, i + 1);
            if (close == std::string_view::npos) {
                return std::nullopt;
            }
            i = close + 1;
        } else if (c == '=' && with_attributes) {
            std::size_t key_end = i;
            while (key_end > name_start && (text[key_end - 1] == ' ' || text[key_end - 1] == '\t')) {
                --key_end;
            }
            std::size_t key_start = key_end;
            while (key_start > name_start && !is_name_end(text[key_start - 1]) && text[key_start - 1] != '"' &&
                   text[key_start - 1] != '\'') {
                --key_start;
            }
            std::size_t quote = i + 1;
            while (quote < text.size() && (text[quote] == ' ' || text[quote] == '\t')) {
                ++quote;
            }
            if (quote >= text.size() || (text[quote] != '"' && text[quote] != '\'')) {
                ++i;
                continue;
            }
            const auto close = text.find(text[quote], quote + 1);
            if (close == std::string_view::npos) {
                return std::nullopt;
            }
            tag.attributes.emplace_back(text.substr(key_start, key_end - key_start),
                                        text.substr(quote + 1, close - quote - 1));
            i = close + 1;
        } else {
            ++i;
        }
    }
    if (i >= text.size()) {
        return std::nullopt;
    }
    tag.empty = text[i - 1] == '/';
    tag.end = i + 1;
    return tag;
}

// Comments, CDATA, <?xml ?> and <!DOCTYPE>: where they end, or nothing for a tag.
std::optional<std::size_t> skip_special(std::string_view text, std::size_t pos) {
    const auto rest = text.substr(pos);
    const auto past = [&](std::string_view end) {
        const auto at = text.find(end, pos);
        return at == std::string_view::npos ? text.size() : at + end.size();
    };
    if (rest.starts_with("<!--")) {
        return past("-->");
    }
    if (rest.starts_with("<![CDATA[")) {
        return past("]]>");
    }
    if (rest.starts_with("<?") || rest.starts_with("<!")) {
        return past(">");
    }
    return std::nullopt;
}

// The tags whose attributes are read; the rest are only walked through.
bool has_wanted_attributes(std::string_view text, std::size_t pos) {
    const auto rest = text.substr(pos + 1);
    for (const std::string_view name :
         {"SoundBank ", "Event ", "SwitchContainer ", "File ", "StateGroup ", "State ", "SwitchGroup ", "Switch "}) {
        if (rest.starts_with(name)) {
            return true;
        }
    }
    return false;
}

// The XML report walked tag by tag, with the elements around the current one.
class XmlWalk {
public:
    XmlWalk(std::string_view text, GroupValues& values) : text_(text), values_(values) {}

    std::vector<InfoBank> run() {
        std::size_t pos = 0;
        while ((pos = text_.find('<', pos)) != std::string_view::npos) {
            if (const auto end = skip_special(text_, pos)) {
                pos = *end;
                continue;
            }
            const auto tag = read_tag(text_, pos, has_wanted_attributes(text_, pos));
            if (!tag) {
                break;  // a cut file
            }
            pos = tag->end;
            if (tag->closing) {
                close(tag->name);
                continue;
            }
            open(*tag, pos);
            if (!tag->empty) {
                open_.push_back(tag->name);
            }
        }
        return std::move(banks_);
    }

private:
    std::string_view parent(std::size_t up) const {
        return open_.size() > up ? open_[open_.size() - 1 - up] : std::string_view();
    }

    // The text of the element whose start tag ends at `pos`.
    std::string inner_text(std::size_t pos) const {
        const auto close = text_.find('<', pos);
        return xml_unescape(text_.substr(pos, close == std::string_view::npos ? 0 : close - pos));
    }

    void open(const XmlTag& tag, std::size_t pos) {
        if (tag.name == "SoundBank" && parent(0) == "SoundBanks") {
            InfoBank& bank = banks_.emplace_back();
            bank.id = parse_u32(tag.attribute("Id"));
            bank.language = tag.attribute("Language");
        } else if (tag.name == "Event" && parent(0) == "IncludedEvents" && parent(1) == "SoundBank" &&
                   !banks_.empty()) {
            InfoEvent& event = banks_.back().events.emplace_back();
            event.id = parse_u32(tag.attribute("Id"));
            event.name = tag.attribute("Name");
            for (const char* key : {"DurationType", "DurationMin", "DurationMax"}) {
                const auto value = tag.attribute(key);
                if (!value.empty()) {
                    read_duration(key, value, event.duration);
                }
            }
            const auto streamed = tag.attribute("ReferencedStreamedFiles");
            if (streamed == "true" || streamed == "false") {
                event.streamed = InfoStreamedFiles{{}, streamed == "true"};
            }
            event_ = tag.empty ? nullptr : &event;
        } else if (tag.name == "ReferencedStreamedFiles" && parent(0) == "Event" && event_) {
            event_->streamed.emplace();
        } else if (tag.name == "File" && parent(0) == "ReferencedStreamedFiles" && parent(1) == "Event" && event_ &&
                   event_->streamed) {
            if (const auto id = parse_u32(tag.attribute("Id")); id != 0) {
                event_->streamed->files.push_back({id, tag.attribute("Language")});
            }
        } else if ((tag.name == "ShortName" || tag.name == "Path") && parent(0) == "SoundBank" && !banks_.empty() &&
                   !tag.empty) {
            (tag.name == "ShortName" ? banks_.back().name : banks_.back().path) = inner_text(pos);
        } else if (tag.name == "SwitchContainer") {
            open_switch(tag);
        } else if (tag.name == "File" && parent(0) == "Media" && parent(1) == "SwitchContainer" && !nodes_.empty() &&
                   nodes_.back()) {
            nodes_.back()->media.push_back(parse_u32(tag.attribute("Id")));
        } else if (tag.name == "DefaultSwitchValue" && !tag.empty) {
            if (parent(0) == "Event" && event_) {
                event_->default_switch = inner_text(pos);
            } else if (parent(0) == "SwitchContainer" && !nodes_.empty() && nodes_.back()) {
                nodes_.back()->default_child = inner_text(pos);
            }
        } else if ((tag.name == "StateGroup" && parent(0) == "StateGroups") ||
                   (tag.name == "SwitchGroup" && parent(0) == "SwitchGroups")) {
            group_ = {0, {}, parse_u32(tag.attribute("Id")), tag.attribute("Name"), tag.name == "StateGroup"};
        } else if ((tag.name == "State" && parent(0) == "States" && parent(1) == "StateGroup") ||
                   (tag.name == "Switch" && parent(0) == "Switches" && parent(1) == "SwitchGroup")) {
            InfoGroupValue value = group_;
            value.id = parse_u32(tag.attribute("Id"));
            value.name = tag.attribute("Name");
            values_.emplace(tag.attribute("GUID"), std::move(value));
        }
    }

    // An event's value, or one under another value; each open one is on
    // nodes_, those out of place as nullptr.
    void open_switch(const XmlTag& tag) {
        InfoSwitchNode* node = nullptr;
        if (parent(0) == "SwitchContainers" && parent(1) == "Event" && event_ && nodes_.empty()) {
            node = &event_->switches.emplace_back();
        } else if (parent(0) == "Children" && parent(1) == "SwitchContainer" && !nodes_.empty() && nodes_.back()) {
            node = &nodes_.back()->children.emplace_back();
        }
        if (node) {
            node->guid = tag.attribute("SwitchValue");
        }
        if (!tag.empty) {
            nodes_.push_back(node);
        }
    }

    void close(std::string_view name) {
        if (name == "SwitchContainer" && !nodes_.empty()) {
            nodes_.pop_back();
        } else if (name == "Event") {
            event_ = nullptr;
        }
        while (!open_.empty() && open_.back() != name) {
            open_.pop_back();
        }
        if (!open_.empty()) {
            open_.pop_back();
        }
    }

    std::string_view text_;
    GroupValues& values_;
    std::vector<InfoBank> banks_;
    std::vector<std::string_view> open_;  // the elements around the current position
    InfoEvent* event_ = nullptr;          // the open event
    std::vector<InfoSwitchNode*> nodes_;  // the open SwitchContainer elements
    InfoGroupValue group_;                // the open StateGroup or SwitchGroup
};

std::vector<InfoBank> read_xml(std::string_view text, GroupValues& values) {
    return XmlWalk(text, values).run();
}

std::string_view xml_raw_attr(std::string_view raw_attrs, std::string_view key) noexcept {
    std::size_t pos = 0;
    while ((pos = raw_attrs.find(key, pos)) != std::string_view::npos) {
        const bool word_start =
            pos > 0 && (raw_attrs[pos - 1] == ' ' || raw_attrs[pos - 1] == '\t' || raw_attrs[pos - 1] == '\r' ||
                        raw_attrs[pos - 1] == '\n');
        std::size_t eq = pos + key.size();
        while (eq < raw_attrs.size() && (raw_attrs[eq] == ' ' || raw_attrs[eq] == '\t')) {
            ++eq;
        }
        if (word_start && eq < raw_attrs.size() && raw_attrs[eq] == '=') {
            std::size_t quote = eq + 1;
            while (quote < raw_attrs.size() && (raw_attrs[quote] == ' ' || raw_attrs[quote] == '\t')) {
                ++quote;
            }
            if (quote < raw_attrs.size() && (raw_attrs[quote] == '"' || raw_attrs[quote] == '\'')) {
                const auto close = raw_attrs.find(raw_attrs[quote], quote + 1);
                return close == std::string_view::npos ? std::string_view{}
                                                       : raw_attrs.substr(quote + 1, close - (quote + 1));
            }
        }
        pos += key.size();
    }
    return {};
}

std::size_t find_tag_end(std::string_view text, std::size_t pos) noexcept {
    while (pos < text.size()) {
        const char c = text[pos];
        if (c == '>') {
            return pos;
        }
        if (c == '"' || c == '\'') {
            const auto close = text.find(c, pos + 1);
            if (close == std::string_view::npos) {
                return std::string_view::npos;
            }
            pos = close + 1;
        } else {
            ++pos;
        }
    }
    return std::string_view::npos;
}

}  // namespace

const PluginInfo* Names::plugin(std::uint32_t id) const {
    const auto it = plugins_.find(id);
    return it == plugins_.end() ? nullptr : &it->second;
}

void Names::add_plugins(std::vector<PluginInfo> plugins) {
    for (auto& info : plugins) {
        if (info.id == 0 || info.id == 0xffffffffu || (info.name.empty() && info.dll.empty())) {
            continue;
        }
        auto& row = plugins_[info.id];
        row.id = info.id;
        if (row.name.empty()) {
            row.name = std::move(info.name);
        }
        if (row.dll.empty()) {
            row.dll = std::move(info.dll);
        }
    }
}

void Names::parse_plugin_json(std::string_view text) {
    JsonReader reader(text);
    std::vector<PluginInfo> plugins;
    reader.object([&](std::string_view root) {
        if (root != "PluginInfo") {
            reader.skip_value();
            return;
        }
        reader.object([&](std::string_view key) {
            if (key != "Plugins") {
                reader.skip_value();
                return;
            }
            reader.array([&] {
                PluginInfo info;
                reader.object([&](std::string_view field) {
                    if (field == "ID" || field == "Id") {
                        const auto value = reader.text_value();
                        const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), info.id);
                        if (error != std::errc() || end != value.data() + value.size()) {
                            info.id = 0;
                        }
                    } else if (field == "Name" || field == "DLL") {
                        if (reader.peek() == '"') {
                            (field == "Name" ? info.name : info.dll) = reader.text_value();
                        } else {
                            reader.skip_value();
                        }
                    } else {
                        reader.skip_value();
                    }
                });
                plugins.push_back(std::move(info));
            });
        });
    });
    add_plugins(std::move(plugins));
}

void Names::parse_plugin_xml(std::string_view text) {
    std::vector<PluginInfo> plugins;
    std::vector<std::string_view> open;
    std::size_t pos = 0;
    while ((pos = text.find('<', pos)) != std::string_view::npos) {
        if (const auto end = skip_special(text, pos)) {
            pos = *end;
            continue;
        }
        const auto tag = read_tag(text, pos, true);
        if (!tag) {
            break;
        }
        pos = tag->end;
        if (tag->closing) {
            if (!open.empty() && open.back() == tag->name) {
                open.pop_back();
            }
            continue;
        }
        if (tag->name == "Plugin" && open.size() == 2 && open[0] == "PluginInfo" && open[1] == "Plugins") {
            PluginInfo info;
            auto id = tag->attribute("ID");
            if (id.empty()) {
                id = tag->attribute("Id");
            }
            const auto [end, error] = std::from_chars(id.data(), id.data() + id.size(), info.id);
            if (error == std::errc() && end == id.data() + id.size()) {
                info.name = tag->attribute("Name");
                info.dll = tag->attribute("DLL");
                plugins.push_back(std::move(info));
            }
        }
        if (!tag->empty) {
            open.push_back(tag->name);
        }
    }
    add_plugins(std::move(plugins));
}

void Names::parse_xml_paths(std::string_view text) {
    // Store only (tag name, raw attributes) slices to avoid allocating an
    // attribute vector for every tag in multi-hundred-MB reports.
    std::vector<std::pair<std::string_view, std::string_view>> open;
    open.reserve(32);
    std::size_t pos = 0;
    while ((pos = text.find('<', pos)) != std::string_view::npos) {
        if (const auto end = skip_special(text, pos)) {
            pos = *end;
            continue;
        }
        if (pos + 1 >= text.size()) {
            break;
        }
        const bool closing = text[pos + 1] == '/';
        const std::size_t name_start = pos + (closing ? 2 : 1);
        std::size_t name_end = name_start;
        while (name_end < text.size() && !is_name_end(text[name_end])) {
            ++name_end;
        }
        const auto gt = find_tag_end(text, name_end);
        if (gt == std::string_view::npos) {
            break;
        }
        const std::string_view tname = text.substr(name_start, name_end - name_start);
        const bool empty = !closing && gt > pos && text[gt - 1] == '/';
        const std::size_t content_end = empty ? gt - 1 : gt;
        const std::string_view raw_attrs =
            !closing && name_end < content_end ? text.substr(name_end, content_end - name_end) : std::string_view{};
        pos = gt + 1;
        if (closing) {
            if (!open.empty() && open.back().first == tname) {
                open.pop_back();
            }
            continue;
        }
        if (!open.empty() && open.front().first == "SoundBanksInfo") {
            if (tname == "ObjectPath" && !empty) {
                const auto end = text.find('<', pos);
                if (end != std::string_view::npos) {
                    const std::string_view parent_attrs = open.back().second;
                    add_xml_path(xml_unescape(xml_raw_attr(parent_attrs, "Id")),
                                 xml_unescape(xml_raw_attr(parent_attrs, "Name")),
                                 xml_unescape(text.substr(pos, end - pos)));
                }
            } else if (raw_attrs.find("ObjectPath") != std::string_view::npos) {
                add_xml_path(xml_unescape(xml_raw_attr(raw_attrs, "Id")),
                             xml_unescape(xml_raw_attr(raw_attrs, "Name")),
                             xml_unescape(xml_raw_attr(raw_attrs, "ObjectPath")));
            }
        }
        if (!empty) {
            open.emplace_back(tname, raw_attrs);
        }
    }
}

std::vector<InfoBank> read_info_banks(const std::filesystem::path& file) {
    const auto text = detail::read_text(file);
    if (!text) {
        throw ReaderError(std::format("can't read {}", path_to_utf8(file)));
    }
    return read_info_banks(file, *text);
}

std::vector<InfoBank> read_info_banks(const std::filesystem::path& file, std::string_view text) {
    const auto extension = detail::ascii_lower(path_to_utf8(file.extension()));
    std::vector<InfoBank> banks;
    GroupValues values;
    try {
        banks = extension == ".xml" ? read_xml(text, values) : read_json(text, values);
    } catch (const ReaderError& e) {
        throw ReaderError(std::format("{}: {}", path_to_utf8(file), e.what()));
    }
    fill_ids(banks);
    resolve_switches(banks, values);
    return banks;
}

}  // namespace wwiser
