#pragma once

#include <wwiser/format.h>

#include <cstdint>

namespace wwiser {

// Enum tables whose values changed between bank versions, selected once
// per bank.
class Defs {
public:
    explicit Defs(std::uint32_t version) noexcept;

    const LutFormatter& curve_scaling() const noexcept { return *curve_scaling_; }
    const LutFormatter& rtpc_type() const noexcept { return *rtpc_type_; }
    const LutFormatter& rtpc_parameter_id() const noexcept { return *rtpc_parameter_id_; }
    const LutFormatter& modulator_prop_id() const noexcept { return *modulator_prop_id_; }
    const LutFormatter& rtpc_accum() const noexcept { return *rtpc_accum_; }
    // Semantic names are stable even when the serialized numeric IDs change.
    std::optional<std::string_view> rtpc_source_name(std::int64_t id) const noexcept {
        return rtpc_type().find(id);
    }
    std::optional<std::string_view> rtpc_accum_name(std::int64_t id) const noexcept {
        return rtpc_accum().find(id);
    }
    const LutFormatter& action_type() const noexcept { return *action_type_; }
    const LutFormatter& source_type() const noexcept { return *source_type_; }
    const LutFormatter& prop_id() const noexcept { return *prop_id_; }
    const LutFormatter& hirc_type() const noexcept { return *hirc_type_; }
    const LutFormatter& builtin_param() const noexcept { return *builtin_param_; }
    const LutFormatter& clip_automation_type() const noexcept { return *clip_automation_type_; }

private:
    const LutFormatter* curve_scaling_;
    const LutFormatter* rtpc_type_;
    const LutFormatter* rtpc_parameter_id_;
    const LutFormatter* modulator_prop_id_;
    const LutFormatter* rtpc_accum_;
    const LutFormatter* action_type_;
    const LutFormatter* source_type_;
    const LutFormatter* prop_id_;
    const LutFormatter* hirc_type_;
    const LutFormatter* builtin_param_;
    const LutFormatter* clip_automation_type_;
};

}  // namespace wwiser
