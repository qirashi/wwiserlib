#pragma once

#include <wwiser/node.h>
#include <wwiser/value.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <vector>

// Writes a bank tree back to bytes.
//
// Every field is encoded from its value, gaps and skipped blocks keep their
// bytes, and fields marked as sizes (dwChunkSize, dwSectionSize...) are
// recomputed from what was written, so edits that change sizes (a new .wem
// in DATA, a longer stz) produce a valid bank. An unedited tree gives the
// original file byte for byte. Structural edits kept in the Root (removed
// nodes, inserted bytes) are applied too.

namespace wwiser {

struct WriteStats {
    // Original bytes no node describes (between fields, or after the last
    // field of a bounded object). They are copied as they were.
    std::size_t uncovered_bytes = 0;
};

struct WriteOptions {
    // The header key to write with instead of the one the bank was read with
    // (Reader::xorpad): another key encrypts or re-encrypts the header, an
    // empty one writes it plain. Nothing keeps the bank's own key.
    std::optional<std::span<const std::uint8_t>> xorpad;
};

// Throws Error if the tree can't be written (overlapping fields).
std::vector<std::uint8_t> write_bank(const Root& bank, WriteStats* stats = nullptr);
std::vector<std::uint8_t> write_bank(const Root& bank, const WriteOptions& options, WriteStats* stats = nullptr);
void write_bank_file(const Root& bank, const std::filesystem::path& file);

// Bytes of one node (a HIRC object, a list item...) with its edits, to insert
// elsewhere. Throws Error if the node isn't stored in one piece (an item of a
// prop bundle) or is in the encrypted part of the bank.
std::vector<std::uint8_t> node_bytes(const Node& node);

// Bytes of a value as the bank stores it (its endianness), to build new items.
std::vector<std::uint8_t> encode_field(const Root& bank, FieldType type, const FieldValue& value);

}  // namespace wwiser
