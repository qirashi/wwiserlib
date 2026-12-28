#include <wwiser/errors.h>
#include <wwiser/package.h>
#include <wwiser/parser.h>

#include <algorithm>
#include <atomic>
#include <format>
#include <fstream>
#include <iterator>
#include <string_view>
#include <tuple>
#include <utility>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

namespace wwiser {
namespace {

constexpr std::size_t kHeaderStart = 0x08;  // after "AKPK" and the header size
constexpr std::size_t kEntrySize32 = 0x14;  // AkFileEntry<AkFileID>
constexpr std::size_t kEntrySize64 = 0x18;  // AkFileEntry<AkUInt64>

std::uint32_t u32_at(std::span<const std::uint8_t> data, std::size_t offset, bool big_endian) {
    if (offset > data.size() || data.size() - offset < 4) {
        throw ReaderError(std::format("package: can't read 4 bytes at 0x{:x}", offset));
    }
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        const std::size_t shift = big_endian ? (3 - i) * 8 : i * 8;
        value |= static_cast<std::uint32_t>(data[offset + i]) << shift;
    }
    return value;
}

std::span<const std::uint8_t> sub(std::span<const std::uint8_t> data, std::size_t offset, std::size_t size) {
    if (offset > data.size() || data.size() - offset < size) {
        throw ReaderError(std::format("package: 0x{:x} bytes at 0x{:x} are past the end", size, offset));
    }
    return data.subspan(offset, size);
}

void append_utf8(std::string& text, char32_t code) {
    if (code < 0x80) {
        text += static_cast<char>(code);
    } else if (code < 0x800) {
        text += static_cast<char>(0xC0 | (code >> 6));
        text += static_cast<char>(0x80 | (code & 0x3F));
    } else if (code < 0x10000) {
        text += static_cast<char>(0xE0 | (code >> 12));
        text += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        text += static_cast<char>(0x80 | (code & 0x3F));
    } else {
        text += static_cast<char>(0xF0 | (code >> 18));
        text += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
        text += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
        text += static_cast<char>(0x80 | (code & 0x3F));
    }
}

// Null-terminated UTF-16 (AkOSChar on Windows).
std::string read_utf16(std::span<const std::uint8_t> data, std::size_t offset, bool big_endian) {
    std::string text;
    for (std::size_t i = offset; i + 1 < data.size(); i += 2) {
        char32_t unit = big_endian ? (data[i] << 8 | data[i + 1]) : (data[i + 1] << 8 | data[i]);
        if (unit == 0) {
            break;
        }
        if (unit >= 0xD800 && unit < 0xDC00 && i + 3 < data.size()) {
            const char32_t low = big_endian ? (data[i + 2] << 8 | data[i + 3]) : (data[i + 3] << 8 | data[i + 2]);
            if (low >= 0xDC00 && low < 0xE000) {
                unit = 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00);
                i += 2;
            }
        }
        append_utf8(text, unit);
    }
    return text;
}

// Null-terminated 8-bit string (AkOSChar on other platforms).
std::string read_narrow(std::span<const std::uint8_t> data, std::size_t offset) {
    std::string text;
    for (std::size_t i = offset; i < data.size() && data[i] != 0; ++i) {
        text += static_cast<char>(data[i]);
    }
    return text;
}

// UTF-16 names of ASCII text have a zero byte in each pair.
bool looks_utf16(std::span<const std::uint8_t> data, std::size_t offset, bool big_endian) {
    if (offset + 1 >= data.size()) {
        return false;
    }
    return big_endian ? data[offset] == 0 && data[offset + 1] != 0 : data[offset] != 0 && data[offset + 1] == 0;
}

std::string safe_folder_name(std::string name) {
    std::ranges::replace_if(name, [](char c) { return c == '/' || c == '\\' || c == ':'; }, '_');
    return name;
}

