#include "chunks.h"

#include <wwiser/errors.h>
#include <wwiser/parser.h>
#include <wwiser/reader.h>
#include <wwiser/versions.h>

#include <algorithm>
#include <array>
#include <format>
#include <fstream>
#include <optional>
#include <span>

namespace wwiser {
namespace {

constexpr std::uint32_t kAkbkMaxVersion = 14;
constexpr FourCC kAkbk = FourCC::from("AKBK");
constexpr FourCC kBkhd = FourCC::from("BKHD");

void log_message(const Logger& logger, LogLevel level, std::string_view message) {
    if (logger) {
        logger(level, message);
    }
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

constexpr FourCC kData = FourCC::from("DATA");
constexpr std::uint32_t kOldDataMaxVersion = 26;  // DATA holds the media index too (process_data_chunk)
constexpr std::size_t kChunkHeaderSize = 8;

std::uint32_t u32_at(std::span<const std::uint8_t> bytes, std::size_t offset, bool big_endian) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        const std::size_t shift = big_endian ? (3 - i) * 8 : i * 8;
        value |= std::uint32_t{bytes[offset + i]} << shift;
    }
    return value;
}

// Encrypted headers (LIMBO demo, World of Tanks) need the game's xorpad:
// 32b 0, 32b 0, then 4 x 32b keys in the bank's endianness. It is
// options.xorpad, else xorpad.bin in the folder of the bank.
std::optional<std::vector<std::uint8_t>> find_xorpad(const std::string& bank_folder, const ParseOptions& options) {
    if (options.xorpad) {
        return *options.xorpad;
    }
    if (!options.search_xorpad) {
        return std::nullopt;
    }
    const auto file =
        bank_folder.empty() ? std::filesystem::path("xorpad.bin") : utf8_to_path(bank_folder) / "xorpad.bin";
    try {
        return read_file(file);
    } catch (const ReaderError&) {
        return std::nullopt;  // the parser rejects the bank with VersionError
    }
}

struct HeaderVersion {
    std::uint32_t version = 0;
    std::size_t encrypted = 0;  // bytes the xorpad covers
};

// The version in BKHD, decrypted like check_header does.
std::optional<HeaderVersion> header_version(std::span<std::uint8_t> header, bool big_endian,
                                            const std::filesystem::path& file, const ParseOptions& options) {
    constexpr std::size_t kVersionOffset = kChunkHeaderSize;
    const auto raw = u32_at(header, kVersionOffset, big_endian);
    if ((raw & 0x0FFFF000u) == 0) {
        return HeaderVersion{raw, 0};
    }
    const auto xorpad = find_xorpad(path_to_utf8(file.parent_path()), options);
    if (!xorpad || xorpad->size() < kVersionOffset + 4) {
        return std::nullopt;
    }
    for (std::size_t i = kVersionOffset; i < kVersionOffset + 4; ++i) {
        header[i] ^= (*xorpad)[i];
    }
    return HeaderVersion{u32_at(header, kVersionOffset, big_endian), xorpad->size()};
}

// Where the DATA payload of a bank file lies, if the bank can be read
// without it: the parser skips the payload, the .wem are read from the file
// when needed. Ancient banks keep the media index in DATA, custom ones have
// no plain version: they are read whole.
std::optional<DiskBytes> media_payload(std::ifstream& stream, const std::filesystem::path& file,
                                       std::uintmax_t file_size, const ParseOptions& options) {
    std::array<std::uint8_t, kChunkHeaderSize + 4> header{};
    stream.read(reinterpret_cast<char*>(header.data()), static_cast<std::streamsize>(header.size()));
    if (!stream || !std::equal(kBkhd.bytes.begin(), kBkhd.bytes.end(), header.begin())) {
        return std::nullopt;
    }
    // the chunk size is small, so the reading that gives a smaller value has the right endianness (guess_endian32)
    const bool big_endian = u32_at(header, 4, false) > u32_at(header, 4, true);
    const auto version = header_version(header, big_endian, file, options);
    if (!version || !is_known_bank_version(version->version) || version->version <= kOldDataMaxVersion) {
        return std::nullopt;
    }
    std::array<std::uint8_t, kChunkHeaderSize> chunk{};
    for (std::uint64_t position = 0; position + kChunkHeaderSize <= file_size;) {
        stream.seekg(static_cast<std::streamoff>(position));
        stream.read(reinterpret_cast<char*>(chunk.data()), static_cast<std::streamsize>(chunk.size()));
        if (!stream || (position > 0 && position < version->encrypted)) {
            return std::nullopt;  // a chunk header under the xorpad: only the parser reads it right
        }
        const std::uint64_t start = position + kChunkHeaderSize;
        const std::uint64_t size = u32_at(chunk, 4, big_endian);
        if (size > file_size - start) {
            return std::nullopt;  // cut: the parser tells where
        }
        if (std::equal(kData.bytes.begin(), kData.bytes.end(), chunk.begin())) {
            if (size == 0) {
                return std::nullopt;
            }
            return DiskBytes{static_cast<std::size_t>(start),  static_cast<std::size_t>(size), file, start, file_size,
                             std::filesystem::file_time_type{}};
        }
        position = start + size;
    }
    return std::nullopt;
}

void read_part(std::ifstream& stream, const std::filesystem::path& file, std::uint64_t offset,
               std::span<std::uint8_t> out) {
    stream.seekg(static_cast<std::streamoff>(offset));
    stream.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
    if (!stream) {
        throw ReaderError(std::format("can't read {}", path_to_utf8(file)));
    }
}

// A bank file in memory without its DATA payload, if it has one; else whole.
struct BankFileBytes {
    std::vector<std::uint8_t> data;
    std::optional<DiskBytes> disk;  // the payload
};

BankFileBytes bank_file_bytes(const std::filesystem::path& file, const ParseOptions& options) {
    std::error_code error;
    const auto file_size = std::filesystem::file_size(file, error);
    const auto file_time = error ? std::filesystem::file_time_type{} : std::filesystem::last_write_time(file, error);
    std::ifstream stream(file, std::ios::binary);
    if (error || !stream) {
        throw ReaderError(std::format("can't open {}", path_to_utf8(file)));
    }
    auto disk = media_payload(stream, file, file_size, options);
    stream.clear();
    if (!disk) {
        std::vector<std::uint8_t> data(static_cast<std::size_t>(file_size));
        read_part(stream, file, 0, data);
        return {std::move(data), std::nullopt};
    }
    disk->file_time = file_time;
    const auto after = disk->offset + disk->size;
    std::vector<std::uint8_t> data(static_cast<std::size_t>(file_size) - disk->size);
    read_part(stream, file, 0, std::span(data).first(disk->offset));
    read_part(stream, file, after, std::span(data).subspan(disk->offset));
    return {std::move(data), std::move(disk)};
}

std::unique_ptr<Reader> read_bank_file(const std::filesystem::path& file, const ParseOptions& options) {
    auto bytes = bank_file_bytes(file, options);
    if (!bytes.disk) {
        return std::make_unique<Reader>(std::move(bytes.data));
    }
    return std::make_unique<Reader>(std::move(bytes.data), std::move(*bytes.disk));
}

std::vector<std::uint8_t> load_xorpad(const Root& root, const ParseOptions& options, std::size_t version_end) {
    auto xorpad = find_xorpad(root.path(), options);
    if (!xorpad) {
        throw XorpadError("encrypted bank version (needs xorpad.bin)");
    }
    if (xorpad->size() < version_end) {
        throw XorpadError("xorpad.bin is too short for the encrypted bank version");
    }
    return std::move(*xorpad);
}

void warn_unknown_version(std::uint32_t version, const Logger& logger) {
    if (version <= kAncientVersionMax) {
        log_message(
            logger, LogLevel::Warning,
            std::format("parser: support for version {} is incomplete and may output errors (can't fix)", version));
    } else {
        log_message(logger, LogLevel::Warning,
                    std::format("parser: unknown bank version {}, may output errors (report)", version));
    }
}

// Validates the bank and detects its version; leaves the reader where it was.
std::uint32_t check_header(Reader& reader, Root& root, const ParseOptions& options, const Logger& logger) {
    const auto start = reader.position();

    FourCC tag = reader.fourcc();
    if (tag == kAkbk) {
        // very early versions have a mini header before BKHD
        reader.u32();
        reader.u32();
        reader.guess_endian32(0x10);
        tag = reader.fourcc();
    }
    if (tag != kBkhd) {
        throw VersionError(std::format("{} is not a valid Wwise bank", root.filename()));
    }
    reader.u32();  // chunk size

    auto version = reader.u32();
    if (version == 0 || version == 1) {
        reader.u32();
        version = reader.u32();  // actual version in very early banks
    }

    if (const auto custom = custom_bank_version(version)) {
        version = *custom;
        root.set_custom(true);
    }
    if ((version & 0xFFFF0000u) == 0x80000000u) {
        log_message(logger, LogLevel::Warning,
                    std::format("parser: unknown custom version {:x}, may output errors (report)", version));
        version &= 0x0000FFFFu;
        root.set_custom(true);
    }
    if ((version & 0x0FFFF000u) != 0) {
        reader.set_xorpad(load_xorpad(root, options, reader.position()));
        reader.skip(-4);
        version = reader.u32();
        if ((version & 0x0FFFF000u) != 0) {
            throw XorpadError("xorpad.bin did not decode the encrypted bank version");
        }
    }

    root.set_version(version);
    if (!is_known_bank_version(version)) {
        warn_unknown_version(version, logger);
    }

    reader.seek(start);
    return version;
}

}  // namespace

