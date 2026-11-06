#include "hirc.h"

#include "../../defs/luts.h"

// States, sounds and containers: State ... Layer Container, Feedback Node.

namespace wwiser::detail::hirc {
namespace {

// Sounds of v56 and older keep their own loop count.
void read_old_loop(Object& obj, std::uint32_t version) {
    if (version <= 56) {
        obj.s16("Loop");
        obj.s16("LoopMod.min");
        obj.s16("LoopMod.max");
    }
}

// ------------------------------------------------------------------ State

void state_set_initial_values(Object& parent, HircClass& cls) {
    // CAkState::SetInitialValues
    Object& obj = parent.node("StateInitialValues");
    const auto version = cls.version;

    if (version <= 56) {
        Object& params = obj.node("AkStdParameters");
        params.f32("Volume");
        params.f32("LFEVolume");
        params.f32("Pitch");
        params.f32("LPF");
        if (version <= 52) {
            params.u8x("eVolumeValueMeaning").fmt(luts::AkValueMeaning);
            params.u8x("eLFEValueMeaning").fmt(luts::AkValueMeaning);
            params.u8x("ePitchValueMeaning").fmt(luts::AkValueMeaning);
            params.u8x("eLPFValueMeaning").fmt(luts::AkValueMeaning);
        }
    } else if (version <= 126) {
        prop_bundle_float(obj);
    } else {
        prop_bundle_float_u16(obj);
    }
}

// ------------------------------------------------------------------ Sound

void sound_set_initial_values(Object& parent, HircClass& cls) {
    // CAkSound::SetInitialValues
    Object& obj = parent.node("SoundInitialValues");
    load_source(obj, cls);
    set_node_base_params(obj, cls);
    read_old_loop(obj, cls.version);
}

// ------------------------------------------------------------------ Random/Sequence Container

void ran_seq_set_playlist(Object& parent, HircClass& cls) {
    // CAkRanSeqCntr::SetPlaylistWithoutCheck
    Object& obj = parent.node("CAkPlayList");
    if (cls.version <= 38) {
        obj.u32("ulPlayListItem");
    } else {
        obj.u16("ulPlayListItem");
    }

    for (Object& item : obj.list("pItems", "AkPlaylistItem", obj.last_field())) {
        item.tid("ulPlayID").fnv(HashType::None);
        if (cls.version <= 56) {
            item.u8("ucWeight");
        } else {
            item.s32("weight");
        }
    }
}

void ran_seq_set_initial_values(Object& parent, HircClass& cls) {
    // CAkRanSeqCntr::SetInitialValues
    Object& obj = parent.node("RanSeqCntrInitialValues");
    const auto version = cls.version;

    set_node_base_params(obj, cls);

    obj.u16("sLoopCount");
    if (version > 72) {
        obj.u16("sLoopModMin");
        obj.u16("sLoopModMax");
    }

    if (version <= 38) {
        obj.s32("TransitionTime");
        obj.s32("TransitionTimeModMin");
        obj.s32("TransitionTimeModMax");
    } else {
        obj.f32("fTransitionTime");
        obj.f32("fTransitionTimeModMin");
        obj.f32("fTransitionTimeModMax");
    }

    obj.u16("wAvoidRepeatCount");

    if (version == 36) {
        obj.u16("unknown");  // related to wAvoidRepeatCount
    }
    // Army of Two banks flagged as buggy while loading BKHD
    if (version <= 45 && obj.root().subversion() == 45u) {
        obj.u16x("unknown");
    }

    obj.u8x("eTransitionMode").fmt(luts::AkTransitionMode);
    obj.u8x("eRandomMode").fmt(luts::AkRandomMode);
    obj.u8x("eMode").fmt(luts::AkContainerMode);

    if (version <= 89) {
        obj.u8x("_bIsUsingWeight");  // unused
        obj.u8x("bResetPlayListAtEachPlay");
        obj.u8x("bIsRestartBackward");
        obj.u8x("bIsContinuous");
        obj.u8x("bIsGlobal");
    } else {
        obj.u8x("byBitVector")
            .bit("_bIsUsingWeight", obj.last_int(), 0)
            .bit("bResetPlayListAtEachPlay", obj.last_int(), 1)
            .bit("bIsRestartBackward", obj.last_int(), 2)
            .bit("bIsContinuous", obj.last_int(), 3)
            .bit("bIsGlobal", obj.last_int(), 4);
    }

    set_children(obj, cls);
    ran_seq_set_playlist(obj, cls);
}

// ------------------------------------------------------------------ Switch Container

void switch_node_params(Object& elem, std::uint32_t version) {
    elem.tid("ulNodeID").fnv(HashType::None);

    if (version <= 89) {
        elem.u8x("bIsFirstOnly");
        elem.u8x("bContinuePlayback");
        elem.u32x("eOnSwitchMode").fmt(luts::AkOnSwitchMode);
    } else if (version <= 150) {
        elem.u8x("byBitVector").bit("bIsFirstOnly", elem.last_int(), 0).bit("bContinuePlayback", elem.last_int(), 1);
        elem.u8x("byBitVector").bit("eOnSwitchMode", elem.last_int(), 0, 0x7, &luts::AkOnSwitchMode);
    } else if (version <= 154) {
        elem.u8x("byBitVector").bit("bIsFirstOnly", elem.last_int(), 0).bit("bContinuePlayback", elem.last_int(), 1);
    } else {
        elem.u8x("byBitVector")
            .bit("bIsFirstOnly", elem.last_int(), 0)
            .bit("bContinueAcrossSwitch", elem.last_int(), 1);
    }

    elem.s32("FadeOutTime");
    elem.s32("FadeInTime");
}

void switch_set_initial_values(Object& parent, HircClass& cls) {
    // CAkSwitchCntr::SetInitialValues
    Object& obj = parent.node("SwitchCntrInitialValues");
    const auto version = cls.version;

    set_node_base_params(obj, cls);

    Field& group_type = version <= 89 ? obj.u32x("eGroupType") : obj.u8x("eGroupType");
    group_type.fmt(luts::AkGroupType);
    obj.tid("ulGroupID").fnv(HashType::Variable);
    obj.tid("ulDefaultSwitch").fnv(HashType::Value);
    obj.u8x("bIsContinuousValidation");

    set_children(obj, cls);

    obj.u32("ulNumSwitchGroups");
    for (Object& package : obj.list("SwitchList", "CAkSwitchPackage", obj.last_field())) {
        package.sid("ulSwitchID").fnv(HashType::Value);
        package.u32("ulNumItems");
        const auto items = package.last_int();
        Object& nodes = package.node("NodeList");
        for (std::int64_t i = 0; i < items; ++i) {
            nodes.tid("NodeID").fnv(HashType::None);
        }
    }

    obj.u32("ulNumSwitchParams");
    for (Object& params : obj.list("rParams", "AkSwitchNodeParams", obj.last_field())) {
        switch_node_params(params, version);
    }
}

// ------------------------------------------------------------------ Actor-Mixer

void actor_mixer_set_initial_values(Object& parent, HircClass& cls) {
    // CAkActorMixer::SetInitialValues
    Object& obj = parent.node("ActorMixerInitialValues");
    set_node_base_params(obj, cls);
    set_children(obj, cls);
}

// ------------------------------------------------------------------ Layer Container

void layer_set_initial_values(Object& parent, HircClass& cls) {
    // CAkLayer::SetInitialValues
    Object& obj = parent.node("LayerInitialValues");
    const auto version = cls.version;

    set_initial_rtpc(obj, cls);  // SetInitialRTPC<CAkLayer>

    obj.tid("rtpcID").fnv(HashType::GameVariable);
    if (version > 89) {
        obj.u8x("rtpcType").fmt(obj.root().defs().rtpc_type());
    }
    if (version <= 56) {
        obj.f32("fCrossfadingRTPCDefaultValue");
    }

    obj.u32("ulNumAssoc");
    for (Object& assoc : obj.list("assocs", "CAssociatedChildData", obj.last_field())) {
        assoc.tid("ulAssociatedChildID").fnv(HashType::None);
        if (obj.root().custom()) {
            assoc.u8x("unknown_custom");
            assoc.u8x("unknown_custom");
        }
        assoc.u32("ulCurveSize");
        parse_rtpc_graph(assoc);
    }
}

void layer_cntr_set_initial_values(Object& parent, HircClass& cls) {
    // CAkLayerCntr::SetInitialValues
    Object& obj = parent.node("LayerCntrInitialValues");

    set_node_base_params(obj, cls);
    set_children(obj, cls);

    obj.u32("ulNumLayers");
    for (Object& layer : obj.list("pLayers", "CAkLayer", obj.last_field())) {
        layer.tid("ulLayerID").fnv(HashType::None);
        layer_set_initial_values(layer, cls);
    }

    if (cls.version > 118) {
        obj.u8x("bIsContinuousValidation");
    }
}

// ------------------------------------------------------------------ Feedback Node

void feedback_node_set_initial_values(Object& parent, HircClass& cls) {
    // CAkFeedbackNode::SetInitialValues (v125 and older)
    Object& obj = parent.node("FeedbackInitialValues");

    obj.u32("numSources");
    for (Object& source : obj.list("pSource", "AkBankSourceData", obj.last_field())) {
        source.u16x("CompanyID");
        source.u16x("DeviceID");
        source.f32("fVolumeOffset");
        load_source(source, cls, true);
    }

    set_node_base_params(obj, cls);
    read_old_loop(obj, cls.version);
}

}  // namespace

void read_state(Object& obj) {
    // CAkBankMgr::ReadState
    HircClass cls = create_class(obj, "CAkState", ClassBase::None);
    obj.sid("ulStateID").fnv(HashType::None);
    state_set_initial_values(obj, cls);
}

void read_sound(Object& obj) {
    // CAkBankMgr::ReadSourceParent<CAkSound>
    HircClass cls = create_class(obj, "CAkSound", ClassBase::ParameterNode);
    obj.sid("ulID").fnv(HashType::None);
    sound_set_initial_values(obj, cls);
}

void read_ran_seq_cntr(Object& obj) {
    // CAkBankMgr::StdBankRead<CAkRanSeqCntr,CAkParameterNodeBase>
    HircClass cls = create_class(obj, "CAkRanSeqCntr", ClassBase::ParameterNode);
    obj.sid("ulID").fnv(HashType::None);
    ran_seq_set_initial_values(obj, cls);
}

void read_switch_cntr(Object& obj) {
    // CAkBankMgr::StdBankRead<CAkSwitchCntr,CAkParameterNodeBase>
    HircClass cls = create_class(obj, "CAkSwitchCntr", ClassBase::ParameterNode);
    obj.sid("ulID").fnv(HashType::None);
    switch_set_initial_values(obj, cls);
}

void read_actor_mixer(Object& obj) {
    // CAkBankMgr::StdBankRead<CAkActorMixer,CAkParameterNodeBase>
    HircClass cls = create_class(obj, "CAkActorMixer", ClassBase::ParameterNode);
    obj.sid("ulID").fnv(HashType::None);
    actor_mixer_set_initial_values(obj, cls);
}

void read_layer_cntr(Object& obj) {
    // CAkBankMgr::StdBankRead<CAkLayerCntr,CAkParameterNodeBase>
    HircClass cls = create_class(obj, "CAkLayerCntr", ClassBase::ParameterNode);
    obj.sid("ulID").fnv(HashType::None);
    layer_cntr_set_initial_values(obj, cls);
}

void read_feedback_node(Object& obj) {
    // CAkBankMgr::ReadSourceParent<CAkFeedbackNode>
    HircClass cls = create_class(obj, "CAkFeedbackNode", ClassBase::ParameterNode);
    obj.sid("ulID").fnv(HashType::None);  // assumed, behaves like an audio object
    feedback_node_set_initial_values(obj, cls);
}

}  // namespace wwiser::detail::hirc