std::vector<std::uint8_t> read_file(const std::filesystem::path& file) {
    std::ifstream stream(file, std::ios::binary | std::ios::ate);
    if (!stream) {
        throw ReaderError(std::format("can't open {}", path_to_utf8(file)));
    }
    std::vector<std::uint8_t> data(static_cast<std::size_t>(stream.tellg()));
    stream.seekg(0);
    stream.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
    if (!stream) {
        throw ReaderError(std::format("can't read {}", path_to_utf8(file)));
    }
    return data;
}

// "AKPK", the header size and the header.
std::vector<std::uint8_t> read_header(const std::filesystem::path& file) {
    std::ifstream stream(file, std::ios::binary);
    if (!stream) {
        throw ReaderError(std::format("can't open {}", path_to_utf8(file)));
    }
    std::vector<std::uint8_t> data(kHeaderStart);
    stream.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
    if (!stream || !std::ranges::equal(std::span(data).first(4), std::string_view("AKPK"))) {
        throw VersionError("not a Wwise file package (AKPK)");
    }
    // the header size is small, so the reading that gives a smaller value has the right endianness
    const auto header_size = std::min(u32_at(data, 0x04, true), u32_at(data, 0x04, false));
    data.resize(kHeaderStart + header_size);
    stream.read(reinterpret_cast<char*>(data.data() + kHeaderStart), static_cast<std::streamsize>(header_size));
    if (!stream) {
        throw ReaderError(std::format("package: {} is cut inside its header", path_to_utf8(file)));
    }
    return data;
}

void write_file(const std::filesystem::path& file, std::span<const std::uint8_t> bytes) {
    std::ofstream stream(file, std::ios::binary);
    stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!stream) {
        throw Error(std::format("can't write {}", path_to_utf8(file)));
    }
}

constexpr std::uint64_t kCopyChunk = std::uint64_t{4} << 20;

std::ifstream open_stream(const std::filesystem::path& file) {
    std::ifstream stream(file, std::ios::binary);
    if (!stream) {
        throw ReaderError(std::format("can't open {}", path_to_utf8(file)));
    }
    return stream;
}

void read_at(std::ifstream& stream, const std::filesystem::path& file, std::uint64_t offset,
             std::span<std::uint8_t> out) {
    stream.seekg(static_cast<std::streamoff>(offset));
    stream.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
    if (!stream) {
        throw ReaderError(
            std::format("package: can't read 0x{:x} bytes at 0x{:x} of {}", out.size(), offset, path_to_utf8(file)));
    }
}

// The same file, also by another spelling of its path.
bool same_file(const std::filesystem::path& a, const std::filesystem::path& b) {
    std::error_code error;
    return std::filesystem::equivalent(a, b, error);
}

std::filesystem::path unique_temp_path(const std::filesystem::path& file) {
    static std::atomic<std::uint64_t> counter{0};
#ifdef _WIN32
    const auto pid = static_cast<std::uint64_t>(_getpid());
#else
    const auto pid = static_cast<std::uint64_t>(getpid());
#endif
    for (;;) {
        auto candidate = file;
        candidate += std::format(".{}.{}.tmp", pid, ++counter);
        std::error_code error;
        if (!std::filesystem::exists(candidate, error)) {
            return candidate;
        }
    }
}

}  // namespace

Package::Package(std::vector<std::uint8_t> data) : Package(std::move(data), 0) {}

