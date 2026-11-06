#include "hirc.h"

#include "../../defs/luts.h"
#include "../plugins.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Parts shared by many HIRC objects.

namespace wwiser::detail::hirc {
namespace {

// AkPropValue is a union; these props hold an ID instead of a number.
constexpr std::array<std::string_view, 3> kIdProps = {"AttachedPluginFXID", "AttenuationID", "MidiTargetNode"};

bool holds_id(bool modulator, std::optional<std::string_view> prop) {
    if (modulator || !prop) {
        return false;  // no modulator prop holds an ID
    }
    return std::ranges::find(kIdProps, *prop) != kIdProps.end();
}

const LutFormatter& prop_formatter(const Object& obj, bool modulator) {
    const Defs& defs = obj.root().defs();
    return modulator ? defs.modulator_prop_id() : defs.prop_id();
}

void set_3d_automation(Object& obj, HircClass& cls) {
    const auto version = cls.version;
    if (version <= 89) {
        obj.u32x("ePathMode").fmt(luts::AkPathMode);
        obj.u8x("bIsLooping");
        obj.s32("TransitionTime");
        if (version > 36) {
            obj.u8x("bFollowOrientation");
        }
    } else {
        obj.u8x("ePathMode").fmt(luts::AkPathMode);
        obj.s32("TransitionTime");
    }

    obj.u32("ulNumVertices");
    for (Object& elem : obj.list("pVertices", "AkPathVertex", obj.last_field())) {
        elem.f32("Vertex.X");
        elem.f32("Vertex.Y");
        elem.f32("Vertex.Z");
        elem.s32("Duration");
    }

    obj.u32("ulNumPlayListItem");
    const auto items = obj.last_int();
    for (Object& elem : obj.list("pPlayListItems", "AkPathListItemOffset", items)) {
        elem.u32x("ulVerticesOffset");
        elem.u32("iNumVertices");
    }

    if (version <= 36) {
        return;
    }
    for (Object& elem : obj.list("Params", "Ak3DAutomationParams", items)) {
        elem.f32("fXRange");
        elem.f32("fYRange");
        if (version > 89) {
            elem.f32("fZRange");
        }
    }
}

// Gen3DParams
void set_3d_params(Object& obj, HircClass& cls, std::int64_t bits_positioning) {
    const auto version = cls.version;
    std::int64_t type = 0;
    std::int64_t bits_3d = 0;
    if (version <= 89) {
        obj.u32x("eType").fmt(luts::AkPositioningType);
        type = obj.last_int();
    } else {
        // AkPositioningSettings
        Field& field = obj.u8x("uBits3d");
        bits_3d = obj.last_int();
        field.bit("eSpatializationMode", bits_3d, 0, version <= 126 ? 1 : 3, &luts::Ak3DSpatializationMode);
        if (version <= 132) {
            field.bit("bHoldEmitterPosAndOrient", bits_3d, 3)
                .bit("bHoldListenerOrient", bits_3d, 4)
                .bit("bIsLooping", bits_3d, 5);
        } else {
            field.bit("bEnableAttenuation", bits_3d, 3)
                .bit("bHoldEmitterPosAndOrient", bits_3d, 4)
                .bit("bHoldListenerOrient", bits_3d, 5)
                .bit("bIsLooping", bits_3d, 6);
            if (version > 134) {
                field.bit("bEnableDiffraction", bits_3d, 7);
            }
        }
    }

    if (version <= 89) {
        obj.tid("uAttenuationID");
        obj.u8x("bIsSpatialized");
    } else if (version <= 129) {
        obj.tid("uAttenuationID");
    }

    bool has_automation = false;
    bool has_dynamic = false;
    if (version <= 72) {
        has_automation = type == 2;  // Ak3DUserDef
        has_dynamic = type == 3;     // Ak3DGameDef
    } else if (version <= 89) {
        has_automation = (type & 3) != 1;
        has_dynamic = !has_automation;
    } else if (version <= 122) {
        has_automation = (bits_3d & 3) != 1;
    } else if (version <= 126) {
        has_automation = ((bits_3d >> 4) & 1) != 1;
    } else if (version <= 129) {
        has_automation = ((bits_3d >> 6) & 1) != 1;
    } else {
        has_automation = ((bits_positioning >> 5) & 3) != 0;
    }

    if (has_dynamic) {
        obj.u8x("bIsDynamic");
    }
    if (has_automation) {
        set_3d_automation(obj, cls);
    }
}

void set_positioning_bits(Field& field, std::uint32_t version, std::int64_t bits) {
    field.bit("bPositioningInfoOverrideParent", bits, 0);
    if (version <= 89) {
        field.bit("bHasListenerRelativeRouting", bits, 1);
    } else if (version <= 112) {
        field.bit("bHasListenerRelativeRouting", bits, 1)
            .bit("unknown2d_next_flag", bits, 2)
            .bit("unknown2d", bits, 3)
            .bit("unknown3d", bits, 4)
            .bit("unknown3d", bits, 5)
            .bit("unknown3d", bits, 6)
            .bit("unknown3d", bits, 7);
    } else if (version <= 122) {
        field.bit("unknown2d_next_flag", bits, 1).bit("unknown2d", bits, 2).bit("cbIs3DPositioningAvailable", bits, 3);
    } else if (version <= 129) {
        field.bit("unknown2d", bits, 1)
            .bit("unknown2d_next_flag", bits, 2)
            .bit("unknown2d", bits, 3)
            .bit("cbIs3DPositioningAvailable", bits, 4);
    } else {
        field.bit("bHasListenerRelativeRouting", bits, 1)
            .bit("ePannerType", bits, 2, 3, &luts::AkSpeakerPanningType)
            .bit("e3DPositionType", bits, 5, 3, &luts::Ak3DPositionType);
    }
}

// RANGED_MODIFIERS<float>: value, min, max. Pitch and LPF were ints up to v38.
void read_ranged_main(Object& obj, const std::string& name, bool is_int) {
    for (const char* suffix : {"", ".min", ".max"}) {
        if (is_int) {
            obj.s32(name + suffix);
        } else {
            obj.f32(name + suffix);
        }
    }
}

}  // namespace

void parse_rtpc_graph(Object& obj, std::string name) {
    for (Object& elem : obj.list(std::move(name), "AkRTPCGraphPoint", obj.last_field())) {
        elem.f32("From");
        elem.f32("To");
        elem.u32x("Interp").fmt(luts::AkCurveInterpolation);
    }
}

void prop_bundle_float_u16(Object& parent) {
    // AkPropBundle<float,unsigned short>::SetInitialParams (v128+, used by CAkState only)
    Object& obj = parent.node("AkPropBundle<float,unsigned short>");
    obj.u16("cProps");
    const auto items = obj.list("pProps", "AkPropBundle", obj.last_field()).preload();
    for (Object* item : items) {
        // states params are like mini-RTPCs, not AkPropIDs
        item->u16x("pID").fmt(obj.root().defs().rtpc_parameter_id());
    }
    for (Object* item : items) {
        item->f32("pValue");
    }
}

void prop_bundle_float(Object& parent) {
    // AkPropBundle<float>::SetInitialParams (v72-128, used by CAkState only)
    Object& obj = parent.node("AkPropBundle<float>");
    obj.u8("cProps");
    const auto items = obj.list("pProps", "AkPropBundle", obj.last_field()).preload();
    for (Object* item : items) {
        item->u8x("pID").fmt(obj.root().defs().rtpc_parameter_id());
    }
    for (Object* item : items) {
        item->f32("pValue");
    }
}

void prop_bundle_values(Object& parent, bool modulator) {
    // AkPropBundle<AkPropValue,unsigned char>::SetInitialParams
    Object& obj = parent.node("AkPropBundle<AkPropValue,unsigned char>");
    const LutFormatter& props = prop_formatter(obj, modulator);

    obj.u8("cProps");
    const auto items = obj.list("pProps", "AkPropBundle", obj.last_field()).preload();
    std::vector<bool> is_id;
    for (Object* item : items) {
        item->u8x("pID").fmt(props);
        is_id.push_back(holds_id(modulator, props.find(item->last_int())));
    }
    // unions are autodetected as floats or low ints, but IDs can't be told apart
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (is_id[i]) {
            items[i]->tid("pValue");
        } else {
            items[i]->uni("pValue");
        }
    }
}

