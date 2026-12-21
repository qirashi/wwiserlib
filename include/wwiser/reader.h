#pragma once

#include <wwiser/value.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <span>
#include <string>
#include <vector>

namespace wwiser {

// Bytes of a bank left in a file instead of memory (the DATA payload of a
// bank read from disk). They are read from the file when needed; a file
// changed since then is an error, not other bytes.
struct DiskBytes {
    std::size_t offset = 0;  // in the bank
    std::size_t size = 0;
    std::filesystem::path file;
    std::uint64_t file_offset = 0;  // where they start in the file
    std::uintmax_t file_size = 0;   // the file as it was read
    std::filesystem::file_time_type file_time;
};

// Sequential reader over a bank, in memory except the
// bytes it keeps on disk. Numeric reads honor the current endianness and
// the optional xorpad.
class Reader {
public:
    explicit Reader(std::vector<std::uint8_t> data) noexcept;
    // `data` is the bank without the bytes of `disk`.
    Reader(std::vector<std::uint8_t> data, DiskBytes disk);

    std::uint8_t u8();
    std::int8_t s8();
    std::uint16_t u16();
    std::int16_t s16();
    std::uint32_t u32();
    std::int32_t s32();
    std::uint64_t u64();
    std::int64_t s64();
    float f32();
    double d64();
    std::uint32_t u32le();
    std::uint32_t u32be();

    FourCC fourcc();
    std::string str(std::size_t size);  // drops one trailing null
    void gap(std::size_t size);

    void seek(std::size_t offset);
    void skip(std::int64_t bytes);
    std::size_t position() const noexcept { return position_; }
    std::size_t size() const;
    bool eof() const noexcept { return position_ >= total_size(); }

    // Picks endianness by comparing both readings of a size-like value.
    void guess_endian32(std::size_t offset);
    bool big_endian() const noexcept { return big_endian_; }
    void set_big_endian(bool big_endian) noexcept { big_endian_ = big_endian; }

    void set_xorpad(std::vector<std::uint8_t> xorpad) noexcept { xorpad_ = std::move(xorpad); }
    std::span<const std::uint8_t> xorpad() const noexcept { return xorpad_; }

    // Raw bytes of the bank (no xorpad). view() takes bytes in memory only,
    // read() and append_to() also the ones on disk. All throw ReaderError
    // outside the bank. read() and append_to() may run on other threads
    // while load_from_disk() runs; view() and the other calls may not.
    bool in_memory(std::size_t offset, std::size_t size) const noexcept;
    std::span<const std::uint8_t> view(std::size_t offset, std::size_t size) const;
    std::vector<std::uint8_t> read(std::size_t offset, std::size_t size) const;
    void append_to(std::vector<std::uint8_t>& out, std::size_t offset, std::size_t size) const;

    std::optional<DiskBytes> disk() const;
    std::size_t memory_size() const;  // the bytes not on disk
    // True when both readers represent the same bank bytes; bytes kept in the
    // same place on disk are not read.
    bool same_bytes(const Reader& other) const;
    // The same bytes, the ones on disk left there, read from the start; no xorpad.
    std::unique_ptr<Reader> copy() const;
    // Drops bytes in memory that `disk` has (the same bytes, in its file).
    void keep_on_disk(DiskBytes disk);
    // Reads the bytes on disk into memory, so that their file can be replaced.
    void load_from_disk();

private:
    std::span<const std::uint8_t> take(std::size_t size);
    template <class T>
    T read_integer(bool big_endian);
    std::size_t total_size() const noexcept { return data_.size() + (disk_ ? disk_->size : 0); }
    void check_range(std::size_t offset, std::size_t size) const;
    std::size_t memory_index(std::size_t offset) const noexcept;  // of an offset outside disk_
    void append_from_disk(std::vector<std::uint8_t>& out, const DiskBytes& disk, std::size_t offset,
                          std::size_t size) const;

    std::vector<std::uint8_t> data_;
    std::optional<DiskBytes> disk_;
    mutable std::shared_mutex mutex_;  // data_ and disk_ change while copies are read
    std::vector<std::uint8_t> xorpad_;
    std::size_t position_ = 0;
    bool big_endian_ = false;
};

}  // namespace wwiser