// AkFilePackageHeader: tag, header size, version, then the table sizes.
// A file size of 0 means the data is the whole file.
Package::Package(std::vector<std::uint8_t> data, std::uint64_t file_size)
    : data_(std::move(data)), file_size_(file_size == 0 ? data_.size() : file_size) {
    const std::span<const std::uint8_t> bytes(data_);
    if (bytes.size() < 0x18 || !std::ranges::equal(bytes.first(4), std::string_view("AKPK"))) {
        throw VersionError("not a Wwise file package (AKPK)");
    }
    // the header size is small, so the reading that gives a smaller value has the right endianness
    big_endian_ = u32_at(bytes, 0x04, true) < u32_at(bytes, 0x04, false);
    const auto header_size = u32_at(bytes, 0x04, big_endian_);
    version_ = u32_at(bytes, 0x08, big_endian_);
    const auto languages_size = u32_at(bytes, 0x0C, big_endian_);
    const auto banks_size = u32_at(bytes, 0x10, big_endian_);
    const auto sounds_size = u32_at(bytes, 0x14, big_endian_);

    // older packages have no externals table
    std::size_t tables = 0x18;
    std::uint32_t externals_size = 0;
    const std::uint64_t base_tables = std::uint64_t{languages_size} + banks_size + sounds_size;
    if (0x10 + base_tables != header_size) {
        externals_size = u32_at(bytes, 0x18, big_endian_);
        tables = 0x1C;
    }
    if (tables - kHeaderStart + base_tables + externals_size != header_size) {
        throw VersionError(std::format("package: table sizes don't match header size 0x{:x}", header_size));
    }

    header_end_ = kHeaderStart + header_size;
    sizes_end_ = tables;
    has_externals_ = tables == 0x1C;
    languages_offset_ = tables;
    languages_size_ = languages_size;
    read_languages(sub(bytes, tables, languages_size));
    tables += languages_size;
    read_table(sub(bytes, tables, banks_size), tables, PackageTable::Banks);
    tables += banks_size;
    read_table(sub(bytes, tables, sounds_size), tables, PackageTable::Sounds);
    tables += sounds_size;
    read_table(sub(bytes, tables, externals_size), tables, PackageTable::Externals);
}

Package Package::load(const std::filesystem::path& file) {
    return Package(read_file(file));
}

Package Package::open(const std::filesystem::path& file) {
    const auto time = std::filesystem::last_write_time(file);
    const auto size = std::filesystem::file_size(file);
    Package package(read_header(file), size);
    package.source_ = file;
    package.source_time_ = time;
    return package;
}

std::vector<PackageEntry> Package::read_entries(const std::filesystem::path& file) {
    return Package(read_header(file), std::filesystem::file_size(file)).entries();
}

// AkFilePackage language map: count, {offset, id}..., then the names.
// All names have the same width; one ASCII name (usually "sfx") is enough to tell.
void Package::read_languages(std::span<const std::uint8_t> map) {
    if (map.empty()) {
        return;
    }
    const auto count = u32_at(map, 0, big_endian_);
    std::vector<std::pair<std::uint32_t, std::uint32_t>> names;  // id, offset
    bool utf16 = false;
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto offset = u32_at(map, 4 + i * 8, big_endian_);
        const auto id = u32_at(map, 8 + i * 8, big_endian_);
        if (offset >= map.size()) {
            throw ReaderError(std::format("package: language name at 0x{:x} is past the map", offset));
        }
        utf16 = utf16 || looks_utf16(map, offset, big_endian_);
        names.emplace_back(id, offset);
    }
    for (const auto& [id, offset] : names) {
        languages_[id] = utf16 ? read_utf16(map, offset, big_endian_) : read_narrow(map, offset);
    }
}