void prop_bundle_ranged(Object& parent, bool modulator) {
    // AkPropBundle<RANGED_MODIFIERS<AkPropValue>,unsigned char>::SetInitialParams
    Object& obj = parent.node("AkPropBundle<RANGED_MODIFIERS<AkPropValue>>");
    const LutFormatter& props = prop_formatter(obj, modulator);

    obj.u8("cProps");
    const auto items = obj.list("pProps", "AkPropBundle", obj.last_field()).preload();
    for (Object* item : items) {
        item->u8x("pID").fmt(props);
    }
    for (Object* item : items) {
        item->uni("min");
        item->uni("max");
    }
}

void load_source(Object& parent, HircClass& cls, bool subnode) {
    // CAkBankMgr::LoadSource
    Object& obj = subnode ? parent : parent.node("AkBankSourceData");
    const auto version = cls.version;

    parse_plugin(obj);
    const auto plugin_id = obj.last_int();
    const auto plugin_type = plugin_id & 0x0F;

    Field& stream = version <= 89 ? obj.u32x("StreamType") : obj.u8x("StreamType");
    stream.fmt(obj.root().defs().source_type());
    const auto stream_type = obj.last_int();

    if (version <= 46) {
        Object& format = obj.node("AkAudioFormat");
        if (version <= 26) {
            format.u32("dataIndex");  // only used if StreamType is data
            format.u32("uSampleRate");
            format.u32x("uFormatBits?");  // 0xFFFF??CC: format, ?, channels
        } else {
            format.u32("uSampleRate");
            format.u32x("uFormatBits")
                .bit("uChannelMask", format.last_int(), 0, 0x3FFFF)
                .bit("uBitsPerSample", format.last_int(), 18, 0x3F)
                .bit("uBlockAlign", format.last_int(), 24, 0x1F)
                .bit("uTypeID", format.last_int(), 29, 0x3)
                .bit("uInterleaveID", format.last_int(), 31);
        }
    }

    Object& media = obj.node("AkMediaInformation");
    media.tid("sourceID").fnv(HashType::None);

    if (version <= 26) {
    } else if (version <= 88) {
        media.tid("uFileID");    // wem or bnk
        if (stream_type != 1) {  // memory/prefetch
            media.u32x("uFileOffset");
            media.u32x("uInMemoryMediaSize");
        }
    } else if (version <= 89) {
        media.tid("uFileID");
        if (stream_type != 1) {
            media.u32x("uFileOffset");
        }
        media.u32x("uInMemoryMediaSize");
    } else if (version <= 112) {
        media.tid("uFileID");
        if (stream_type != 2) {
            media.u32x("uFileOffset");
        }
        media.u32x("uInMemoryMediaSize");
    } else if (version <= 150) {
        media.u32x("uInMemoryMediaSize");  // file id is the source id
    } else {
        media.u32x("cacheID");
        media.u32x("uInMemoryMediaSize");
    }

    if (version <= 26) {
    } else if (version <= 112) {
        media.u8x("uSourceBits")
            .bit("bIsLanguageSpecific", media.last_int(), 0)
            .bit("bHasSource", media.last_int(), 1)
            .bit("bExternallySupplied", media.last_int(), 2);
    } else {
        media.u8x("uSourceBits")
            .bit("bIsLanguageSpecific", media.last_int(), 0)
            .bit("bPrefetch", media.last_int(), 1)
            .bit("bNonCachable", media.last_int(), 3)
            .bit("bHasSource", media.last_int(), 7);
    }

    bool has_param = false;
    bool always_param = false;
    if (version <= 26) {
        has_param = true;  // checks type 2, but there is always a size
        always_param = true;
    } else if (version <= 126) {
        has_param = plugin_type == 2 || plugin_type == 5;
    } else {
        has_param = plugin_type == 2;
    }
    if (has_param) {
        parse_plugin_params(obj, plugin_id, "uSize", "pParam", always_param);
    }
}

