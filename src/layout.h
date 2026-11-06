#pragma once

#include <wwiser/node.h>

#include <cstddef>

namespace wwiser::detail {

// Offset in the written bank where the bytes of `node` start, or where the
// insertion `insertion` goes (pass one of them), with all edits applied.
std::size_t written_offset(const Root& bank, const Node* node, const Insertion* insertion);

}  // namespace wwiser::detail