// AkFileLUT: count, then AkFileEntry {id, uBlockSize, uFileSize, uStartBlock, uLanguageID}.
void Package::read_table(std::span<const std::uint8_t> table, std::size_t table_offset, PackageTable kind) {
    Table& layout = tables_[static_cast<std::size_t>(kind)];
    layout = {table_offset, table.size(), kind == PackageTable::Externals ? std::size_t{8} : std::size_t{4}};
    if (table.empty()) {
        return;
    }
    const auto count = u32_at(table, 0, big_endian_);
    if (count == 0) {
        return;
    }
    const auto entry_size = (table.size() - 4) / count;
    if (entry_size != kEntrySize32 && entry_size != kEntrySize64) {
        throw VersionError(std::format("package: unexpected entry size 0x{:x}", entry_size));
    }
    const std::size_t id_size = entry_size - 0x10;
    layout.id_size = id_size;

    for (std::uint32_t i = 0; i < count; ++i) {
        const std::size_t at = 4 + i * entry_size;
        PackageEntry entry;
        entry.table = kind;
        if (id_size == 8) {
            const std::uint64_t first = u32_at(table, at, big_endian_);
            const std::uint64_t second = u32_at(table, at + 4, big_endian_);
            entry.id = big_endian_ ? (first << 32 | second) : (second << 32 | first);
        } else {
            entry.id = u32_at(table, at, big_endian_);
        }
        entry.block_size = u32_at(table, at + id_size, big_endian_);
        entry.size = u32_at(table, at + id_size + 4, big_endian_);
        const std::uint64_t start_block = u32_at(table, at + id_size + 8, big_endian_);
        entry.language_id = u32_at(table, at + id_size + 12, big_endian_);
        entry.offset = start_block * entry.block_size;
        if (entry.offset > file_size_ || file_size_ - entry.offset < entry.size) {
            throw ReaderError(
                std::format("package: 0x{:x} bytes at 0x{:x} are past the end", entry.size, entry.offset));
        }
        entries_.push_back(entry);
        stored_.push_back({table_offset + at, entry.offset, entry.size, std::nullopt});
    }
}

std::vector<PackageEntry> Package::entries(PackageTable table) const {
    std::vector<PackageEntry> result;
    std::ranges::copy_if(entries_, std::back_inserter(result),
                         [table](const PackageEntry& entry) { return entry.table == table; });
    return result;
}

const PackageEntry* Package::find(PackageTable table, std::uint64_t id, std::optional<std::uint32_t> language) const {
    const auto it = std::ranges::find_if(entries_, [&](const PackageEntry& entry) {
        return entry.table == table && entry.id == id && (!language || entry.language_id == *language);
    });
    return it == entries_.end() ? nullptr : &*it;
}

std::size_t Package::index_of(const PackageEntry& entry) const {
    const auto it = std::ranges::find_if(entries_, [&entry](const PackageEntry& other) {
        return other.table == entry.table && other.id == entry.id && other.language_id == entry.language_id;
    });
    if (it == entries_.end()) {
        throw Error(std::format("package: no entry {}", entry.id));
    }
    return static_cast<std::size_t>(it - entries_.begin());
}

std::vector<std::uint8_t> Package::bytes(const PackageEntry& entry) const {
    const Stored& stored = stored_[index_of(entry)];
    if (stored.data) {
        return *stored.data;
    }
    return original(stored.offset, stored.size);
}

std::vector<std::uint8_t> Package::original(std::uint64_t offset, std::uint64_t size) const {
    if (in_memory()) {
        const auto bytes = sub(data_, offset, size);
        return {bytes.begin(), bytes.end()};
    }
    check_source();
    std::vector<std::uint8_t> out(size);
    auto stream = open_stream(source_);
    read_at(stream, source_, offset, out);
    return out;
}

// The offsets of an opened package are only right for its file as it was.
void Package::check_source() const {
    if (in_memory()) {
        return;
    }
    std::error_code error;
    const auto size = std::filesystem::file_size(source_, error);
    const bool same = !error && size == file_size_ && std::filesystem::last_write_time(source_, error) == source_time_;
    if (!same || error) {
        throw ReaderError(std::format("package: {} was changed since it was opened", path_to_utf8(source_)));
    }
}

bool Package::replace(PackageTable table, std::uint64_t id, std::vector<std::uint8_t> data,
                      std::optional<std::uint32_t> language) {
    const PackageEntry* entry = find(table, id, language);
    if (!entry) {
        return false;
    }
    const auto index = static_cast<std::size_t>(entry - entries_.data());
    entries_[index].size = data.size();
    stored_[index].data = std::move(data);
    return true;
}

