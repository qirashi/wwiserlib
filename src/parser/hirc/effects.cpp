#include "hirc.h"

#include "../../defs/luts.h"
#include "../plugins.h"

#include <format>

// Share sets, modulators and devices: Attenuation, Fx Share Set ... Sidechain.

namespace wwiser::detail::hirc {
namespace {

int attenuation_curve_count(std::uint32_t version) {
    if (version <= 62)
        return 5;
    if (version <= 72)
        return 4;  // v65 unknown
    if (version <= 89)
        return 5;
    if (version <= 141)
        return 7;
    if (version <= 154)
        return 19;
    return 24;
}

void attenuation_set_initial_values(Object& parent, HircClass& cls) {
    // CAkAttenuation::SetInitialValues
    Object& obj = parent.node("AttenuationInitialValues");
    const auto version = cls.version;
    const Defs& defs = obj.root().defs();

    if (version > 136) {
        obj.u8x("bIsHeightSpreadEnabled");
    }

    obj.u8x("bIsConeEnabled");
    if ((obj.last_int() & 1) != 0) {
        Object& cone = obj.node("ConeParams");
        cone.f32("fInsideDegrees");  // fInsideAngle = ToRadians(degrees) * 0.5
        cone.f32("fOutsideDegrees");
        cone.f32("fOutsideVolume");
        cone.f32("LoPass");
        if (version > 89) {
            cone.f32("HiPass");
        }
    }

    for (int i = 0; i < attenuation_curve_count(version); ++i) {
        obj.s8(std::format("curveToUse[{}]", i));  // read as u8 but set to s8
    }

    if (version <= 36) {
        obj.u32x("NumCurves");
    } else {
        obj.u8x("NumCurves");
    }
    for (Object& curve : obj.list("curves", "CAkConversionTable", obj.last_field())) {
        if (version <= 36) {
            curve.u32x("eScaling").fmt(defs.curve_scaling());
            curve.u32("ulSize");
        } else {
            curve.u8x("eScaling").fmt(defs.curve_scaling());
            curve.u16("ulSize");
        }
        parse_rtpc_graph(curve);
    }

    set_initial_rtpc(obj, cls);  // SetInitialRTPC<CAkAttenuation>, inline'd in v113-
}

void fx_base_set_initial_values(Object& parent, HircClass& cls) {
    // CAkFxBase::SetInitialValues
    Object& obj = parent.node("FxBaseInitialValues");
    const auto version = cls.version;
    const Defs& defs = obj.root().defs();

    parse_plugin(obj, "fxID");
    parse_plugin_params(obj, obj.last_int(), "uSize", "pParamBlock");

    obj.u8("uNumBankData");
    for (Object& media : obj.list("media", "AkMediaMap", obj.last_field())) {
        media.u8("index");
        media.tid("sourceId").fnv(HashType::None);
    }

    set_initial_rtpc(obj, cls);  // SetInitialRTPC<CAkFxBase>, inline'd in v113-

    if (version <= 89) {
        return;
    }
    if (version <= 126) {
        if (version > 122) {
            obj.u8x("_unused");
            obj.u8x("_unused");
        }
        obj.u16("ulNumInit");
        for (Object& init : obj.list("rtpcinit", "RTPCInit", obj.last_field())) {
            if (version <= 113) {
                init.u8x("ParamID").fmt(defs.rtpc_parameter_id());
            } else {
                init.var("ParamID").fmt(defs.rtpc_parameter_id());
            }
            init.f32("fInitValue");
        }
        return;
    }

    cls.invoke(cls.read_state_chunk, obj);

    obj.u16("numValues");
    for (Object& value : obj.list("propertyValues", "PluginPropertyValue", obj.last_field())) {
        value.var("propertyId").fmt(defs.rtpc_parameter_id());
        value.u8x("rtpcAccum").fmt(defs.rtpc_accum());
        value.f32("fValue");
    }
}

void modulator_set_initial_values(Object& parent, HircClass& cls) {
    // CAkModulator::SetInitialValues (v112+)
    Object& obj = parent.node("ModulatorInitialValues");
    prop_bundle_values(obj, true);
    prop_bundle_ranged(obj, true);
    set_initial_rtpc(obj, cls, true);  // SetInitialRTPC<CAkModulator>, inline'd in v113
}

void audio_device_set_initial_values(Object& parent, HircClass& cls) {
    // CAkAudioDevice::SetInitialValues (v140+)
    Object& obj = parent.node("AudioDeviceInitialValues");
    fx_base_set_initial_values(obj, cls);
    effect_slots_set_initial_values(obj, cls);
}

void sidechain_mix_set_initial_values(Object& parent, HircClass& /*cls*/) {
    // CAkSidechainMixIndexable::SetInitialValues (v168+)
    Object& obj = parent.node("SidechainMixInitialValues");
    obj.tid("uId");
    obj.u32x("channelCfg").fmt(luts::AkChannelConfigType);
}

void read_modulator(Object& obj, std::string_view name) {
    HircClass cls = create_class(obj, name, ClassBase::None);
    obj.sid("ulID").fnv(HashType::None);
    modulator_set_initial_values(obj, cls);  // callback in older versions, can only be this
}

}  // namespace

void read_attenuation(Object& obj) {
    // CAkBankMgr::StdBankRead<CAkAttenuation,CAkAttenuation>
    HircClass cls = create_class(obj, "CAkAttenuation", ClassBase::None);
    obj.sid("ulID").fnv(HashType::None);
    attenuation_set_initial_values(obj, cls);
}

void read_fx_share_set(Object& obj) {
    // CAkBankMgr::StdBankRead<CAkFxShareSet,CAkFxShareSet>
    HircClass cls = create_class(obj, "CAkFxShareSet", ClassBase::StateAware);
    obj.sid("ulID").fnv(HashType::Sfx);
    fx_base_set_initial_values(obj, cls);
}

void read_fx_custom(Object& obj) {
    // CAkBankMgr::StdBankRead<CAkFxCustom,CAkFxCustom>
    HircClass cls = create_class(obj, "CAkFxCustom", ClassBase::StateAware);
    obj.sid("ulID");  // seemingly not a hashname
    fx_base_set_initial_values(obj, cls);
}

void read_lfo_modulator(Object& obj) {
    // CAkBankMgr::StdBankRead<CAkLFOModulator,CAkModulator> (v112+)
    read_modulator(obj, "CAkLFOModulator");
}

void read_envelope_modulator(Object& obj) {
    // CAkBankMgr::StdBankRead<CAkEnvelopeModulator,CAkModulator> (v112+)
    read_modulator(obj, "CAkEnvelopeModulator");
}

void read_time_modulator(Object& obj) {
    // CAkBankMgr::StdBankRead<CAkTimeModulator,CAkModulator> (v132+)
    read_modulator(obj, "CAkTimeModulator");
}

void read_audio_device(Object& obj) {
    // CAkBankMgr::StdBankRead<CAkAudioDevice,CAkAudioDevice> (v118+)
    HircClass cls = create_class(obj, "CAkAudioDevice", ClassBase::StateAware);
    obj.sid("ulID").fnv(HashType::Sfx);
    if (cls.version <= 136) {
        fx_base_set_initial_values(obj, cls);
    } else {
        audio_device_set_initial_values(obj, cls);
    }
}

void read_sidechain_mix(Object& obj) {
    // CAkBankMgr::ReadSidechainMix (v168+)
    HircClass cls = create_class(obj, "CAkSidechainMixIndexable", ClassBase::None);
    obj.sid("ulID").fnv(HashType::None);
    sidechain_mix_set_initial_values(obj, cls);
}

}  // namespace wwiser::detail::hirc