void parameter_node_set_adv_settings_params(Object& parent, HircClass& cls) {
    // CAkParameterNode::SetAdvSettingsParams
    Object& obj = parent.node("AdvSettingsParams");
    const auto version = cls.version;

    if (version <= 36) {
        obj.u32x("eVirtualQueueBehavior").fmt(luts::AkVirtualQueueBehavior);
        obj.u8x("bKillNewest");  // MaxReachedBehavior
        obj.u16("u16MaxNumInstance");
        obj.u32x("eBelowThresholdBehavior").fmt(luts::AkBelowThresholdBehavior);
        obj.u8x("bIsMaxNumInstOverrideParent");
        obj.u8x("bIsVVoicesOptOverrideParent");
    } else if (version <= 53) {
        obj.u8x("eVirtualQueueBehavior").fmt(luts::AkVirtualQueueBehavior);
        obj.u8x("bKillNewest");
        obj.u16("u16MaxNumInstance");
        obj.u8x("eBelowThresholdBehavior").fmt(luts::AkBelowThresholdBehavior);
        obj.u8x("bIsMaxNumInstOverrideParent");
        obj.u8x("bIsVVoicesOptOverrideParent");
    } else if (version <= 89) {
        obj.u8x("eVirtualQueueBehavior").fmt(luts::AkVirtualQueueBehavior);
        obj.u8x("bKillNewest");
        obj.u8x("bUseVirtualBehavior");  // OverLimitBehavior
        obj.u16("u16MaxNumInstance");
        obj.u8x("bIsGlobalLimit");
        obj.u8x("eBelowThresholdBehavior").fmt(luts::AkBelowThresholdBehavior);
        obj.u8x("bIsMaxNumInstOverrideParent");
        obj.u8x("bIsVVoicesOptOverrideParent");
        if (version > 72) {
            obj.u8x("bOverrideHdrEnvelope");
            obj.u8x("bOverrideAnalysis");
            obj.u8x("bNormalizeLoudness");
            obj.u8x("bEnableEnvelope");
        }
    } else {
        obj.u8x("byBitVector")
            .bit("bKillNewest", obj.last_int(), 0)
            .bit("bUseVirtualBehavior", obj.last_int(), 1)
            .bit("bIgnoreParentMaxNumInst", obj.last_int(), 3)
            .bit("bIsVVoicesOptOverrideParent", obj.last_int(), 4);
        obj.u8x("eVirtualQueueBehavior").fmt(luts::AkVirtualQueueBehavior);
        obj.u16("u16MaxNumInstance");
        obj.u8x("eBelowThresholdBehavior").fmt(luts::AkBelowThresholdBehavior);
        obj.u8x("byBitVector")
            .bit("bOverrideHdrEnvelope", obj.last_int(), 0)
            .bit("bOverrideAnalysis", obj.last_int(), 1)
            .bit("bNormalizeLoudness", obj.last_int(), 2)
            .bit("bEnableEnvelope", obj.last_int(), 3);
    }
}

