#include "sqlite_file.h"

#include "text.h"

#include <wwiser/errors.h>

#include <algorithm>
#include <array>
#include <bit>
#include <format>
#include <optional>

namespace wwiser::detail {
namespace {

constexpr std::string_view kMagic{"SQLite format 3\0", 16};
constexpr std::size_t kFileHeaderSize = 100;
constexpr std::size_t kMaxDepth = 64;  // b-trees are shallow; deeper means a loop

constexpr std::uint8_t kTableInterior = 0x05;
constexpr std::uint8_t kTableLeaf = 0x0D;

[[noreturn]] void corrupted(std::string_view what) {
    throw Error(std::format("sqlite: {}", what));
}

std::uint64_t read_be(std::span<const std::uint8_t> data, std::size_t position, std::size_t size) {
    if (position > data.size() || size > data.size() - position) {
        corrupted("read past the end of a page");
    }
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < size; ++i) {
        value = (value << 8) | data[position + i];
    }
    return value;
}

std::uint16_t read_u16(std::span<const std::uint8_t> data, std::size_t position) {
    return static_cast<std::uint16_t>(read_be(data, position, 2));
}

std::uint32_t read_u32(std::span<const std::uint8_t> data, std::size_t position) {
    return static_cast<std::uint32_t>(read_be(data, position, 4));
}

// 1 to 9 bytes, 7 bits each from the high end; the 9th byte gives 8 bits.
std::uint64_t read_varint(std::span<const std::uint8_t> data, std::size_t& position) {
    std::uint64_t value = 0;
    for (int i = 0; i < 8; ++i) {
        const auto byte = read_be(data, position++, 1);
        value = (value << 7) | (byte & 0x7F);
        if ((byte & 0x80) == 0) {
            return value;
        }
    }
    return (value << 8) | read_be(data, position++, 1);
}

// Signed big-endian integer of 1, 2, 3, 4, 6 or 8 bytes.
std::int64_t read_int(std::span<const std::uint8_t> data, std::size_t position, std::size_t size) {
    const auto value = read_be(data, position, size);
    const auto shift = 64 - 8 * static_cast<int>(size);
    return static_cast<std::int64_t>(value << shift) >> shift;
}

// Bytes a value of a record serial type takes in the record body.
std::size_t serial_size(std::uint64_t type) {
    static constexpr std::array<std::size_t, 12> kSizes = {0, 1, 2, 3, 4, 6, 8, 8, 0, 0, 0, 0};
    if (type == 10 || type == 11) {
        corrupted("reserved serial type in a record");
    }
    return type < kSizes.size() ? kSizes[type] : static_cast<std::size_t>((type - 12) / 2);
}

SqliteValue read_value(std::span<const std::uint8_t> body, std::size_t position, std::uint64_t type) {
    const auto size = serial_size(type);
    switch (type) {
        case 0: return SqliteNull{};
        case 7: return std::bit_cast<double>(read_be(body, position, 8));
        case 8: return std::int64_t{0};
        case 9: return std::int64_t{1};
        default: break;
    }
    if (type < 7) {
        return read_int(body, position, size);
    }
    if (position > body.size() || size > body.size() - position) {
        corrupted("record value past the end of its payload");
    }
    const auto bytes = body.subspan(position, size);
    if (type % 2 == 0) {
        return SqliteBlob(bytes.begin(), bytes.end());
    }
    return std::string(bytes.begin(), bytes.end());
}

// Record format: a header with its size and the serial type of each column,
// then the values.
std::vector<SqliteValue> read_record(std::span<const std::uint8_t> payload) {
    std::size_t header_position = 0;
    const auto header_size = read_varint(payload, header_position);
    if (header_size > payload.size()) {
        corrupted("record header past the end of its payload");
    }
    std::vector<SqliteValue> values;
    std::size_t body_position = static_cast<std::size_t>(header_size);
    while (header_position < header_size) {
        const auto type = read_varint(payload, header_position);
        values.push_back(read_value(payload, body_position, type));
        body_position += serial_size(type);
    }
    return values;
}

const std::string* text_value(const std::vector<SqliteValue>& values, std::size_t index) {
    return index < values.size() ? std::get_if<std::string>(&values[index]) : nullptr;
}

std::string upper(std::string_view text) {
    std::string result(text);
    std::ranges::transform(result, result.begin(), [](char c) { return ascii_upper(c); });
    return result;
}

// Definitions between the parentheses of CREATE TABLE, split at top-level commas.
std::vector<std::string_view> table_definitions(std::string_view sql) {
    const auto open = sql.find('(');
    const auto close = sql.rfind(')');
    if (open == std::string_view::npos || close == std::string_view::npos || close < open) {
        corrupted(std::format("can't read the columns of: {}", sql));
    }
    const auto body = sql.substr(open + 1, close - open - 1);
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    int depth = 0;
    char quote = 0;
    for (std::size_t i = 0; i < body.size(); ++i) {
        const char c = body[i];
        if (quote) {
            quote = c == quote ? 0 : quote;
        } else if (c == '"' || c == '\'' || c == '`') {
            quote = c;
        } else if (c == '[') {
            quote = ']';
        } else if (c == '(') {
            ++depth;
        } else if (c == ')') {
            --depth;
        } else if (c == ',' && depth == 0) {
            parts.push_back(trim(body.substr(start, i - start)));
            start = i + 1;
        }
    }
    parts.push_back(trim(body.substr(start)));
    return parts;
}

// First token of a column definition, without its quotes.
std::pair<std::string_view, std::string_view> split_name(std::string_view definition) {
    if (definition.empty()) {
        return {};
    }
    const char first = definition.front();
    const char closing = first == '[' ? ']' : first;
    if (first == '"' || first == '\'' || first == '`' || first == '[') {
        const auto end = definition.find(closing, 1);
        if (end == std::string_view::npos) {
            corrupted(std::format("unclosed column name: {}", definition));
        }
        return {definition.substr(1, end - 1), trim(definition.substr(end + 1))};
    }
    const auto end = definition.find_first_of(" \t\r\n");
    if (end == std::string_view::npos) {
        return {definition, {}};
    }
    return {definition.substr(0, end), trim(definition.substr(end))};
}

bool is_table_constraint(std::string_view definition) {
    static constexpr std::array<std::string_view, 5> kWords = {"CONSTRAINT", "PRIMARY", "UNIQUE", "CHECK", "FOREIGN"};
    const auto word = upper(split_name(definition).first);
    return std::ranges::find(kWords, word) != kWords.end();
}

struct Column {
    std::string name;
    bool rowid_alias = false;  // "INTEGER PRIMARY KEY": stored as the rowid, null in the record
};

std::vector<Column> parse_columns(std::string_view sql) {
    std::vector<Column> columns;
    for (const auto definition : table_definitions(sql)) {
        if (definition.empty() || is_table_constraint(definition)) {
            continue;
        }
        const auto [name, rest] = split_name(definition);
        const auto declared = upper(rest);
        const bool rowid_alias = declared.starts_with("INTEGER") && declared.find("PRIMARY KEY") != std::string::npos;
        columns.push_back({std::string(name), rowid_alias});
    }
    return columns;
}

}  // namespace

