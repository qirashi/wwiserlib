#pragma once

#include <wwiser/node.h>
#include <wwiser/reader.h>

#include <cstddef>
#include <memory>

namespace wwiser::detail {

// Offset in the written bank where the bytes of `node` start, or where the
// insertion `insertion` goes (pass one of them), with all edits applied.
std::size_t written_offset(const Root& bank, const Node* node, const Insertion* insertion);
// Writes the bank to a Reader while leaving an unedited disk-backed DATA payload on disk.
std::unique_ptr<Reader> write_bank_reader(const Root& bank);

}  // namespace wwiser::detail