void parameter_node_set_initial_fx_params(Object& parent, HircClass& cls) {
    // CAkParameterNode::SetInitialFxParams
    Object& obj = parent.node("NodeInitialFxParams");
    const auto version = cls.version;

    obj.u8x("bIsOverrideParentFX");

    std::int64_t count = 0;
    if (version <= 26) {
        obj.u32("uNumFx");
        count = obj.last_int() != 0 ? 1 : 0;  // flag
    } else {
        obj.u8("uNumFx");
        count = obj.last_int();
    }
    if (count <= 0) {
        return;
    }

    if (version <= 26) {
    } else if (version <= 145) {
        obj.u8x("bitsFXBypass");
    } else {
        obj.u8x("bBypassAll");
    }

    for (Object& elem : obj.list("pFXChunk", "FXChunk", count)) {
        if (version > 26) {
            elem.u8("uFXIndex");
        }
        elem.tid("fxID");
        const auto plugin_id = elem.last_int();

        if (version <= 26) {
            elem.u8x("bitsFXBypass");
            elem.u8x("bIsRendered");
            parse_plugin_params(elem, plugin_id, "ulSize", "pDataBloc", true);
        } else if (version <= 48) {
            elem.u8x("bIsRendered");
            parse_plugin_params(elem, plugin_id, "ulPresetSize", "pDataBloc", true);
        } else if (version <= 145) {
            elem.u8x("bIsShareSet");
            elem.u8x("bIsRendered");
        } else {
            // the bits come from the parent's last value, not from this field
            elem.u8x("bitVector")
                .bit("bBypass", obj.last_int(), 0)
                .bit("bShareSet", obj.last_int(), 1)
                .bit("bRendered", obj.last_int(), 2);
        }

        if (version > 46 && version <= 48) {
            elem.u32("ulNumBankData");
            for (Object& param : elem.list("pParams", "Plugin", elem.last_field())) {
                param.u32x("FXParameterSetID");
                param.u32x("item");
            }
        }
    }
}

