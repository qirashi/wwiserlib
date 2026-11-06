#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// wwnames.db3: a shared SQLite database of hashnames, table
// names(oid integer PRIMARY KEY, id integer, name text). Names are only
// looked up, so the table is read once into memory. The
// file is read by the library itself; there's no SQLite dependency.

namespace wwiser {

class NameDb {
public:
    struct Entry {
        std::int64_t id = 0;
        std::string name;
    };

    NameDb() = default;

    // Throws Error if the file can't be read or has no names table.
    static NameDb load(const std::filesystem::path& file);
    static NameDb from_bytes(std::vector<std::uint8_t> data);

    // The entry with this id.
    const Entry* find(std::int64_t id) const;

    // The lowest id that differs only in the
    // last byte (FNV hashes of names that differ in the last char).
    const Entry* find_close(std::int64_t id) const;

    std::span<const Entry> entries() const noexcept { return entries_; }
    std::size_t size() const noexcept { return entries_.size(); }

private:
    explicit NameDb(std::vector<Entry> entries);

    std::vector<Entry> entries_;  // by id
};

}  // namespace wwiser
