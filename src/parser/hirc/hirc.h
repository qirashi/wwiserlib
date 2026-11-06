#pragma once

#include <wwiser/node.h>

#include <cstdint>
#include <string_view>

// HIRC objects. Internal.
//
// Every reader follows one SDK function and keeps its version branches.
// The comment above each function names it.

namespace wwiser::detail::hirc {

struct HircClass;
using ClassMethod = void (*)(Object&, HircClass&);

// Base class of a HIRC object; selects its virtual methods.
enum class ClassBase : std::uint8_t {
    None,           // CAkIndexable: no virtual reads
    StateAware,     // CAkStateAware
    ParameterNode,  // CAkParameterNode (sounds, containers, music)
    Bus,            // CAkBus
};

// The engine class being read. Shared parts of the bank layout depend on the
// concrete class, so the readers get these callbacks instead of emulating
// inheritance.
struct HircClass {
    std::string_view name;
    std::uint32_t version = 0;

    ClassMethod set_initial_params = nullptr;           // _vptr$CAkIndexable + 70
    ClassMethod set_initial_fx_params = nullptr;        // _vptr$CAkIndexable + 71
    ClassMethod set_initial_metadata_params = nullptr;  // _vptr$IAkEffectSlotsOwner + 71
    ClassMethod set_aux_params = nullptr;               // _vptr$CAkIndexable + 72
    ClassMethod set_adv_settings_params = nullptr;      // _vptr$CAkIndexable + 73
    ClassMethod read_state_chunk = nullptr;             // _vptr$CAkStateAware + 14
    ClassMethod set_action_params = nullptr;            // _vptr$CAkIndexable + 9
    ClassMethod set_action_specific_params = nullptr;   // _vptr$CAkIndexable + 10

    bool is_environmental = false;  // CAkBus v49-65, read before SetInitialFxParams

    // Calls a virtual method; an unset one is a parse error.
    void invoke(ClassMethod method, Object& obj);
};

// CAk*::Create: names the object and sets the methods of its base class.
HircClass create_class(Object& obj, std::string_view name, ClassBase base);

// CAkAction::Create: the action class depends on the action type.
HircClass create_action(Object& obj, std::int64_t action_type);

// ------------------------------------------------------------------ common.cpp

void parse_rtpc_graph(Object& obj, std::string name = "pRTPCMgr");
void prop_bundle_float_u16(Object& obj);  // AkPropBundle<float,unsigned short>
void prop_bundle_float(Object& obj);      // AkPropBundle<float>
void prop_bundle_values(Object& obj, bool modulator = false);
void prop_bundle_ranged(Object& obj, bool modulator = false);
void load_source(Object& obj, HircClass& cls, bool subnode = false);
void set_node_base_params(Object& obj, HircClass& cls);
void set_positioning_params(Object& obj, HircClass& cls);
void set_children(Object& obj, HircClass& cls);
void state_aware_read_state_chunk(Object& obj, HircClass& cls);
void parameter_node_base_read_state_chunk(Object& obj, HircClass& cls);
void read_old_state_items(Object& state_chunk);  // inline state chunk of v52 and older
void read_feedback_info(Object& obj, HircClass& cls);
void set_initial_rtpc(Object& obj, HircClass& cls, bool modulator = false);
void effect_slots_set_initial_values(Object& obj, HircClass& cls);

// Virtual methods of CAkParameterNodeBase / CAkParameterNode.
void parameter_node_base_set_aux_params(Object& obj, HircClass& cls);
void parameter_node_base_set_adv_settings_params(Object& obj, HircClass& cls);
void parameter_node_set_adv_settings_params(Object& obj, HircClass& cls);
void parameter_node_set_initial_fx_params(Object& obj, HircClass& cls);
void parameter_node_set_initial_params(Object& obj, HircClass& cls);
void parameter_node_set_initial_metadata_params(Object& obj, HircClass& cls);

// ------------------------------------------------------------------ objects

// containers.cpp
void read_state(Object& obj);
void read_sound(Object& obj);
void read_ran_seq_cntr(Object& obj);
void read_switch_cntr(Object& obj);
void read_actor_mixer(Object& obj);
void read_layer_cntr(Object& obj);
void read_feedback_node(Object& obj);

// bus.cpp
void bus_set_initial_params(Object& obj, HircClass& cls);
void bus_set_initial_fx_params(Object& obj, HircClass& cls);
void bus_set_initial_metadata_params(Object& obj, HircClass& cls);
void read_bus(Object& obj);
void read_aux_bus(Object& obj);
void read_feedback_bus(Object& obj);

// events.cpp: virtual methods of the CAkAction subclasses
void action_set_action_params(Object& obj, HircClass& cls);
void action_active_set_action_params(Object& obj, HircClass& cls);
void action_play_set_action_params(Object& obj, HircClass& cls);
void action_play_event_set_action_params(Object& obj, HircClass& cls);
void action_release_set_action_params(Object& obj, HircClass& cls);
void action_set_value_set_action_params(Object& obj, HircClass& cls);
void action_set_state_set_action_params(Object& obj, HircClass& cls);
void action_set_switch_set_action_params(Object& obj, HircClass& cls);
void action_set_rtpc_set_action_params(Object& obj, HircClass& cls);
void action_set_fx_set_action_params(Object& obj, HircClass& cls);
void action_bypass_fx_set_action_params(Object& obj, HircClass& cls);
void action_seek_set_action_params(Object& obj, HircClass& cls);
void action_set_action_specific_params(Object& obj, HircClass& cls);
void action_stop_set_action_specific_params(Object& obj, HircClass& cls);
void action_pause_set_action_specific_params(Object& obj, HircClass& cls);
void action_resume_set_action_specific_params(Object& obj, HircClass& cls);
void action_reset_playlist_set_action_specific_params(Object& obj, HircClass& cls);
void action_set_ak_prop_set_action_specific_params(Object& obj, HircClass& cls);
void action_set_game_parameter_set_action_specific_params(Object& obj, HircClass& cls);

// events.cpp
void read_action(Object& obj);
void read_event(Object& obj);
void read_dialogue_event(Object& obj);

// music.cpp
void read_music_segment(Object& obj);
void read_music_track(Object& obj);
void read_music_switch_cntr(Object& obj);
void read_music_ran_seq_cntr(Object& obj);
void set_decision_tree(Object& obj, HircClass& cls, std::int64_t size, std::int64_t depth);

// effects.cpp: share sets, modulators, devices
void read_attenuation(Object& obj);
void read_fx_share_set(Object& obj);
void read_fx_custom(Object& obj);
void read_lfo_modulator(Object& obj);
void read_envelope_modulator(Object& obj);
void read_time_modulator(Object& obj);
void read_audio_device(Object& obj);
void read_sidechain_mix(Object& obj);

}  // namespace wwiser::detail::hirc