void parameter_node_set_initial_params(Object& parent, HircClass& cls) {
    // CAkParameterNode::SetInitialParams
    Object& obj = parent.node("NodeInitialParams");
    const auto version = cls.version;

    if (version <= 56) {
        const bool int_pitch = version <= 38;
        read_ranged_main(obj, "Volume", false);
        read_ranged_main(obj, "LFE", false);
        read_ranged_main(obj, "Pitch", int_pitch);
        read_ranged_main(obj, "LPF", int_pitch);
    } else {
        prop_bundle_values(obj);
        prop_bundle_ranged(obj);
    }

    if (version <= 52) {
        obj.tid("ulStateGroupID").fnv(HashType::Variable);
    }
}

void parameter_node_base_set_adv_settings_params(Object& obj, HircClass& /*cls*/) {
    // CAkParameterNodeBase::SetAdvSettingsParams
    obj.fail("dummy virtual function");
}

void parameter_node_base_set_aux_params(Object& parent, HircClass& cls) {
    // CAkParameterNodeBase::SetAuxParams (CAkParameterNode::SetAuxParams is the same)
    Object& obj = parent.node("AuxParams");
    const auto version = cls.version;

    bool has_aux = false;
    if (version <= 89) {
        obj.u8x("bOverrideGameAuxSends");
        obj.u8x("bUseGameAuxSends");
        obj.u8x("bOverrideUserAuxSends");
        obj.u8x("bHasAux");
        has_aux = obj.last_int() != 0;
    } else {
        obj.u8x("byBitVector")
            .bit("bOverrideUserAuxSends", obj.last_int(), 2)
            .bit("bHasAux", obj.last_int(), 3)
            .bit("bOverrideReflectionsAuxBus", obj.last_int(), 4);
        has_aux = ((obj.last_int() >> 3) & 1) != 0;
    }

    if (has_aux) {
        for (int i = 0; i < 4; ++i) {
            obj.tid("auxID");
        }
    }

    if (version <= 134 || (version <= 135 && obj.root().custom())) {
        return;
    }
    obj.tid("reflectionsAuxBus");
}

void set_children(Object& parent, HircClass& /*cls*/) {
    // CAkParentNode<CAkParameterNode>::SetChildren
    Object& obj = parent.node("Children");
    obj.u32("ulNumChilds");
    const auto count = obj.last_int();
    for (std::int64_t i = 0; i < count; ++i) {
        obj.tid("ulChildID").fnv(HashType::None);
    }
}

void state_aware_read_state_chunk(Object& parent, HircClass& cls) {
    // CAkStateAware::ReadStateChunk
    Object& obj = parent.node("StateChunk");
    const auto version = cls.version;
    const Defs& defs = obj.root().defs();

    obj.var("ulNumStateProps");
    for (Object& elem : obj.list("stateProps", "AkStatePropertyInfo", obj.last_field())) {
        elem.var("PropertyId").fmt(defs.rtpc_parameter_id());  // not an AkPropID
        elem.u8x("accumType").fmt(defs.rtpc_accum());
        if (version > 126) {
            elem.u8x("inDb");
        }
    }

    obj.var("ulNumStateGroups");
    for (Object& group : obj.list("pStateChunks", "AkStateGroupChunk", obj.last_field())) {
        group.tid("ulStateGroupID").fnv(HashType::Variable);
        if (version > 154) {
            group.tid("ulGroupUsageID").fnv(HashType::Variable);
        }
        group.u8x("eStateSyncType").fmt(luts::AkSyncType);
        group.var("ulNumStates");
        for (Object& state : group.list("pStates", "AkState", group.last_field())) {
            state.tid("ulStateID").fnv(HashType::Value);
            if (version <= 145) {
                state.tid("ulStateInstanceID").fnv(HashType::None);
            } else {
                prop_bundle_float_u16(state);  // AkSortedPropBundle
            }
        }
    }
}

void parameter_node_base_read_state_chunk(Object& parent, HircClass& /*cls*/) {
    // CAkParameterNodeBase::ReadStateChunk (v53-122)
    Object& obj = parent.node("StateChunk");
    obj.u32("ulNumStateGroups");
    for (Object& group : obj.list("pStateChunks", "AkStateGroupChunk", obj.last_field())) {
        group.tid("ulStateGroupID").fnv(HashType::Variable);
        group.u8x("eStateSyncType").fmt(luts::AkSyncType);
        group.u16("ulNumStates");
        for (Object& state : group.list("pStates", "AkState", group.last_field())) {
            state.tid("ulStateID").fnv(HashType::Value);
            state.tid("ulStateInstanceID").fnv(HashType::None);
        }
    }
}