bool Package::add(PackageTable table, std::uint64_t id, std::vector<std::uint8_t> data, std::uint32_t language,
                  std::optional<std::uint32_t> block_size) {
    if (table == PackageTable::Externals && !has_externals_) {
        throw Error("package: this version has no externals table");
    }
    if (!languages_.empty() && !languages_.contains(language)) {
        throw Error(std::format("package: no language {} in the language map", language));
    }
    if (tables_[static_cast<std::size_t>(table)].id_size == 4 && id > 0xFFFFFFFF) {
        throw Error(std::format("package: id {} doesn't fit a 32-bit table", id));
    }
    if (block_size == 0u) {
        throw Error("package: block size can't be 0");
    }
    if (find(table, id, language)) {
        return false;
    }

    const auto key = [](const PackageEntry& entry) { return std::tuple(entry.table, entry.id, entry.language_id); };
    PackageEntry entry{table, id, language, 1, 0, data.size()};
    if (block_size) {
        entry.block_size = *block_size;
    } else if (const auto same = std::ranges::find(entries_, table, &PackageEntry::table); same != entries_.end()) {
        entry.block_size = same->block_size;
    }
    const auto at = std::ranges::upper_bound(entries_, key(entry), {}, key) - entries_.begin();
    entries_.insert(entries_.begin() + at, entry);
    stored_.insert(stored_.begin() + at, Stored{std::nullopt, 0, 0, std::move(data)});
    restructured_ = true;
    return true;
}

bool Package::remove(PackageTable table, std::uint64_t id, std::optional<std::uint32_t> language) {
    const PackageEntry* entry = find(table, id, language);
    if (!entry) {
        return false;
    }
    const auto index = entry - entries_.data();
    entries_.erase(entries_.begin() + index);
    stored_.erase(stored_.begin() + index);
    restructured_ = true;
    return true;
}

bool Package::edited() const noexcept {
    return restructured_ || std::ranges::any_of(stored_, [](const Stored& stored) { return stored.data.has_value(); });
}

void Package::put_u32(std::vector<std::uint8_t>& out, std::size_t offset, std::uint64_t value) const {
    if (value > 0xFFFFFFFF) {
        throw Error(std::format("package: 0x{:x} doesn't fit a 32-bit field", value));
    }
    for (std::size_t i = 0; i < 4; ++i) {
        const std::size_t shift = big_endian_ ? (3 - i) * 8 : i * 8;
        out[offset + i] = static_cast<std::uint8_t>(value >> shift);
    }
}

void Package::append_u32(std::vector<std::uint8_t>& out, std::uint64_t value) const {
    out.resize(out.size() + 4);
    put_u32(out, out.size() - 4, value);
}

