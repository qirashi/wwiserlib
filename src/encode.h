#pragma once

#include <wwiser/value.h>

#include <cstdint>
#include <vector>

// Field values back to bytes: the reverse of Object::read_value.

namespace wwiser::detail {

// Bytes of a value of a physical field type. Throws Error when the value
// doesn't fit the type. Str gives only the characters (the writer adds the
// null the reader dropped); Gap has no encoding.
std::vector<std::uint8_t> encode_value(FieldType type, const FieldValue& value, bool big_endian);
// The same bytes added to the end of `out`.
void append_value(std::vector<std::uint8_t>& out, FieldType type, const FieldValue& value, bool big_endian);

// The value as the reader would return it: 0xFFFFFFFF in 32-bit unsigned
// fields becomes -1, integers in float fields become doubles.
FieldValue normalize_value(FieldType type, FieldValue value);

// The reader applies the xorpad to values read as numbers (not to fourcc,
// strings with a size or gaps).
bool uses_xorpad(FieldType type) noexcept;

}  // namespace wwiser::detail