std::unique_ptr<Root> parse_reader(std::unique_ptr<Reader> reader, std::string filename, std::string path,
                                   const ParseOptions& options, const Logger& logger) {
    reader->guess_endian32(0x04);
    auto root = std::make_unique<Root>(std::move(reader), std::move(filename), std::move(path));
    Reader& r = root->reader();

    const auto version = check_header(r, *root, options, logger);
    try {
        if (version <= kAkbkMaxVersion) {
            detail::parse_akbk_chunk(root->node("chunk"));
        }
        while (!r.eof()) {
            detail::parse_chunk(root->node("chunk"));
        }
    } catch (const Error& error) {
        if (!r.xorpad().empty()) {
            throw XorpadError(std::format("could not read the encrypted bank with xorpad.bin: {}", error.what()));
        }
        throw;
    }
    root->shrink_children();
    return root;
}

std::unique_ptr<Root> parse_bank(std::vector<std::uint8_t> data, std::string filename, std::string path,
                                 const ParseOptions& options, const Logger& logger) {
    return parse_reader(std::make_unique<Reader>(std::move(data)), std::move(filename), std::move(path), options,
                        logger);
}

std::vector<std::uint8_t> read_bank_without_media(const std::filesystem::path& file, const ParseOptions& options) {
    return bank_file_bytes(file, options).data;
}