void read_old_state_items(Object& state_chunk) {
    for (Object& elem : state_chunk.list("pStates", "AKBKStateItem", state_chunk.last_field())) {
        elem.tid("ulStateID").fnv(HashType::Value);
        elem.u8x("bIsCustom");
        elem.tid("ulStateInstanceID").fnv(HashType::None);
    }
}

void read_feedback_info(Object& obj, HircClass& cls) {
    // CAkParameterNodeBase::ReadFeedbackInfo (v125 and older)
    if (!obj.root().feedback()) {
        return;  // CAkBankMgr::BankHasFeedback; v26 has no flag, a fake one is used
    }
    Object& info = obj.node("FeedbackInfo");

    if (cls.version <= 26) {
        info.u32x("uSize");
        const auto count = info.last_int() / 4;
        for (std::int64_t i = 0; i < count; ++i) {
            info.tid("unknown");  // must be an ID, not seen
        }
        info.f32("unknown");
        return;
    }

    info.tid("BusId").fnv(HashType::Bus);  // unused in v112+
    if (cls.version <= 56 && info.last_int() != 0) {
        info.f32("fFeedbackVolume");
        info.f32("fFeedbackModifierMin");
        info.f32("fFeedbackModifierMax");
        info.f32("fFeedbackLPF");
        info.f32("fFeedbackLPFModMin");
        info.f32("fFeedbackLPFModMax");
    }
}

void set_initial_rtpc(Object& parent, HircClass& cls, bool modulator) {
    // SetInitialRTPC<CAkParameterNodeBase>, AK::RTPC::ReadRtpcCurves<> (v144+).
    // The SDK copies this code for buses, layers, attenuations, effects and
    // modulators; only modulators read a different parameter table.
    Object& obj = parent.node("InitialRTPC");
    const auto version = cls.version;
    const Defs& defs = obj.root().defs();

    if (version <= 36) {
        obj.u32("ulNumRTPC");
    } else if (version <= 141) {
        obj.u16("ulNumRTPC");
    } else {
        obj.u16("uNumCurves");
    }

    for (Object& elem : obj.list("pRTPCMgr", "RTPC", obj.last_field())) {
        if (version <= 36) {
            parse_plugin(elem, "FXID");
        } else if (version <= 48) {
            parse_plugin(elem, "FXID");
            elem.u8x("_bIsRendered");
        }

        // gamevar/rtpc = hashname, modulator = guidname
        elem.tid("RTPCID").fnv(HashType::GameVariable);

        if (version > 89) {
            elem.u8x("rtpcType").fmt(defs.rtpc_type());
            elem.u8x("rtpcAccum").fmt(defs.rtpc_accum());
        }

        if (version <= 89) {
            elem.u32x("ParamID").fmt(defs.rtpc_parameter_id());
        } else if (version <= 113) {
            elem.u8x("ParamID").fmt(defs.rtpc_parameter_id());
        } else {
            elem.var("ParamID").fmt(modulator ? luts::AkRTPC_ModulatorParamID : defs.rtpc_parameter_id());
        }

        elem.sid("rtpcCurveID");

        if (version <= 36) {
            elem.u32x("eScaling").fmt(defs.curve_scaling());
            elem.u32("ulSize");
        } else {
            elem.u8x("eScaling").fmt(defs.curve_scaling());
            elem.u16("ulSize");
        }
        parse_rtpc_graph(elem);
    }
}

