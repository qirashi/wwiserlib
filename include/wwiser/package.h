#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

// File packages (.pck, AKPK) of the Wwise File Package low-level IO:
// banks and streamed .wem in one file, with a table per kind.
//
// Entries can be replaced (a modded bank or .wem), added and removed, and
// the package written again. The data is laid out in the original order,
// added entries last, each aligned to its block size. With only replaced
// entries the tables keep their layout and an unedited package is written
// byte for byte; adding or removing rebuilds the tables, sorted by id and
// language (the game finds entries by binary search).
//
// open() reads only the header: the data of an entry is read from the file
// when it is asked for, and save() copies the rest of the file piece by
// piece. Such a package needs its file unchanged until it is saved or gone.

namespace wwiser {

enum class PackageTable : std::uint8_t {
    Banks,      // .bnk
    Sounds,     // streamed .wem
    Externals,  // external sources (64-bit ids)
};

struct PackageEntry {
    PackageTable table = PackageTable::Sounds;
    std::uint64_t id = 0;
    std::uint32_t language_id = 0;
    std::uint32_t block_size = 0;
    std::uint64_t offset = 0;  // uStartBlock * uBlockSize in the loaded file; 0 for added entries
    std::uint64_t size = 0;
};

class Package {
public:
    // Throws ReaderError for truncated data, VersionError if it isn't a package.
    explicit Package(std::vector<std::uint8_t> data);
    // The whole file in memory.
    static Package load(const std::filesystem::path& file);
    // Only the header in memory, the data read from the file when needed.
    // Throws like load(), and reading an entry later throws ReaderError if the
    // file was changed by someone else.
    static Package open(const std::filesystem::path& file);
    // The entries of a package file, reading only its header: to see what a
    // package holds without loading it. Throws like load().
    static std::vector<PackageEntry> read_entries(const std::filesystem::path& file);

    std::uint32_t version() const noexcept { return version_; }
    bool big_endian() const noexcept { return big_endian_; }
    const std::filesystem::path& source() const noexcept { return source_; }
    // Reads the whole file into memory so its file on disk can be replaced.
    void load_from_disk();
    // Checks that an opened file on disk still matches its original size and
    // modification time; throws ReaderError if changed. No-op for in-memory packages.
    void check_source() const;

    // All tables in file order: banks, sounds, externals.
    const std::vector<PackageEntry>& entries() const noexcept { return entries_; }
    std::vector<PackageEntry> entries(PackageTable table) const;
    const PackageEntry* find(PackageTable table, std::uint64_t id,
                             std::optional<std::uint32_t> language = std::nullopt) const;

    // Language map: id -> name in UTF-8 ("sfx" for id 0 in most games).
    const std::map<std::uint32_t, std::string>& languages() const noexcept { return languages_; }

    // Data of an entry (the new data if it was replaced), a copy.
    std::vector<std::uint8_t> bytes(const PackageEntry& entry) const;

    // Replaces the data of an entry; entries() shows the new size. Returns
    // false if there is no such entry. Without `language` the first entry with
    // that id is replaced.
    bool replace(PackageTable table, std::uint64_t id, std::vector<std::uint8_t> data,
                 std::optional<std::uint32_t> language = std::nullopt);

    // Adds an entry. Returns false if the table already has that id and
    // language. Without `block_size` the block size of the table's entries
    // is used (1 if there are none). Throws Error if the language isn't in
    // the language map, the id doesn't fit the table or the package has no
    // externals table.
    bool add(PackageTable table, std::uint64_t id, std::vector<std::uint8_t> data, std::uint32_t language = 0,
             std::optional<std::uint32_t> block_size = std::nullopt);

    // Removes an entry. Returns false if there is no such entry. Without
    // `language` the first entry with that id is removed.
    bool remove(PackageTable table, std::uint64_t id, std::optional<std::uint32_t> language = std::nullopt);

    bool edited() const noexcept;

    // The edited package. Throws Error if an entry doesn't fit the 32-bit
    // fields of the tables.
    std::vector<std::uint8_t> write() const;
    // Writes the package to `file` without changing this package.
    void write_to(const std::filesystem::path& file) const;
    // Replaces `file` with a staged file written by write_to() and reloads this
    // package from it (parsing the staged file before replacing `file`).
    void commit_temp(const std::filesystem::path& temp, const std::filesystem::path& file);
    // Writes a temporary file next to `file`, then puts it in place of
    // `file`. Saved over the file it was opened from, the package reads that
    // file again: the saved data is its original, nothing is edited.
    void save(const std::filesystem::path& file);

    // Where extract() puts an entry: "<id>.bnk" / "<id>.wem", in a folder
    // named after its language unless it's "sfx" (like the game folders).
    std::filesystem::path entry_path(const PackageEntry& entry) const;

    // Writes every entry under `dir`; returns the number of files.
    std::size_t extract(const std::filesystem::path& dir) const;

private:
    // Where an entry came from, and its new data.
    struct Stored {
        std::optional<std::size_t> record;  // AkFileEntry in the loaded file; none for added entries
        std::uint64_t offset = 0;           // data in the loaded file
        std::uint64_t size = 0;
        std::optional<std::vector<std::uint8_t>> data;  // replaced or added
    };

    struct Table {
        std::size_t offset = 0;  // AkFileLUT in the loaded file
        std::size_t size = 0;
        std::size_t id_size = 4;
    };

    // What write() puts after the header, in order.
    struct Piece {
        enum class Kind : std::uint8_t { Original, NewData, Zeros } kind = Kind::Original;
        std::uint64_t offset = 0;  // Original: in the loaded file
        std::uint64_t size = 0;
        std::size_t entry = 0;  // NewData: index in entries_
    };
    using Sink = std::function<void(std::span<const std::uint8_t>)>;

    // `data` is the whole file or its header; `file_size` is the size of the
    // file: entries past its end are errors.
    Package(std::vector<std::uint8_t> data, std::uint64_t file_size);
    void read_languages(std::span<const std::uint8_t> map);
    void read_table(std::span<const std::uint8_t> table, std::size_t table_offset, PackageTable kind);
    std::size_t index_of(const PackageEntry& entry) const;
    bool in_memory() const noexcept { return source_.empty(); }
    std::vector<std::uint8_t> original(std::uint64_t offset, std::uint64_t size) const;
    std::vector<std::uint8_t> plan(std::vector<Piece>& pieces) const;
    void write_pieces(std::span<const std::uint8_t> header, std::span<const Piece> pieces, const Sink& sink) const;
    std::vector<std::uint8_t> write_header(std::vector<std::size_t>& records) const;
    void put_u32(std::vector<std::uint8_t>& out, std::size_t offset, std::uint64_t value) const;
    void append_u32(std::vector<std::uint8_t>& out, std::uint64_t value) const;

    std::vector<std::uint8_t> data_;  // the whole file, or only the header for open()
    std::uint64_t file_size_ = 0;
    std::filesystem::path source_;  // open(): the file the data is read from
    std::filesystem::file_time_type source_time_{};
    std::size_t header_end_ = 0;
    std::size_t sizes_end_ = 0;  // end of the table sizes in the header
    std::size_t languages_offset_ = 0;
    std::size_t languages_size_ = 0;
    std::array<Table, 3> tables_{};
    bool has_externals_ = false;  // older packages have no externals table
    bool restructured_ = false;   // entries were added or removed
    std::uint32_t version_ = 0;
    bool big_endian_ = false;
    std::map<std::uint32_t, std::string> languages_;
    std::vector<PackageEntry> entries_;  // tables in file order, each by id and language
    std::vector<Stored> stored_;         // parallel to entries_
};

}  // namespace wwiser