// The header and the record of each entry in it. Without added or removed
// entries it's the original header; otherwise the tables are written again
// (sizes and start blocks are patched later).
std::vector<std::uint8_t> Package::write_header(std::vector<std::size_t>& records) const {
    records.clear();
    if (!restructured_) {
        for (const Stored& stored : stored_) {
            records.push_back(*stored.record);
        }
        return {data_.begin(), data_.begin() + static_cast<std::ptrdiff_t>(header_end_)};
    }

    std::vector<std::uint8_t> out(data_.begin(), data_.begin() + static_cast<std::ptrdiff_t>(sizes_end_));
    const auto languages = sub(data_, languages_offset_, languages_size_);
    out.insert(out.end(), languages.begin(), languages.end());
    std::array<std::size_t, 3> table_sizes{};
    for (std::size_t kind = 0; kind < tables_.size(); ++kind) {
        const auto table = static_cast<PackageTable>(kind);
        const auto count = std::ranges::count(entries_, table, &PackageEntry::table);
        if (count == 0 && tables_[kind].size == 0) {
            continue;  // a table that had no bytes stays so
        }
        const auto start = out.size();
        append_u32(out, static_cast<std::uint64_t>(count));
        for (const PackageEntry& entry : entries_) {
            if (entry.table != table) {
                continue;
            }
            records.push_back(out.size());
            if (tables_[kind].id_size == 8) {
                const auto high = entry.id >> 32;
                const auto low = entry.id & 0xFFFFFFFF;
                append_u32(out, big_endian_ ? high : low);
                append_u32(out, big_endian_ ? low : high);
            } else {
                append_u32(out, entry.id);
            }
            append_u32(out, entry.block_size);
            append_u32(out, 0);  // uFileSize
            append_u32(out, 0);  // uStartBlock
            append_u32(out, entry.language_id);
        }
        table_sizes[kind] = out.size() - start;
    }
    put_u32(out, 0x04, out.size() - kHeaderStart);
    put_u32(out, 0x10, table_sizes[0]);
    put_u32(out, 0x14, table_sizes[1]);
    if (has_externals_) {
        put_u32(out, 0x18, table_sizes[2]);
    }
    return out;
}

// Data in the original order, added entries last. Entries that shared data
// keep sharing it, and each entry starts at a multiple of its block size
// (uStartBlock). Bytes between entries are kept unless entries were added or
// removed (they could be the data of a removed entry). Returns the header
// with the sizes and start blocks set; `pieces` is what follows it.
std::vector<std::uint8_t> Package::plan(std::vector<Piece>& pieces) const {
    std::vector<std::size_t> order(entries_.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        order[i] = i;
    }
    std::ranges::stable_sort(
        order, {}, [this](std::size_t i) { return std::pair(!stored_[i].record.has_value(), stored_[i].offset); });

    std::vector<std::size_t> records;
    auto header = write_header(records);
    const bool keep_gaps = !restructured_;
    std::uint64_t cursor = header_end_;                                       // original bytes up to here are written
    std::uint64_t size = header.size();                                       // of the new file so far
    std::map<std::pair<std::uint64_t, std::uint64_t>, std::uint64_t> shared;  // original data -> new offset
    std::vector<std::uint64_t> offsets(entries_.size());
    pieces.clear();
    const auto add = [&](const Piece& piece) {
        if (piece.size > 0) {
            size += piece.size;
            pieces.push_back(piece);
        }
    };
    for (const std::size_t i : order) {
        const Stored& stored = stored_[i];
        const std::pair original{stored.offset, stored.size};
        if (!stored.data) {
            if (const auto it = shared.find(original); it != shared.end()) {
                offsets[i] = it->second;
                continue;
            }
        }
        if (keep_gaps && stored.offset > cursor) {
            add({Piece::Kind::Original, cursor, stored.offset - cursor});
        }
        const std::uint64_t block = std::max<std::uint32_t>(entries_[i].block_size, 1);
        add({Piece::Kind::Zeros, 0, (size + block - 1) / block * block - size});
        offsets[i] = size;
        if (stored.data) {
            add({Piece::Kind::NewData, 0, stored.data->size(), i});
        } else {
            add({Piece::Kind::Original, stored.offset, stored.size});
            shared[original] = offsets[i];
        }
        if (stored.record) {
            cursor = std::max<std::uint64_t>(cursor, stored.offset + stored.size);
        }
    }
    if (keep_gaps && cursor < file_size_) {
        add({Piece::Kind::Original, cursor, file_size_ - cursor});
    }

    for (std::size_t i = 0; i < entries_.size(); ++i) {
        const std::size_t id_size = tables_[static_cast<std::size_t>(entries_[i].table)].id_size;
        const std::uint64_t block = std::max<std::uint32_t>(entries_[i].block_size, 1);
        put_u32(header, records[i] + id_size + 4, entries_[i].size);
        put_u32(header, records[i] + id_size + 8, offsets[i] / block);
    }
    return header;
}

