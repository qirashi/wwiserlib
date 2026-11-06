#pragma once

#include <wwiser/node.h>

#include <cstdint>
#include <string>

namespace wwiser::detail {

// Plugin id split into type and company.
// Bits: 16 plugin id, 12 company (assigned by Audiokinetic), 4 type.
void parse_plugin(Object& obj, std::string name = "ulPluginID");

// Size and parameter block of a plugin.
// Known plugins are parsed field by field, others are kept as a gap.
// Plugin id -1 has no block unless `always` is set (old versions).
void parse_plugin_params(Object& obj, std::int64_t plugin_id, std::string size_name, std::string params_name,
                         bool always = false);

}  // namespace wwiser::detail
