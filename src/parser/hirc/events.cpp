#include "hirc.h"

#include "../../defs/luts.h"

// Events and their actions: Event Action, Event Sequence, Dialogue Event.

namespace wwiser::detail::hirc {
namespace {

void action_except_set_except_params(Object& parent, HircClass& cls) {
    // CAkActionExcept::SetExceptParams (CAkAction::SetExceptParams v53-56)
    Object& obj = parent.node("ExceptParams");
    if (cls.version <= 122) {
        obj.u32("ulExceptionListSize");
    } else {
        obj.var("ulExceptionListSize");
    }

    for (Object& elem : obj.list("listElementException", "WwiseObjectIDext", obj.last_field())) {
        elem.tid("ulID");
        if (cls.version > 65) {
            elem.u8x("bIsBus");
        }
    }
}

// Fade time of v56 and older, then the fade curve.
void read_fade(Object& obj, std::uint32_t version) {
    if (version <= 56) {
        obj.s32("TTime");
        obj.s32("TTimeMin");
        obj.s32("TTimeMax");
    }
    obj.u8x("byBitVector").bit("eFadeCurve", obj.last_int(), 0, 0x1F, &luts::AkCurveInterpolation);
}

// RANGED_PARAMETER<float> / RandomizerModifier
Object& read_ranged_float(Object& obj, std::string name) {
    Object& range = obj.node(std::move(name));
    range.f32("base");
    range.f32("min");
    range.f32("max");
    return range;
}

void action_set_initial_values(Object& parent, HircClass& cls) {
    // CAkAction::SetInitialValues
    Object& obj = parent.node("ActionInitialValues");
    const auto version = cls.version;

    if (version <= 56) {
        obj.tid("ulTargetID");
        obj.s32("tDelay");
        obj.s32("tDelayMin");
        obj.s32("tDelayMax");
        obj.u32x("ulSubSectionSize");
        if (obj.last_int() > 0) {
            cls.invoke(cls.set_action_params, obj);
        }
        return;
    }

    if (version <= 65) {
        obj.tid("ulTargetID");
    } else {
        // element id + bIsBus; target event in CAkActionEvent, a state value in CAkActionSetState
        obj.tid("idExt");
        obj.u8x("idExt_4").bit("bIsBus", obj.last_int(), 0);
    }

    prop_bundle_values(obj);
    prop_bundle_ranged(obj);

    cls.invoke(cls.set_action_params, obj);
}

void event_set_initial_values(Object& parent, HircClass& cls) {
    // CAkEvent::SetInitialValues
    Object& obj = parent.node("EventInitialValues");
    const auto version = cls.version;

    if (version > 154) {
        obj.u8x("gap20_0");
        obj.u16("instanceLimit");
        obj.f32("cooldownTime");
    }

    if (version <= 122) {
        obj.u32("ulActionListSize");
    } else {
        obj.var("ulActionListSize");
    }
    for (Object& elem : obj.list("actions", "Action", obj.last_field())) {
        elem.tid("ulActionID").fnv(HashType::None);
    }
}

void dialogue_event_set_initial_values(Object& parent, HircClass& cls) {
    // CAkDialogueEvent::SetInitialValues
    Object& obj = parent.node("DialogueEventInitialValues");
    const auto version = cls.version;

    if (version > 72) {
        obj.u8("uProbability");
    }

    obj.u32("uTreeDepth");
    const auto depth = obj.last_int();

    // apparently skipped by Wwise, but arg types couldn't be told otherwise
    Object& arguments = obj.node("Arguments");
    const auto items = arguments.list("pArguments", "AkGameSync", depth).preload();
    for (Object* item : items) {
        item->tid("ulGroup").fnv(HashType::Variable);
    }
    if (version > 72) {  // older versions default to states
        for (Object* item : items) {
            item->u8x("eGroupType").fmt(luts::AkGroupType);
        }
    }

    obj.u32x("uTreeDataSize");
    const auto size = obj.last_int();

    if (version > 45 && version <= 72) {
        obj.u8("uProbability");
    }
    if (version > 45) {
        obj.u8x("uMode").fmt(luts::AkDecisionTree__Mode);
    }

    set_decision_tree(obj, cls, size, depth);

    if (version > 118) {
        prop_bundle_values(obj);
        prop_bundle_ranged(obj);
    }
}

}  // namespace

// ------------------------------------------------------------------ SetActionParams

void action_set_action_params(Object& /*obj*/, HircClass& /*cls*/) {
    // CAkAction::SetActionParams: nothing
}

void action_active_set_action_params(Object& parent, HircClass& cls) {
    // CAkActionActive::SetActionParams
    Object& obj = parent.node("ActiveActionParams");
    read_fade(obj, cls.version);
    cls.invoke(cls.set_action_specific_params, obj);
    action_except_set_except_params(obj, cls);
}

void action_set_fx_set_action_params(Object& parent, HircClass& cls) {
    // CAkActionSetFX::SetActionParams (v150+)
    Object& obj = parent.node("SetFXActionParams");
    obj.u8x("bIsAudioDeviceElement");
    obj.u8x("uSlotIndex");
    obj.tid("uFXID");
    obj.u8x("bIsShared");
    action_except_set_except_params(obj, cls);
}

void action_bypass_fx_set_action_params(Object& parent, HircClass& cls) {
    // CAkActionBypassFX::SetActionParams
    Object& obj = parent.node("BypassFXActionParams");
    obj.u8x("bIsBypass");
    if (cls.version <= 26) {
    } else if (cls.version <= 145) {
        obj.u8x("uTargetMask");
    } else {
        obj.u8x("byFxSlot");
    }
    action_except_set_except_params(obj, cls);
}

void action_play_set_action_params(Object& parent, HircClass& cls) {
    // CAkActionPlay::SetActionParams
    Object& obj = parent.node("PlayActionParams");
    const auto version = cls.version;

    read_fade(obj, version);

    if (version <= 56) {
        cls.invoke(cls.set_action_specific_params, obj);
        action_except_set_except_params(obj, cls);
    }

    if (version <= 26) {
    } else if (version <= 126) {
        obj.tid("fileID").fnv(HashType::Bank);  // same as bankID
    } else {
        obj.tid("bankID").fnv(HashType::Bank);
    }

    if (version >= 144) {
        obj.u32x("bankType").fmt(luts::AkBankTypeEnum);
    }
}

void action_play_event_set_action_params(Object& /*obj*/, HircClass& /*cls*/) {
    // CAkActionPlayEvent::SetActionParams (v113+): nothing
}

void action_release_set_action_params(Object& /*obj*/, HircClass& /*cls*/) {
    // CAkActionRelease::SetActionParams (v112+): nothing
}

void action_set_rtpc_set_action_params(Object& parent, HircClass& /*cls*/) {
    // CAkActionSetRTPC::SetActionParams
    Object& obj = parent.node("RTPCActionParams");
    obj.tid("RTPC_ID").fnv(HashType::GameVariable);
    obj.f32("fRTPCValue");
}

void action_seek_set_action_params(Object& parent, HircClass& cls) {
    // CAkActionSeek::SetActionParams (v48+)
    Object& obj = parent.node("SeekActionParams");
    obj.u8x("bIsSeekRelativeToDuration");
    Object& range = obj.node("RandomizerModifier");
    range.f32("fSeekValue");
    range.f32("fSeekValueMin");
    range.f32("fSeekValueMax");
    obj.u8x("bSnapToNearestMarker");
    action_except_set_except_params(obj, cls);
}

void action_set_state_set_action_params(Object& parent, HircClass& /*cls*/) {
    // CAkActionSetState::SetActionParams
    Object& obj = parent.node("StateActionParams");
    obj.tid("ulStateGroupID").fnv(HashType::Variable);
    obj.tid("ulTargetStateID").fnv(HashType::Value);
}

void action_set_switch_set_action_params(Object& parent, HircClass& /*cls*/) {
    // CAkActionSetSwitch::SetActionParams
    Object& obj = parent.node("SwitchActionParams");
    obj.tid("ulSwitchGroupID").fnv(HashType::Variable);
    obj.tid("ulSwitchStateID").fnv(HashType::Value);
}

void action_set_value_set_action_params(Object& parent, HircClass& cls) {
    // CAkActionSetValue::SetActionParams
    Object& obj = parent.node("ValueActionParams");
    read_fade(obj, cls.version);
    cls.invoke(cls.set_action_specific_params, obj);
    action_except_set_except_params(obj, cls);
}

// ------------------------------------------------------------------ SetActionSpecificParams

void action_set_action_specific_params(Object& parent, HircClass& cls) {
    // CAkAction::SetActionSpecificParams
    if (cls.version <= 56) {
        parent.node("ActionSpecificParams").gap("_reserved", 0x10);
    }
}

void action_pause_set_action_specific_params(Object& parent, HircClass& cls) {
    // CAkActionPause::SetActionSpecificParams
    Object& obj = parent.node("PauseActionSpecificParams");
    if (cls.version <= 56) {
        obj.u32x("b32IsMaster");
        obj.gap("_reserved", 0x0C);
    } else if (cls.version <= 62) {
        obj.u8x("bIsMaster");
    } else {
        obj.u8x("byBitVector")
            .bit("bIncludePendingResume", obj.last_int(), 0)
            .bit("bApplyToStateTransitions", obj.last_int(), 1)
            .bit("bApplyToDynamicSequence", obj.last_int(), 2);
    }
}

void action_reset_playlist_set_action_specific_params(Object& /*obj*/, HircClass& /*cls*/) {
    // CAkActionResetPlaylist::SetActionSpecificParams (v113+): nothing
}

void action_resume_set_action_specific_params(Object& parent, HircClass& cls) {
    // CAkActionResume::SetActionSpecificParams
    Object& obj = parent.node("ResumeActionSpecificParams");
    if (cls.version <= 56) {
        obj.u32x("b32IsMaster");
        obj.gap("_reserved", 0x0C);
    } else if (cls.version <= 62) {
        obj.u8x("bIsMaster");
    } else {
        obj.u8x("byBitVector")
            .bit("bIsMasterResume", obj.last_int(), 0)
            .bit("bApplyToStateTransitions", obj.last_int(), 1)
            .bit("bApplyToDynamicSequence", obj.last_int(), 2);
    }
}

void action_set_ak_prop_set_action_specific_params(Object& parent, HircClass& cls) {
    // CAkActionSetAkProp::SetActionSpecificParams (one copy per subtype in v56)
    Object& obj = parent.node("AkPropActionSpecificParams");
    Field& meaning = cls.version <= 56 ? obj.u32x("eValueMeaning") : obj.u8x("eValueMeaning");
    meaning.fmt(luts::AkValueMeaning);

    Object& modifier = read_ranged_float(obj, "RandomizerModifier");
    if (cls.version <= 26) {
        modifier.f32("unknown");  // assumed
    }
}

void action_set_game_parameter_set_action_specific_params(Object& parent, HircClass& cls) {
    // CAkActionSetGameParameter::SetActionSpecificParams (v56+)
    Object& obj = parent.node("GameParameterActionSpecificParams");
    if (cls.version > 89) {
        obj.u8x("bBypassTransition");
    }
    Field& meaning = cls.version <= 56 ? obj.u32x("eValueMeaning") : obj.u8x("eValueMeaning");
    meaning.fmt(luts::AkValueMeaning);

    read_ranged_float(obj, "RANGED_PARAMETER<float>");
}

void action_stop_set_action_specific_params(Object& parent, HircClass& /*cls*/) {
    // CAkActionStop::SetActionSpecificParams (v125+)
    Object& obj = parent.node("StopActionSpecificParams");
    obj.u8x("byBitVector")
        .bit("bApplyToStateTransitions", obj.last_int(), 1)
        .bit("bApplyToDynamicSequence", obj.last_int(), 2);
}

// ------------------------------------------------------------------ readers

void read_action(Object& obj) {
    // CAkBankMgr::ReadAction
    obj.sid("ulID").fnv(HashType::None);

    Field& type = obj.root().version() <= 56 ? obj.u32x("ulActionType") : obj.u16x("ulActionType");
    type.fmt(obj.root().defs().action_type());

    HircClass cls = create_action(obj, obj.last_int());
    action_set_initial_values(obj, cls);
}

void read_event(Object& obj) {
    // CAkBankMgr::ReadEvent, CAkBankMgr::StdBankRead<CAkEvent> (v144+)
    HircClass cls = create_class(obj, "CAkEvent", ClassBase::None);
    obj.sid("ulID").fnv(HashType::Event);
    event_set_initial_values(obj, cls);
}

void read_dialogue_event(Object& obj) {
    // CAkBankMgr::StdBankRead<CAkDialogueEvent,CAkDialogueEvent>
    HircClass cls = create_class(obj, "CAkDialogueEvent", ClassBase::None);
    obj.sid("ulID").fnv(HashType::Event);
    dialogue_event_set_initial_values(obj, cls);
}

}  // namespace wwiser::detail::hirc