// The header and the pieces in order. The original bytes of an opened
// package are read from its file a chunk at a time.
void Package::write_pieces(std::span<const std::uint8_t> header, std::span<const Piece> pieces,
                           const Sink& sink) const {
    sink(header);
    std::optional<std::ifstream> stream;
    std::vector<std::uint8_t> buffer;
    for (const Piece& piece : pieces) {
        switch (piece.kind) {
            case Piece::Kind::NewData: sink(*stored_[piece.entry].data); break;
            case Piece::Kind::Zeros:
                buffer.assign(piece.size, 0);
                sink(buffer);
                break;
            case Piece::Kind::Original:
                if (in_memory()) {
                    sink(sub(data_, piece.offset, piece.size));
                    break;
                }
                if (!stream) {
                    check_source();
                    stream = open_stream(source_);
                }
                for (std::uint64_t done = 0; done < piece.size;) {
                    buffer.resize(std::min(kCopyChunk, piece.size - done));
                    read_at(*stream, source_, piece.offset + done, buffer);
                    sink(buffer);
                    done += buffer.size();
                }
                break;
        }
    }
}

std::vector<std::uint8_t> Package::write() const {
    std::vector<Piece> pieces;
    const auto header = plan(pieces);
    std::vector<std::uint8_t> out;
    write_pieces(header, pieces,
                 [&out](std::span<const std::uint8_t> bytes) { out.insert(out.end(), bytes.begin(), bytes.end()); });
    return out;
}

void Package::load_from_disk() {
    if (in_memory()) {
        return;
    }
    check_source();
    data_ = read_file(source_);
    source_.clear();
    source_time_ = {};
}

void Package::write_to(const std::filesystem::path& file) const {
    std::vector<Piece> pieces;
    const auto header = plan(pieces);
    std::ofstream stream(file, std::ios::binary | std::ios::trunc);
    if (!stream) {
        throw Error(std::format("can't create {}", path_to_utf8(file)));
    }
    write_pieces(header, pieces, [&stream](std::span<const std::uint8_t> bytes) {
        stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    });
    stream.close();
    if (!stream) {
        throw Error(std::format("can't write {}", path_to_utf8(file)));
    }
}

void Package::commit_temp(const std::filesystem::path& temp, const std::filesystem::path& file) {
    Package reloaded = open(temp);
    std::filesystem::rename(temp, file);
    reloaded.source_ = file;
    std::error_code error;
    if (const auto time = std::filesystem::last_write_time(file, error); !error) {
        reloaded.source_time_ = time;
    }
    *this = std::move(reloaded);
}

void Package::save(const std::filesystem::path& file) {
    const auto temp = unique_temp_path(file);
    bool renamed = false;
    try {
        write_to(temp);
        const bool own_file = !in_memory() && same_file(file, source_);
        if (own_file) {
            commit_temp(temp, file);
            renamed = true;
        } else {
            std::filesystem::rename(temp, file);
            renamed = true;
        }
    } catch (...) {
        if (!renamed) {
            std::error_code ignored;
            std::filesystem::remove(temp, ignored);
        }
        throw;
    }
}

std::filesystem::path Package::entry_path(const PackageEntry& entry) const {
    const auto file = std::to_string(entry.id) + (entry.table == PackageTable::Banks ? ".bnk" : ".wem");
    const auto language = languages_.find(entry.language_id);
    if (language == languages_.end() || language->second.empty() || language->second == "sfx") {
        return file;
    }
    return utf8_to_path(safe_folder_name(language->second)) / file;
}

std::size_t Package::extract(const std::filesystem::path& dir) const {
    for (const PackageEntry& entry : entries_) {
        const auto file = dir / entry_path(entry);
        std::filesystem::create_directories(file.parent_path());
        write_file(file, bytes(entry));
    }
    return entries_.size();
}

}  // namespace wwiser
