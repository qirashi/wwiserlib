#pragma once

#include <wwiser/node.h>

#include <filesystem>
#include <ostream>
#include <span>

namespace wwiser {

// Writes banks in the format of `wwiser -d xml`.
void write_xml(std::span<const Root* const> banks, std::ostream& out);
void write_xml_file(std::span<const Root* const> banks, const std::filesystem::path& file);

}  // namespace wwiser
