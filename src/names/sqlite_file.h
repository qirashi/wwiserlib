#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

// Read-only access to the tables of an SQLite 3 database file, for
// wwnames.db3. Only what a
// plain rowid table needs: the file header, table b-trees, overflow pages and
// records. Internal.
//
// Layout: https://www.sqlite.org/fileformat.html

namespace wwiser::detail {

struct SqliteNull {};
using SqliteBlob = std::vector<std::uint8_t>;
using SqliteValue = std::variant<SqliteNull, std::int64_t, double, std::string, SqliteBlob>;

struct SqliteRow {
    std::int64_t rowid = 0;
    std::vector<SqliteValue> values;  // by column; an INTEGER PRIMARY KEY column holds the rowid
};

class SqliteFile {
public:
    // Throws Error if the data isn't a supported SQLite file.
    explicit SqliteFile(std::vector<std::uint8_t> data);

    // Rows of a table in rowid order. Throws Error if there's no such table
    // or its pages are broken.
    void read_table(std::string_view table, const std::function<void(const SqliteRow&)>& visit) const;

    // Column names of a table, from its CREATE TABLE statement.
    std::vector<std::string> columns(std::string_view table) const;

private:
    struct Table {
        std::uint32_t root_page = 0;
        std::string sql;
    };

    Table find_table(std::string_view name) const;
    void walk(std::uint32_t page_number, std::size_t depth, const std::function<void(SqliteRow&)>& visit) const;
    void read_leaf_cell(std::span<const std::uint8_t> page, std::size_t position, SqliteRow& row) const;
    std::vector<std::uint8_t> payload(std::span<const std::uint8_t> page, std::size_t position,
                                      std::uint64_t size) const;
    std::span<const std::uint8_t> page(std::uint32_t number) const;

    std::vector<std::uint8_t> data_;
    std::size_t page_size_ = 0;
    std::size_t usable_size_ = 0;  // page size without the reserved bytes at the end of each page
    std::uint32_t page_count_ = 0;
};

}  // namespace wwiser::detail