std::unique_ptr<Root> parse_bank_file(const std::filesystem::path& file, const ParseOptions& options,
                                      const Logger& logger) {
    return parse_reader(read_bank_file(file, options), path_to_utf8(file.filename()), path_to_utf8(file.parent_path()),
                        options, logger);
}

namespace {

constexpr std::size_t kXorpadSize = kChunkHeaderSize + 4 * sizeof(std::uint32_t);

template <class Parse>
std::vector<XorpadCandidate> xorpad_candidates(std::span<const std::uint8_t> header, const XorpadHints& hints,
                                               const Parse& parse) {
    std::vector<XorpadCandidate> candidates;
    if (header.size() < kXorpadSize || !std::equal(kBkhd.bytes.begin(), kBkhd.bytes.end(), header.begin())) {
        return candidates;
    }
    const bool big_endian = u32_at(header, 4, false) > u32_at(header, 4, true);
    if (u32_at(header, 4, big_endian) < kXorpadSize - kChunkHeaderSize ||
        (u32_at(header, kChunkHeaderSize, big_endian) & 0x0FFFF000u) == 0) {
        return candidates;
    }

    for (const auto version : known_bank_versions()) {
        if (version <= kOldDataMaxVersion || (hints.version && *hints.version != version)) {
            continue;
        }
        // Feedback and unused flags are normally zero. Newer headers store
        // the data alignment in this word (16 for the standard layout).
        const std::array words{version, hints.bank_id, version <= 122 ? hints.language_id : hints.language_hash,
                               version >= 135 ? 16u : 0u};
        std::vector<std::uint8_t> key(kXorpadSize);
        for (std::size_t offset = kChunkHeaderSize; offset < key.size(); ++offset) {
            const auto index = offset - kChunkHeaderSize;
            const auto byte = index % sizeof(std::uint32_t);
            const auto shift = (big_endian ? sizeof(std::uint32_t) - 1 - byte : byte) * 8;
            key[offset] = header[offset] ^ static_cast<std::uint8_t>(words[index / sizeof(std::uint32_t)] >> shift);
        }
        ParseOptions options{.xorpad = std::move(key), .search_xorpad = false};
        try {
            const auto bank = parse(options);
            if (bank->error_count() == 0 && bank->children().size() > 1) {
                candidates.push_back({version, std::move(*options.xorpad)});
            }
        } catch (const Error&) {
            // This version does not describe the bank.
        }
    }
    return candidates;
}

}  // namespace

std::vector<XorpadCandidate> recover_xorpad(const std::filesystem::path& file, const XorpadHints& hints) {
    std::ifstream stream(file, std::ios::binary);
    std::array<std::uint8_t, kXorpadSize> header{};
    stream.read(reinterpret_cast<char*>(header.data()), static_cast<std::streamsize>(header.size()));
    if (!stream) {
        return {};
    }
    return xorpad_candidates(header, hints,
                             [&](const ParseOptions& options) { return parse_bank_file(file, options); });
}

std::vector<XorpadCandidate> recover_xorpad(std::vector<std::uint8_t> data, const XorpadHints& hints) {
    const Reader source(std::move(data));
    if (source.size() < kXorpadSize) {
        return {};
    }
    return xorpad_candidates(source.view(0, kXorpadSize), hints, [&](const ParseOptions& options) {
        return parse_reader(source.copy(), "bank.bnk", {}, options);
    });
}

}  // namespace wwiser
