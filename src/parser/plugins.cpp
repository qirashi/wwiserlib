#include "plugins.h"

#include "../defs/luts.h"

namespace wwiser::detail {

void parse_plugin(Object& obj, std::string name) {
    Field& plugin = obj.u32x(std::move(name)).fmt(luts::AkPluginType_id);
    const auto id = plugin.int_value();
    if (id == -1) {
        return;
    }
    plugin.part(FieldType::U16, "type", 0, 0x000F, &luts::AkPluginType)
        .part(FieldType::U16, "company", 4, 0x03FF, &luts::AkPluginType_company);
}

}  // namespace wwiser::detail
