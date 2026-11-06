#include <wwiser/errors.h>
#include <wwiser/name_db.h>
#include <wwiser/parser.h>

#include "sqlite_file.h"
#include "text.h"

#include <algorithm>
#include <format>
#include <fstream>
#include <iterator>

namespace wwiser {
namespace {

constexpr std::int64_t kFuzzyMask = 0xFFFFFF00;

std::size_t column_index(const std::vector<std::string>& columns, std::string_view name) {
    const auto it =
        std::ranges::find_if(columns, [&](const std::string& column) { return detail::iequals(column, name); });
    if (it == columns.end()) {
        throw Error(std::format("wwnames.db3: names table has no {} column", name));
    }
    return static_cast<std::size_t>(it - columns.begin());
}

}  // namespace

NameDb::NameDb(std::vector<Entry> entries) : entries_(std::move(entries)) {
    // rowid order, so the first row wins if ids repeat (a table without the unique index)
    std::ranges::stable_sort(entries_, {}, &Entry::id);
    const auto repeated = std::ranges::unique(entries_, {}, &Entry::id);
    entries_.erase(repeated.begin(), repeated.end());
}

NameDb NameDb::load(const std::filesystem::path& file) {
    std::ifstream stream(file, std::ios::binary);
    if (!stream) {
        throw Error(std::format("can't open {}", path_to_utf8(file)));
    }
    std::vector<std::uint8_t> data{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
    try {
        return from_bytes(std::move(data));
    } catch (const Error& e) {
        throw Error(std::format("{}: {}", path_to_utf8(file), e.what()));
    }
}

NameDb NameDb::from_bytes(std::vector<std::uint8_t> data) {
    const detail::SqliteFile file(std::move(data));
    const auto columns = file.columns("names");
    const auto id_column = column_index(columns, "id");
    const auto name_column = column_index(columns, "name");

    std::vector<Entry> entries;
    file.read_table("names", [&](const detail::SqliteRow& row) {
        const auto* id = std::get_if<std::int64_t>(&row.values[id_column]);
        const auto* name = std::get_if<std::string>(&row.values[name_column]);
        if (id && name) {  // other types never match a lookup by id, or give no name
            entries.push_back({*id, *name});
        }
    });
    return NameDb(std::move(entries));
}

const NameDb::Entry* NameDb::find(std::int64_t id) const {
    const auto it = std::ranges::lower_bound(entries_, id, {}, &Entry::id);
    return it != entries_.end() && it->id == id ? &*it : nullptr;
}

const NameDb::Entry* NameDb::find_close(std::int64_t id) const {
    const auto low = id & kFuzzyMask;
    const auto it = std::ranges::lower_bound(entries_, low, {}, &Entry::id);
    return it != entries_.end() && it->id < low + 256 ? &*it : nullptr;
}

}  // namespace wwiser
