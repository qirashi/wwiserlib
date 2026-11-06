#include "hirc.h"

#include <algorithm>
#include <array>
#include <format>
#include <optional>
#include <string>

// Engine classes and their virtual methods.
//
// Common inheritance paths:
//   CAkParameterNodeBase : CAkPBIAware, CAkParamNodeStateAware, CAkRTPCSubscriberNode
//     CAkParameterNode : CAkParameterNodeBase      (sounds, containers, music)
//     CAkBus : CAkActiveParent<CAkParameterNodeBase>
//   CAkFxBase : CAkIndexable, CAkFxBaseStateAware  (share sets, audio devices)
//   CAkAction -> CAkActionExcept -> CAkActionActive / CAkActionSetValue

namespace wwiser::detail::hirc {
namespace {

void set_state_aware(HircClass& cls) {
    cls.read_state_chunk = state_aware_read_state_chunk;
}

void set_parameter_node_base(HircClass& cls) {
    set_state_aware(cls);  // CAkParamNodeStateAware::ReadStateChunk calls the same code
    cls.set_aux_params = parameter_node_base_set_aux_params;
    cls.set_adv_settings_params = parameter_node_base_set_adv_settings_params;
}

void set_parameter_node(HircClass& cls) {
    set_parameter_node_base(cls);
    cls.set_initial_params = parameter_node_set_initial_params;
    cls.set_initial_fx_params = parameter_node_set_initial_fx_params;
    cls.set_adv_settings_params = parameter_node_set_adv_settings_params;
    cls.set_initial_metadata_params = parameter_node_set_initial_metadata_params;
}

void set_bus(HircClass& cls) {
    set_parameter_node_base(cls);
    cls.set_initial_params = bus_set_initial_params;
    cls.set_initial_fx_params = bus_set_initial_fx_params;
    cls.set_initial_metadata_params = bus_set_initial_metadata_params;
}

// ------------------------------------------------------------------ actions

namespace action {
constexpr std::string_view Stop = "CAkActionStop";
constexpr std::string_view Pause = "CAkActionPause";
constexpr std::string_view Resume = "CAkActionResume";
constexpr std::string_view Play = "CAkActionPlay";
constexpr std::string_view PlayAndContinue = "CAkActionPlayAndContinue";
constexpr std::string_view Mute = "CAkActionMute";
constexpr std::string_view SetPitch = "CAkActionSetPitch";
constexpr std::string_view SetVolume = "CAkActionSetVolume";
constexpr std::string_view SetLFE = "CAkActionSetLFE";
constexpr std::string_view SetLPF = "CAkActionSetLPF";
constexpr std::string_view SetAkProp = "CAkActionSetAkProp";
constexpr std::string_view UseState = "CAkActionUseState";
constexpr std::string_view SetState = "CAkActionSetState";
constexpr std::string_view SetGameParameter = "CAkActionSetGameParameter";
constexpr std::string_view Event = "CAkActionEvent";
constexpr std::string_view Duck = "CAkActionDuck";
constexpr std::string_view SetSwitch = "CAkActionSetSwitch";
constexpr std::string_view SetRTPC = "CAkActionSetRTPC";
constexpr std::string_view SetFX = "CAkActionSetFX";
constexpr std::string_view BypassFX = "CAkActionBypassFX";
constexpr std::string_view Break = "CAkActionBreak";
constexpr std::string_view Trigger = "CAkActionTrigger";
constexpr std::string_view Seek = "CAkActionSeek";
constexpr std::string_view Release = "CAkActionRelease";
constexpr std::string_view PlayEvent = "CAkActionPlayEvent";
constexpr std::string_view ResetPlaylist = "CAkActionResetPlaylist";
constexpr std::string_view PlayEventUnknown = "CAkActionPlayEventUnknown";
}  // namespace action

struct ActionTypeName {
    std::int64_t type;
    std::string_view name;
};

// Giant switch in CAkAction::Create, v56 and older (type & 0xFF000).
constexpr auto kActionTypes056 = std::to_array<ActionTypeName>({
    {0x01000, action::Stop},
    {0x02000, action::Pause},
    {0x03000, action::Resume},
    {0x04000, action::Play},
    {0x05000, action::PlayAndContinue},
    {0x06000, action::Mute},
    {0x07000, action::Mute},
    {0x08000, action::SetPitch},
    {0x09000, action::SetPitch},
    {0x0A000, action::SetVolume},
    {0x0B000, action::SetVolume},
    {0x0C000, action::SetLFE},
    {0x0D000, action::SetLFE},
    {0x0E000, action::SetLPF},
    {0x0F000, action::SetLPF},
    {0x10000, action::UseState},
    {0x11000, action::UseState},
    {0x12000, action::SetState},
    {0x13000, action::SetGameParameter},
    {0x14000, action::SetGameParameter},
    {0x20000, action::Event},
    {0x30000, action::Event},
    {0x40000, action::Event},
    {0x50000, action::Duck},
    {0x60000, action::SetSwitch},
    {0x61000, action::SetRTPC},
    {0x70000, action::BypassFX},
    {0x80000, action::BypassFX},
    {0x90000, action::Break},
    {0xA0000, action::Trigger},
    {0xB0000, action::Seek},
});

// v62 and newer (type & 0xFF00).
constexpr auto kActionTypes072 = std::to_array<ActionTypeName>({
    {0x0100, action::Stop},
    {0x0200, action::Pause},
    {0x0300, action::Resume},
    {0x0400, action::Play},
    {0x0500, action::PlayAndContinue},  // removed later
    {0x0600, action::Mute},
    {0x0700, action::Mute},
    {0x0800, action::SetAkProp},
    {0x0900, action::SetAkProp},  // AkPropID_Pitch
    {0x0A00, action::SetAkProp},
    {0x0B00, action::SetAkProp},  // Volume / FirstRtpc (v150)
    {0x0C00, action::SetAkProp},
    {0x0D00, action::SetAkProp},  // AkPropID_BusVolume
    {0x0E00, action::SetAkProp},
    {0x0F00, action::SetAkProp},  // AkPropID_LPF
    {0x1000, action::UseState},
    {0x1100, action::UseState},
    {0x1200, action::SetState},
    {0x1300, action::SetGameParameter},
    {0x1400, action::SetGameParameter},
    {0x1500, action::Event},
    {0x1600, action::Event},
    {0x1700, action::Event},  // not in v150
    {0x1900, action::SetSwitch},
    {0x1A00, action::BypassFX},
    {0x1B00, action::BypassFX},
    {0x1C00, action::Break},
    {0x1D00, action::Trigger},
    {0x1E00, action::Seek},
    {0x1F00, action::Release},
    {0x2000, action::SetAkProp},  // AkPropID_HPF
    {0x2100, action::PlayEvent},
    {0x2200, action::ResetPlaylist},
    {0x2300, action::PlayEventUnknown},  // custom versions
    {0x3000, action::SetAkProp},         // AkPropID_HPF
    {0x3100, action::SetFX},
    {0x3200, action::SetFX},
    {0x3300, action::BypassFX},
    {0x3400, action::BypassFX},
    {0x3500, action::BypassFX},
    {0x3600, action::BypassFX},
    {0x3700, action::BypassFX},
});

// v150 reused two types.
constexpr auto kActionTypes150Changes = std::to_array<ActionTypeName>({
    {0x1A00, action::Break},
    {0x1B00, action::Trigger},
});

template <std::size_t N>
std::optional<std::string_view> find_action_name(const std::array<ActionTypeName, N>& table, std::int64_t type) {
    const auto it = std::ranges::find(table, type, &ActionTypeName::type);
    if (it == table.end()) {
        return std::nullopt;
    }
    return it->name;
}

std::optional<std::string_view> action_class_name(std::uint32_t version, std::int64_t action_type) {
    if (version <= 56) {
        return find_action_name(kActionTypes056, action_type & 0xFF000);
    }
    const auto key = action_type & 0xFF00;
    if (version >= 150) {
        if (const auto name = find_action_name(kActionTypes150Changes, key)) {
            return name;
        }
    }
    return find_action_name(kActionTypes072, key);
}

struct ActionMethods {
    ClassMethod params;
    ClassMethod specific_params;
};

// CAkAction_dispatch: SetActionParams and SetActionSpecificParams per class.
ActionMethods action_methods(std::string_view name, std::uint32_t version) {
    using namespace action;
    if (version == 26 && name == SetVolume) {
        return {action_set_value_set_action_params, action_set_ak_prop_set_action_specific_params};
    }
    if (version == 56 && name == UseState) {
        return {action_set_value_set_action_params, action_set_action_specific_params};
    }
    if (version <= 122 && name == Stop) {
        return {action_active_set_action_params, action_set_action_specific_params};
    }

    if (name == Stop)
        return {action_active_set_action_params, action_stop_set_action_specific_params};
    if (name == Pause)
        return {action_active_set_action_params, action_pause_set_action_specific_params};
    if (name == Resume)
        return {action_active_set_action_params, action_resume_set_action_specific_params};
    if (name == ResetPlaylist) {
        return {action_active_set_action_params, action_reset_playlist_set_action_specific_params};
    }
    if (name == Play || name == PlayAndContinue || name == PlayEventUnknown) {
        return {action_play_set_action_params, action_set_action_specific_params};
    }
    if (name == Mute || name == SetPitch || name == SetVolume || name == SetLFE || name == SetLPF) {
        return {action_set_value_set_action_params, action_set_action_specific_params};
    }
    if (name == SetAkProp) {
        return {action_set_value_set_action_params, action_set_ak_prop_set_action_specific_params};
    }
    if (name == SetGameParameter) {
        return {action_set_value_set_action_params, action_set_game_parameter_set_action_specific_params};
    }
    if (name == SetState)
        return {action_set_state_set_action_params, action_set_action_specific_params};
    if (name == SetSwitch)
        return {action_set_switch_set_action_params, action_set_action_specific_params};
    if (name == SetRTPC)
        return {action_set_rtpc_set_action_params, action_set_action_specific_params};
    if (name == SetFX)
        return {action_set_fx_set_action_params, action_set_action_specific_params};
    if (name == BypassFX)
        return {action_bypass_fx_set_action_params, action_set_action_specific_params};
    if (name == Seek)
        return {action_seek_set_action_params, action_set_action_specific_params};
    if (name == Release)
        return {action_release_set_action_params, action_set_action_specific_params};
    if (name == PlayEvent)
        return {action_play_event_set_action_params, action_set_action_specific_params};
    // UseState, Event, Duck, Break, Trigger
    return {action_set_action_params, action_set_action_specific_params};
}

}  // namespace

void HircClass::invoke(ClassMethod method, Object& obj) {
    if (method == nullptr) {
        obj.fail("Callback not set for " + std::string(name));
    }
    method(obj, *this);
}

HircClass create_class(Object& obj, std::string_view name, ClassBase base) {
    HircClass cls{.name = name, .version = obj.root().version()};
    switch (base) {
        case ClassBase::None: break;
        case ClassBase::StateAware: set_state_aware(cls); break;
        case ClassBase::ParameterNode: set_parameter_node(cls); break;
        case ClassBase::Bus: set_bus(cls); break;
    }
    obj.set_name(std::string(name));
    return cls;
}

HircClass create_action(Object& obj, std::int64_t action_type) {
    // CAkAction::Create
    const auto version = obj.root().version();
    const auto name = action_class_name(version, action_type);
    if (!name) {
        obj.fail(std::format("Unknown action type {:05x} ", action_type));
    }
    HircClass cls = create_class(obj, *name, ClassBase::None);
    const auto methods = action_methods(*name, version);
    cls.set_action_params = methods.params;
    cls.set_action_specific_params = methods.specific_params;
    return cls;
}

}  // namespace wwiser::detail::hirc
