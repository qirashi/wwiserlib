#include <wwiser/errors.h>
#include <wwiser/parser.h>
#include <wwiser/reader.h>

#include <algorithm>
#include <bit>
#include <format>
#include <fstream>
#include <mutex>
#include <type_traits>

namespace wwiser {
namespace {

void check_unchanged(const DiskBytes& disk) {
    std::error_code error;
    const auto size = std::filesystem::file_size(disk.file, error);
    const auto time = error ? std::filesystem::file_time_type{} : std::filesystem::last_write_time(disk.file, error);
    if (error || size != disk.file_size || time != disk.file_time) {
        throw ReaderError(std::format("{} changed on disk after it was read", path_to_utf8(disk.file)));
    }
}

}  // namespace

Reader::Reader(std::vector<std::uint8_t> data) noexcept : data_(std::move(data)) {}

Reader::Reader(std::vector<std::uint8_t> data, DiskBytes disk) : data_(std::move(data)), disk_(std::move(disk)) {
    if (disk_->offset > data_.size()) {
        throw ReaderError(std::format("bytes on disk at 0x{:x} are past the end of the bank", disk_->offset));
    }
}

std::span<const std::uint8_t> Reader::take(std::size_t size) {
    if (size > total_size() - std::min(position_, total_size())) {
        throw ReaderError(std::format("can't read requested 0x{:x} bytes at 0x{:x}", size, position_));
    }
    const auto bytes = view(position_, size);
    position_ += size;
    return bytes;
}

void Reader::check_range(std::size_t offset, std::size_t size) const {
    if (offset > total_size() || size > total_size() - offset) {
        throw ReaderError(std::format("0x{:x} bytes at 0x{:x} are outside the bank", size, offset));
    }
}

std::size_t Reader::memory_index(std::size_t offset) const noexcept {
    return disk_ && offset >= disk_->offset + disk_->size ? offset - disk_->size : offset;
}

bool Reader::in_memory(std::size_t offset, std::size_t size) const noexcept {
    if (offset > total_size() || size > total_size() - offset) {
        return false;
    }
    return !disk_ || size == 0 || offset + size <= disk_->offset || offset >= disk_->offset + disk_->size;
}

std::span<const std::uint8_t> Reader::view(std::size_t offset, std::size_t size) const {
    check_range(offset, size);
    if (size == 0) {
        return {};
    }
    if (!in_memory(offset, size)) {
        throw ReaderError(std::format("0x{:x} bytes at 0x{:x} are kept on disk", size, offset));
    }
    return std::span(data_).subspan(memory_index(offset), size);
}

std::vector<std::uint8_t> Reader::read(std::size_t offset, std::size_t size) const {
    std::vector<std::uint8_t> bytes;
    bytes.reserve(size);
    append_to(bytes, offset, size);
    return bytes;
}

// The parts before, inside and after the bytes on disk.
void Reader::append_to(std::vector<std::uint8_t>& out, std::size_t offset, std::size_t size) const {
    const std::shared_lock lock(mutex_);
    check_range(offset, size);
    const std::size_t end = offset + size;
    const std::size_t disk_start = disk_ ? disk_->offset : end;
    const std::size_t disk_end = disk_ ? disk_->offset + disk_->size : end;
    const auto copy = [this, &out](std::size_t from, std::size_t to) {
        if (from < to) {
            const auto bytes = std::span(data_).subspan(memory_index(from), to - from);
            out.insert(out.end(), bytes.begin(), bytes.end());
        }
    };
    copy(offset, std::min(end, disk_start));
    if (const auto from = std::max(offset, disk_start), to = std::min(end, disk_end); from < to) {
        append_from_disk(out, *disk_, from, to - from);
    }
    copy(std::max(offset, disk_end), end);
}

void Reader::append_from_disk(std::vector<std::uint8_t>& out, const DiskBytes& disk, std::size_t offset,
                              std::size_t size) const {
    check_unchanged(disk);
    std::ifstream stream(disk.file, std::ios::binary);
    if (!stream) {
        throw ReaderError(std::format("can't open {}", path_to_utf8(disk.file)));
    }
    const auto start = out.size();
    out.resize(start + size);
    stream.seekg(static_cast<std::streamoff>(disk.file_offset + (offset - disk.offset)));
    stream.read(reinterpret_cast<char*>(out.data() + start), static_cast<std::streamsize>(size));
    if (!stream) {
        out.resize(start);
        throw ReaderError(std::format("can't read 0x{:x} bytes of {}", size, path_to_utf8(disk.file)));
    }
}

std::size_t Reader::size() const {
    const std::shared_lock lock(mutex_);
    return total_size();
}

std::optional<DiskBytes> Reader::disk() const {
    const std::shared_lock lock(mutex_);
    return disk_;
}

std::size_t Reader::memory_size() const {
    const std::shared_lock lock(mutex_);
    return data_.size();
}

bool Reader::same_bytes(const Reader& other) const {
    if (this == &other) {
        return true;
    }
    std::size_t full_size = 0;
    {
        std::shared_lock lock_a(mutex_, std::defer_lock);
        std::shared_lock lock_b(other.mutex_, std::defer_lock);
        std::lock(lock_a, lock_b);
        full_size = total_size();
        if (full_size != other.total_size()) {
            return false;
        }
        const bool both_memory = !disk_ && !other.disk_;
        const bool same_disk = disk_ && other.disk_ && disk_->offset == other.disk_->offset &&
                               disk_->size == other.disk_->size && disk_->file == other.disk_->file &&
                               disk_->file_offset == other.disk_->file_offset &&
                               disk_->file_size == other.disk_->file_size &&
                               disk_->file_time == other.disk_->file_time;
        if (both_memory || same_disk) {
            return data_ == other.data_;
        }
    }
    return read(0, full_size) == other.read(0, full_size);
}

void Reader::keep_on_disk(DiskBytes disk) {
    const std::unique_lock lock(mutex_);
    if (disk_) {
        throw ReaderError("the bank already keeps bytes on disk");
    }
    check_range(disk.offset, disk.size);
    const auto start = data_.begin() + static_cast<std::ptrdiff_t>(disk.offset);
    data_.erase(start, start + static_cast<std::ptrdiff_t>(disk.size));
    data_.shrink_to_fit();
    disk_ = std::move(disk);
}

std::unique_ptr<Reader> Reader::copy() const {
    const std::shared_lock lock(mutex_);
    if (disk_) {
        return std::make_unique<Reader>(data_, *disk_);
    }
    return std::make_unique<Reader>(data_);
}

void Reader::load_from_disk() {
    std::optional<DiskBytes> snapshot;
    {
        const std::shared_lock lock(mutex_);
        snapshot = disk_;
    }
    if (!snapshot) {
        return;
    }
    std::vector<std::uint8_t> bytes;
    append_from_disk(bytes, *snapshot, snapshot->offset, snapshot->size);
    const std::unique_lock lock(mutex_);
    if (!disk_) {
        return;
    }
    data_.insert(data_.begin() + static_cast<std::ptrdiff_t>(disk_->offset), bytes.begin(), bytes.end());
    disk_.reset();
}

template <class T>
T Reader::read_integer(bool big_endian) {
    using Unsigned = std::make_unsigned_t<T>;
    const std::size_t offset = position_;
    const auto bytes = take(sizeof(T));

    Unsigned value = 0;
    for (std::size_t i = 0; i < sizeof(T); ++i) {
        std::uint8_t byte = bytes[i];
        if (offset + i < xorpad_.size()) {
            byte ^= xorpad_[offset + i];
        }
        const std::size_t shift = big_endian ? (sizeof(T) - 1 - i) * 8 : i * 8;
        value |= static_cast<Unsigned>(static_cast<Unsigned>(byte) << shift);
    }
    return static_cast<T>(value);
}

std::uint8_t Reader::u8() {
    return read_integer<std::uint8_t>(big_endian_);
}
std::int8_t Reader::s8() {
    return read_integer<std::int8_t>(big_endian_);
}
std::uint16_t Reader::u16() {
    return read_integer<std::uint16_t>(big_endian_);
}
std::int16_t Reader::s16() {
    return read_integer<std::int16_t>(big_endian_);
}
std::uint32_t Reader::u32() {
    return read_integer<std::uint32_t>(big_endian_);
}
std::int32_t Reader::s32() {
    return read_integer<std::int32_t>(big_endian_);
}
std::uint64_t Reader::u64() {
    return read_integer<std::uint64_t>(big_endian_);
}
std::int64_t Reader::s64() {
    return read_integer<std::int64_t>(big_endian_);
}
std::uint32_t Reader::u32le() {
    return read_integer<std::uint32_t>(false);
}
std::uint32_t Reader::u32be() {
    return read_integer<std::uint32_t>(true);
}
float Reader::f32() {
    return std::bit_cast<float>(u32());
}
double Reader::d64() {
    return std::bit_cast<double>(u64());
}

FourCC Reader::fourcc() {
    const auto bytes = take(4);
    FourCC tag;
    std::ranges::copy(bytes, tag.bytes.begin());
    return tag;
}

std::string Reader::str(std::size_t size) {
    if (size == 0) {
        return {};
    }
    auto bytes = take(size);
    if (bytes.back() == 0) {
        bytes = bytes.first(bytes.size() - 1);
    }
    return std::string(bytes.begin(), bytes.end());
}

void Reader::gap(std::size_t size) {
    if (size > total_size() - std::min(position_, total_size())) {
        throw ReaderError(std::format("can't skip requested 0x{:x} bytes at 0x{:x}", size, position_));
    }
    position_ += size;
}

void Reader::seek(std::size_t offset) {
    position_ = offset;
}

void Reader::skip(std::int64_t bytes) {
    const auto target = static_cast<std::int64_t>(position_) + bytes;
    if (target < 0) {
        throw ReaderError(std::format("can't skip 0x{:x} bytes at 0x{:x}", bytes, position_));
    }
    position_ = static_cast<std::size_t>(target);
}

void Reader::guess_endian32(std::size_t offset) {
    const std::size_t current = position_;
    seek(offset);
    const auto little = u32le();
    seek(offset);
    const auto big = u32be();
    big_endian_ = little > big;
    seek(current);
}

}  // namespace wwiser