void set_node_base_params(Object& parent, HircClass& cls) {
    // CAkParameterNodeBase::SetNodeBaseParams
    Object& obj = parent.node("NodeBaseParams");
    const auto version = cls.version;

    cls.invoke(cls.set_initial_fx_params, obj);
    if (version > 136) {
        cls.invoke(cls.set_initial_metadata_params, obj);
    }
    if (version > 89 && version <= 145) {
        obj.u8x("bOverrideAttachmentParams");
    }

    obj.tid("OverrideBusId").fnv(HashType::Bus);
    obj.tid("DirectParentID").fnv(HashType::None);

    if (version <= 56) {
        obj.u8("ucPriority");
        obj.u8("bPriorityOverrideParent");
        obj.u8("bPriorityApplyDistFactor");
        obj.s8("iDistOffset");
    } else if (version <= 89) {
        obj.u8x("bPriorityOverrideParent");
        obj.u8x("bPriorityApplyDistFactor");
    } else {
        obj.u8x("byBitVector")
            .bit("bPriorityOverrideParent", obj.last_int(), 0)
            .bit("bPriorityApplyDistFactor", obj.last_int(), 1)
            .bit("bOverrideMidiEventsBehavior", obj.last_int(), 2)
            .bit("bOverrideMidiNoteTracking", obj.last_int(), 3)
            .bit("bEnableMidiNoteTracking", obj.last_int(), 4)
            .bit("bIsMidiBreakLoopOnNoteOff", obj.last_int(), 5);
    }

    cls.invoke(cls.set_initial_params, obj);

    // CAkParameterNode::SetPositioningParams in v122 and older, same code
    set_positioning_params(obj, cls);

    if (version > 65) {
        cls.invoke(cls.set_aux_params, obj);
    }

    cls.invoke(cls.set_adv_settings_params, obj);

    if (version <= 52) {
        // inline'd, similar to ReadStateChunk
        Object& state_chunk = obj.node("StateChunk");
        if (version <= 36) {
            state_chunk.u32x("eStateSyncType?").fmt(luts::AkSyncType);
            state_chunk.u32("ulNumStates");
        } else {
            state_chunk.u8x("eStateSyncType").fmt(luts::AkSyncType);
            state_chunk.u16("ulNumStates");
        }
        read_old_state_items(state_chunk);
    } else if (version <= 122) {
        parameter_node_base_read_state_chunk(obj, cls);
    } else if (version <= 126) {
        state_aware_read_state_chunk(obj, cls);
    } else {
        cls.invoke(cls.read_state_chunk, obj);
    }

    set_initial_rtpc(obj, cls);

    if (version <= 126) {
        read_feedback_info(obj, cls);
    }
}

void set_positioning_params(Object& parent, HircClass& cls) {
    // CAkParameterNodeBase::SetPositioningParams
    Object& obj = parent.node("PositioningParams");
    const auto version = cls.version;

    Field& field = obj.u8x(version <= 122 ? "uByVector" : "uBitsPositioning");
    const auto bits = obj.last_int();
    set_positioning_bits(field, version, bits);

    if ((bits & 1) == 0) {
        return;  // doesn't override parent
    }

    if (version <= 56) {
        // BaseGenParams
        obj.s32("uCenterPct");
        obj.f32("fPAN_RL");
        obj.f32("fPAN_FR");
    }

    bool has_3d = false;
    if (version <= 72) {
        obj.u8x("cbIs3DPositioningAvailable");
        has_3d = obj.last_int() != 0;
        if (!has_3d) {
            obj.u8x("bIsPannerEnabled");
        }
    } else if (version <= 89) {
        obj.u8x("cbIs2DPositioningAvailable");
        const bool has_2d = obj.last_int() != 0;
        obj.u8x("cbIs3DPositioningAvailable");
        has_3d = obj.last_int() != 0;
        if (has_2d) {
            obj.u8x("bPositioningEnablePanner");
        }
    } else if (version <= 122) {
        has_3d = ((bits >> 3) & 1) != 0;
    } else if (version <= 129) {
        has_3d = ((bits >> 4) & 1) != 0;
    } else {
        has_3d = ((bits >> 1) & 1) != 0;
    }

    if (has_3d) {
        set_3d_params(obj, cls, bits);
    }
}

void parameter_node_set_initial_metadata_params(Object& obj, HircClass& /*cls*/) {
    // CAkParameterNode::SetInitialMetadataParams (v140+)
    obj.u8x("bIsOverrideParentMetadata");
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

void effect_slots_set_initial_values(Object& obj, HircClass& cls) {
    // CAkEffectSlots::SetInitialValues, AkOwnedEffectSlots::SetInitialValues (v150)
    obj.u8("uNumFx");
    const auto count = obj.last_int();
    if (count <= 0) {
        return;
    }

    obj.u8x(cls.version <= 145 ? "bitsFXBypass" : "bBypassAll");

    for (Object& elem : obj.list("pFXChunk", "FXChunk", count)) {
        elem.u8("uFXIndex");
        elem.tid("fxID");
        if (cls.version <= 145) {
            elem.u8x("bIsShareSet");
            elem.u8x("_bIsRendered");  // unused, effects can't render
        } else {
            // the bits come from the parent's last value, not from this field
            elem.u8x("bitVector").bit("bBypass", obj.last_int(), 0).bit("bShareSet", obj.last_int(), 1);
        }
    }
}

}  // namespace wwiser::detail::hirc
