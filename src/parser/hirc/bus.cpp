#include "hirc.h"

#include "../../defs/luts.h"
#include "../plugins.h"

// Buses: Audio Bus, Feedback Bus, Auxiliary Bus.

namespace wwiser::detail::hirc {
namespace {

void read_fx_chunk(Object& elem, std::uint32_t version) {
    std::int64_t plugin_id = 0;
    if (version <= 26) {
        parse_plugin(elem, "fxID");
        plugin_id = elem.last_int();
    } else if (version <= 48) {
        elem.u8("uFXIndex");
        parse_plugin(elem, "fxID");
        plugin_id = elem.last_int();
    } else {
        elem.u8("uFXIndex");
        elem.tid("fxID");
    }

    if (version <= 26) {
        elem.u8x("bitsFXBypass");  // bIsBypassed & 0x11 != 0
        elem.u8x("_bIsRendered");  // unused
        parse_plugin_params(elem, plugin_id, "ulSize", "pDataBloc", true);
    } else if (version <= 48) {
        elem.u8x("_bIsRendered");
        parse_plugin_params(elem, plugin_id, "ulSize", "pDataBloc", true);
    } else {
        elem.u8x("bIsShareSet");
        elem.u8x("_bIsRendered");  // unused, buses can't render effects
    }

    if (version > 46 && version <= 48) {
        elem.u32("ulNumBankData");
        for (Object& param : elem.list("pParams", "Plugin", elem.last_field())) {
            param.tid("FXParameterSetID");
            param.u32x("item");
        }
    }
}

void read_main_values(Object& obj) {
    obj.f32("VolumeMain");
    obj.f32("LFEVolumeMain");
    obj.f32("PitchMain");
    obj.f32("LPFMain");
}

// Max instances and channel config: u8 flags until v89.
void read_old_limits(Object& obj, bool has_virtual_behavior) {
    obj.u8x("bKillNewest");  // MaxReachedBehavior
    if (has_virtual_behavior) {
        obj.u8x("bUseVirtualBehavior");  // OverLimitBehavior
    }
    obj.u16x("u16MaxNumInstance");
    obj.u8x("bIsMaxNumInstOverrideParent");
}

void read_old_channel_config(Object& obj) {
    obj.u16x("uChannelConfig").fmt(formats::channel_config);
}

void bus_set_old_params(Object& obj, HircClass& cls) {
    const auto version = cls.version;

    if (version <= 53) {
        read_main_values(obj);
        read_old_limits(obj, false);
        if (version > 48) {
            read_old_channel_config(obj);
        }
        obj.u8x("_unused");  // bPriorityApplyDistFactor?
        obj.u8x("_unused");  // bPriorityOverrideParent?
        if (version > 48) {
            obj.u8x("bIsEnvironmental");
            cls.is_environmental = obj.last_int() != 0;  // for SetInitialFxParams
        }
    } else if (version <= 56) {
        read_main_values(obj);
        read_old_limits(obj, true);
        read_old_channel_config(obj);
        obj.u8x("_unused");  // EnableWiiCompressor?
        obj.u8x("_unused");
        obj.u8x("bIsEnvBus");
        cls.is_environmental = obj.last_int() != 0;
    } else if (version <= 65) {
        read_old_limits(obj, true);
        read_old_channel_config(obj);
        obj.u8x("_unused");
        obj.u8x("_unused");
        obj.u8x("bIsEnvBus");
        cls.is_environmental = obj.last_int() != 0;
    } else if (version <= 77) {
        read_old_limits(obj, true);
        read_old_channel_config(obj);
        obj.u8x("_unused");
        obj.u8x("_unused");
    } else {
        obj.u8x("bPositioningEnabled");
        obj.u8x("bPositioningEnablePanner");
        read_old_limits(obj, true);
        read_old_channel_config(obj);
        obj.u8x("_unused");
        obj.u8x("_unused");
        obj.u8x("bIsHdrBus");
        obj.u8x("bHdrReleaseModeExponential");
    }
}

void read_channel_config(Object& obj) {
    obj.u32x("uChannelConfig")
        .bit("uNumChannels", obj.last_int(), 0, 0xFF)
        .bit("eConfigType", obj.last_int(), 8, 0xF, &luts::AkChannelConfigType)
        .bit("uChannelMask", obj.last_int(), 12, 0xFFFFF, &formats::channel_config);
}

void bus_set_initial_values(Object& parent, HircClass& cls) {
    // CAkBus::SetInitialValues
    Object& obj = parent.node("BusInitialValues");
    const auto version = cls.version;

    obj.tid("OverrideBusId").fnv(HashType::Bus);
    if (version > 126 && obj.last_int() == 0) {
        obj.tid("idDeviceShareset");
    }

    cls.invoke(cls.set_initial_params, obj);

    if (version <= 52) {
        obj.tid("ulStateGroupID").fnv(HashType::Variable);
    }
    obj.s32("RecoveryTime");
    if (version > 38) {
        obj.f32("fMaxDuckVolume");
    }
    if (version <= 52) {
        obj.u32x("eStateSyncType").fmt(luts::AkSyncType);
    }

    obj.u32("ulDucks");
    for (Object& duck : obj.list("ToDuckList", "AkDuckInfo", obj.last_field())) {
        duck.tid("BusID").fnv(HashType::Bus);  // sometimes bank hashnames too
        duck.f32("DuckVolume");
        duck.s32("FadeOutTime");
        duck.s32("FadeInTime");
        duck.u8x("eFadeCurve").fmt(luts::AkCurveInterpolation);
        if (version > 65) {
            duck.u8x("TargetProp").fmt(obj.root().defs().prop_id());
        }
    }

    cls.invoke(cls.set_initial_fx_params, obj);

    if (version > 89 && version <= 145) {
        obj.u8x("bOverrideAttachmentParams");
    }
    if (version > 136) {
        cls.invoke(cls.set_initial_metadata_params, obj);
    }

    set_initial_rtpc(obj, cls);  // SetInitialRTPC<CAkBus>

    if (version <= 52) {
        // inline'd, similar to ReadStateChunk
        Object& state_chunk = obj.node("StateChunk");
        state_chunk.u32("ulNumStates");
        read_old_state_items(state_chunk);
    } else if (version <= 122) {
        parameter_node_base_read_state_chunk(obj, cls);
    } else if (version <= 126) {
        state_aware_read_state_chunk(obj, cls);
    } else {
        cls.invoke(cls.read_state_chunk, obj);
    }

    if (version <= 126) {
        read_feedback_info(obj, cls);
    }
}

}  // namespace

void bus_set_initial_metadata_params(Object& obj, HircClass& /*cls*/) {
    // CAkBus::SetInitialMetadataParams (v140+)
    obj.u8("uNumFx");
    const auto count = obj.last_int();
    if (count <= 0) {
        return;
    }
    for (Object& elem : obj.list("pFXChunk", "FXChunk", count)) {
        elem.u8("uFXIndex");
        elem.tid("fxID");
        elem.u8x("bIsShareSet");
    }
}

void bus_set_initial_fx_params(Object& parent, HircClass& cls) {
    // CAkBus::SetInitialFxParams
    Object& obj = parent.node("BusInitialFxParams");
    const auto version = cls.version;

    std::int64_t count = 0;
    if (version <= 26) {
        obj.u32("uNumFx");
        count = obj.last_int() != 0 ? 1 : 0;  // flag
    } else if (version <= 135) {
        obj.u8("uNumFx");
        count = obj.last_int();
    }

    const bool environmental = version > 48 && version <= 65 && cls.is_environmental;
    if (count > 0 || environmental) {
        if (version > 26) {
            obj.u8x("bitsFXBypass");  // bIsBypassed & 0x11 != 0
        }
        for (Object& elem : obj.list("pFXChunk", "FXChunk", count)) {
            read_fx_chunk(elem, version);
        }
    }

    if (version > 135) {
        effect_slots_set_initial_values(obj, cls);  // AkOwnedEffectSlots::SetInitialValues
    }

    if (version > 89 && version <= 145) {
        obj.tid("fxID_0");
        obj.u8x("bIsShareSet_0");
    }
}

void bus_set_initial_params(Object& parent, HircClass& cls) {
    // CAkBus::SetInitialParams
    Object& obj = parent.node("BusInitialParams");
    const auto version = cls.version;

    if (version > 56) {
        prop_bundle_values(obj);
    }
    if (version > 122) {
        set_positioning_params(obj, cls);
        cls.invoke(cls.set_aux_params, obj);
    }

    if (version <= 89) {
        bus_set_old_params(obj, cls);
        return;
    }

    if (version <= 122) {
        obj.u8x("byBitVector")
            .bit("bMainOutputHierarchy", obj.last_int(), 0)
            .bit("bIsBackgroundMusic", obj.last_int(), 1);
        obj.u8x("byBitVector").bit("bKillNewest", obj.last_int(), 0).bit("bUseVirtualBehavior", obj.last_int(), 1);
    } else {
        obj.u8x("byBitVector")
            .bit("bKillNewest", obj.last_int(), 0)
            .bit("bUseVirtualBehavior", obj.last_int(), 1)
            .bit("bIsMaxNumInstIgnoreParent", obj.last_int(), 2)
            .bit("bIsBackgroundMusic", obj.last_int(), 3);
    }

    obj.u16x("u16MaxNumInstance");
    read_channel_config(obj);
    obj.u8x("byBitVector").bit("bIsHdrBus", obj.last_int(), 0).bit("bHdrReleaseModeExponential", obj.last_int(), 1);
}

void read_bus(Object& obj) {
    // CAkBankMgr::ReadBus
    HircClass cls = create_class(obj, "CAkBus", ClassBase::Bus);
    obj.sid("ulID").fnv(HashType::Bus);  // usually hashname
    bus_set_initial_values(obj, cls);
}

void read_aux_bus(Object& obj) {
    // CAkBankMgr::StdBankRead<CAkAuxBus,CAkParameterNodeBase> (CAkBankMgr::ReadAuxBus v120-)
    HircClass cls = create_class(obj, "CAkAuxBus", ClassBase::Bus);
    obj.sid("ulID").fnv(HashType::Bus);
    bus_set_initial_values(obj, cls);
}

void read_feedback_bus(Object& obj) {
    // CAkBankMgr::StdBankRead<CAkFeedbackBus,CAkParameterNodeBase>
    HircClass cls = create_class(obj, "CAkFeedbackBus", ClassBase::Bus);
    obj.sid("ulID").fnv(HashType::Bus);  // assumed
    bus_set_initial_values(obj, cls);
}

}  // namespace wwiser::detail::hirc