SqliteFile::SqliteFile(std::vector<std::uint8_t> data) : data_(std::move(data)) {
    if (data_.size() < kFileHeaderSize || !std::equal(kMagic.begin(), kMagic.end(), data_.begin())) {
        corrupted("not an SQLite 3 file");
    }
    const std::uint32_t page_size = read_u16(data_, 16);
    page_size_ = page_size == 1 ? 65536 : page_size;
    if (page_size_ < 512 || !std::has_single_bit(page_size_)) {
        corrupted(std::format("invalid page size {}", page_size_));
    }
    const std::size_t reserved = data_[20];
    if (reserved >= page_size_ - 480) {
        corrupted("too many reserved bytes per page");
    }
    usable_size_ = page_size_ - reserved;

    const auto encoding = read_u32(data_, 56);
    if (encoding != 0 && encoding != 1) {
        corrupted("only UTF-8 databases are supported");  // 2 and 3 are UTF-16
    }
    if (data_.size() < page_size_) {
        corrupted("file is smaller than one page");
    }
    page_count_ = static_cast<std::uint32_t>(data_.size() / page_size_);
}

std::span<const std::uint8_t> SqliteFile::page(std::uint32_t number) const {
    if (number == 0 || number > page_count_) {
        corrupted(std::format("page {} is outside the file", number));
    }
    return std::span(data_).subspan((number - 1) * page_size_, page_size_);
}

