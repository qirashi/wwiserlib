#pragma once

#include <wwiser/log.h>
#include <wwiser/node.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace wwiser {

class Names;
class Reader;

struct ParseOptions {
    // Key for banks with an encrypted header (World of Tanks).
    std::optional<std::vector<std::uint8_t>> xorpad{};
    bool search_xorpad = true;  // without a key, look for xorpad.bin next to the bank
};

// Parses one bank. Throws ReaderError, VersionError or Error when the bank
// can't be read; errors inside objects are kept in the tree instead.
std::unique_ptr<Root> parse_bank(std::vector<std::uint8_t> data, std::string filename, std::string path = {},
                                 const ParseOptions& options = {}, const Logger& logger = {});
// A bank from the bytes of a reader, which may keep some of them on disk.
std::unique_ptr<Root> parse_reader(std::unique_ptr<Reader> reader, std::string filename, std::string path = {},
                                   const ParseOptions& options = {}, const Logger& logger = {});
// The DATA payload stays in the file (Reader::disk) and is read from it when
// needed. Before replacing the file, call Reader::load_from_disk.
std::unique_ptr<Root> parse_bank_file(const std::filesystem::path& file, const ParseOptions& options = {},
                                      const Logger& logger = {});
// The bytes of a bank file as parse_bank_file keeps them in memory: without
// the DATA payload, or whole when the payload can't be told apart. For a
// quick look at the other chunks. Throws ReaderError if it can't be read.
std::vector<std::uint8_t> read_bank_without_media(const std::filesystem::path& file, const ParseOptions& options = {});

// Plaintext hypotheses for the bank ID and language in an encrypted BKHD.
struct XorpadHints {
    std::uint32_t bank_id = 0;
    std::uint32_t language_hash = 0;  // v123 and later
    std::uint32_t language_id = 0;    // through v122
    std::optional<std::uint32_t> version;
};

struct XorpadCandidate {
    std::uint32_t version;
    std::vector<std::uint8_t> key;
};

// Tries supported versions for the 24-byte BKHD key. The ID, language and
// standard header flags are hypotheses. Candidates must parse without errors.
std::vector<XorpadCandidate> recover_xorpad(const std::filesystem::path& file, const XorpadHints& hints);
std::vector<XorpadCandidate> recover_xorpad(std::vector<std::uint8_t> data, const XorpadHints& hints);

// How to order banks that share the same id and language.
enum class MultibankMode : std::uint8_t {
    Auto,    // keep all, bigger first
    Manual,  // keep all, as loaded
    First,   // keep the first loaded
    Last,    // keep the last loaded
    Biggest,
    BiggestLast,  // biggest, or last when equal
    Smallest,
};

// A set of loaded banks, like Wwise loading several banks.
// Failures are reported through the logger and the bank is skipped.
class Parser {
public:
    explicit Parser(Logger logger = {}, ParseOptions options = {});

    std::vector<std::string> parse_banks(std::span<const std::filesystem::path> files);
    bool parse_bank(const std::filesystem::path& file);
    bool unload_bank(std::string_view filename);

    std::vector<const Root*> banks(MultibankMode mode = MultibankMode::Auto) const;
    std::vector<std::string> filenames() const;

    // Names used by loaded banks and banks loaded later.
    void set_names(std::shared_ptr<Names> names);

private:
    struct LoadedBank {
        std::string filename;
        std::unique_ptr<Root> root;
        std::size_t size;
    };

    void log(LogLevel level, std::string_view message) const;

    Logger logger_;
    ParseOptions options_;
    std::vector<LoadedBank> banks_;
    std::shared_ptr<Names> names_;
};

// UTF-8 text of a path (std::filesystem::path::string() is lossy on Windows).
std::string path_to_utf8(const std::filesystem::path& path);
std::filesystem::path utf8_to_path(std::string_view text);

}  // namespace wwiser
