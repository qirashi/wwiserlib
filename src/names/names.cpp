#include <wwiser/fnv.h>
#include <wwiser/names.h>

#include "text.h"

#include <algorithm>

namespace wwiser {
namespace {

constexpr std::int64_t kFuzzyMask = 0xFFFFFF00;

bool contains_ignore_case(const std::vector<std::string>& names, std::string_view name) {
    return std::ranges::any_of(names, [&](const std::string& other) { return detail::iequals(other, name); });
}

void add_hashname(NameRow& row, std::string_view name, bool extended) {
    row.extended = extended;
    if (!row.hashname) {
        row.hashname = std::string(name);
        return;
    }
    if (!detail::iequals(name, *row.hashname) && !contains_ignore_case(row.hashnames, name)) {
        row.hashnames.emplace_back(name);  // alternative
    }
    row.hashname = std::string(name);  // latest caps win
}

void add_guidname(NameRow& row, std::string_view name) {
    if (!row.guidname) {
        row.guidname = std::string(name);
        return;
    }
    if (detail::iequals(name, *row.guidname) || contains_ignore_case(row.guidnames, name)) {
        return;
    }
    row.guidnames.emplace_back(name);
}

}  // namespace

Names::Names(Logger logger) : logger_(std::move(logger)) {}

void Names::log(LogLevel level, std::string_view message) const {
    if (logger_) {
        logger_(level, message);
    }
}

void Names::add_group_value(std::int64_t group_id, std::int64_t value_id, bool state) {
    if (group_id <= 0 || value_id <= 0) {
        return;
    }
    auto& values = (state ? state_group_values_ : switch_group_values_)[group_id];
    if (std::ranges::find(values, value_id) == values.end()) {
        values.push_back(value_id);
    }
}

std::span<const std::int64_t> Names::group_values(std::int64_t group_id, bool state) const noexcept {
    const auto& map = state ? state_group_values_ : switch_group_values_;
    const auto it = map.find(group_id);
    return it == map.end() ? std::span<const std::int64_t>{} : std::span<const std::int64_t>(it->second);
}

const NameRow* Names::row(std::int64_t id) const {
    const auto it = rows_.find(id);
    return it == rows_.end() ? nullptr : &it->second;
}

const NameRow* Names::add(std::optional<std::int64_t> id, std::string_view name_in, std::string_view objpath_in,
                          std::string_view path_in, OnRepeat on_repeat, bool extended_hash) {
    const auto name = detail::trim(name_in);
    const auto objpath = detail::trim(objpath_in);
    const auto path = detail::trim(path_in);
    if (name.empty()) {
        return nullptr;
    }

    const std::string lowname = detail::ascii_lower(name);
    bool hashable = fnv::is_hashable(lowname);
    bool extended = false;
    if (!hashable && extended_hash) {
        hashable = fnv::is_hashable_extended(lowname);
        extended = hashable;
    }
    if (!id && !hashable) {
        return nullptr;
    }

    const std::int64_t hash = fnv::hash_lower(lowname);
    const std::int64_t key = id.value_or(hash);
    const bool is_hashname = key == hash;

    bool update_name = true;
    auto [it, inserted] = rows_.try_emplace(key);
    NameRow& row = it->second;
    if (inserted) {
        row.id = key;
    } else {
        if (on_repeat == OnRepeat::Ignore) {
            return &row;  // even if it's a guidname
        }
        if (is_hashname && row.hashname) {
            if (on_repeat == OnRepeat::NoCaps) {
                update_name = !detail::iequals(name, *row.hashname);
            } else if (on_repeat == OnRepeat::UpdateCaps) {
                update_name = name != *row.hashname;
            }
        }
    }

    // a hashname that isn't updated is kept as a guidname
    if (is_hashname && update_name) {
        add_hashname(row, name, extended);
    } else {
        add_guidname(row, name);
    }
    if (!objpath.empty()) {
        row.objpath = std::string(objpath);
    }
    if (!path.empty()) {
        row.path = std::string(path);
    }
    if (row.hashname) {
        fuzzy_ids_[key & kFuzzyMask] = key;
    }
    return &row;
}

const NameRow* Names::add_close_name(std::int64_t id, const std::string& close_name, bool extended_hash) {
    const auto name = fnv::unfuzzy(static_cast<std::uint32_t>(id), close_name);
    return name ? add(id, *name, {}, {}, OnRepeat::NoCaps, extended_hash) : nullptr;
}

const NameRow* Names::find(std::int64_t id, HashType type) {
    if (id == 0 || id == -1) {
        return nullptr;  // 0 is used as "none"
    }
    if (const NameRow* exact = row(id)) {
        return exact;
    }
    if (type == HashType::None) {
        return nullptr;  // the next lookups only find hashnames
    }

    if (fuzzy_) {
        const auto close = fuzzy_ids_.find(id & kFuzzyMask);
        const NameRow* close_row = close != fuzzy_ids_.end() ? row(close->second) : nullptr;
        if (close_row && close_row->hashname) {
            if (const NameRow* found = add_close_name(id, *close_row->hashname, false)) {
                return found;
            }
        }
    }
    if (!database_) {
        return nullptr;
    }

    // names from the database always allow the looser hashnames of buses
    if (const auto* entry = database_->find(id)) {
        if (const NameRow* found = add(id, entry->name, {}, {}, OnRepeat::NoCaps, true)) {
            return found;
        }
    }
    if (fuzzy_) {
        if (const auto* entry = database_->find_close(id)) {
            return add_close_name(id, entry->name, true);
        }
    }
    return nullptr;
}

}  // namespace wwiser