SqliteFile::Table SqliteFile::find_table(std::string_view name) const {
    // sqlite_master(type, name, tbl_name, rootpage, sql) is rooted at page 1
    std::optional<Table> found;
    walk(1, 0, [&](SqliteRow& row) {
        const auto* type = text_value(row.values, 0);
        const auto* table = text_value(row.values, 1);
        const auto* root = row.values.size() > 3 ? std::get_if<std::int64_t>(&row.values[3]) : nullptr;
        if (found || !type || *type != "table" || !table || !iequals(*table, name) || !root) {
            return;
        }
        const auto* sql = text_value(row.values, 4);
        found = Table{static_cast<std::uint32_t>(*root), sql ? *sql : std::string()};
    });
    if (!found) {
        throw Error(std::format("sqlite: no table {}", name));
    }
    return *found;
}

std::vector<std::string> SqliteFile::columns(std::string_view table) const {
    std::vector<std::string> names;
    for (auto& column : parse_columns(find_table(table).sql)) {
        names.push_back(std::move(column.name));
    }
    return names;
}

void SqliteFile::read_table(std::string_view table, const std::function<void(const SqliteRow&)>& visit) const {
    const Table info = find_table(table);
    const auto columns = parse_columns(info.sql);
    const auto alias = std::ranges::find_if(columns, &Column::rowid_alias);
    const auto alias_index = static_cast<std::size_t>(alias - columns.begin());

    walk(info.root_page, 0, [&](SqliteRow& row) {
        row.values.resize(std::max(row.values.size(), columns.size()));  // columns added later are null
        if (alias != columns.end() && std::holds_alternative<SqliteNull>(row.values[alias_index])) {
            row.values[alias_index] = row.rowid;
        }
        visit(row);
    });
}

// Interior pages hold child pointers in key order (the rightmost one in the
// page header); leaves hold the rows.
void SqliteFile::walk(std::uint32_t page_number, std::size_t depth,
                      const std::function<void(SqliteRow&)>& visit) const {
    if (depth > kMaxDepth) {
        corrupted("b-tree is too deep");
    }
    const auto data = page(page_number);
    const std::size_t header = page_number == 1 ? kFileHeaderSize : 0;
    const auto type = read_be(data, header, 1);
    const auto cells = read_u16(data, header + 3);

    if (type == kTableInterior) {
        for (std::size_t i = 0; i < cells; ++i) {
            const auto cell = read_u16(data, header + 12 + 2 * i);
            walk(read_u32(data, cell), depth + 1, visit);
        }
        walk(read_u32(data, header + 8), depth + 1, visit);
        return;
    }
    if (type != kTableLeaf) {
        corrupted(std::format("page {} is not a table page (type 0x{:02x})", page_number, type));
    }
    SqliteRow row;
    for (std::size_t i = 0; i < cells; ++i) {
        read_leaf_cell(data, read_u16(data, header + 8 + 2 * i), row);
        visit(row);
    }
}

void SqliteFile::read_leaf_cell(std::span<const std::uint8_t> page, std::size_t position, SqliteRow& row) const {
    const auto size = read_varint(page, position);
    row.rowid = static_cast<std::int64_t>(read_varint(page, position));
    row.values = read_record(payload(page, position, size));
}

// A payload too big for the page keeps its start there and the rest in a
// chain of overflow pages (each: next page number, then data).
std::vector<std::uint8_t> SqliteFile::payload(std::span<const std::uint8_t> page, std::size_t position,
                                              std::uint64_t size) const {
    if (size > data_.size()) {
        corrupted("payload is larger than the file");
    }
    const std::uint64_t usable = usable_size_;
    const std::uint64_t max_local = usable - 35;
    std::uint64_t local = size;
    if (size > max_local) {
        const std::uint64_t min_local = (usable - 12) * 32 / 255 - 23;
        const std::uint64_t first = min_local + (size - min_local) % (usable - 4);
        local = first <= max_local ? first : min_local;
    }
    if (position > page.size() || local > page.size() - position) {
        corrupted("payload past the end of its page");
    }
    std::vector<std::uint8_t> result(page.begin() + static_cast<std::ptrdiff_t>(position),
                                     page.begin() + static_cast<std::ptrdiff_t>(position + local));
    if (local == size) {
        return result;
    }

    auto next = read_u32(page, position + local);
    for (std::uint32_t pages = 0; result.size() < size; ++pages) {
        if (pages >= page_count_) {
            corrupted("overflow chain loops");
        }
        const auto overflow = this->page(next);
        const auto take = std::min<std::uint64_t>(size - result.size(), usable - 4);
        result.insert(result.end(), overflow.begin() + 4, overflow.begin() + 4 + static_cast<std::ptrdiff_t>(take));
        next = read_u32(overflow, 0);
    }
    return result;
}

}  // namespace wwiser::detail
