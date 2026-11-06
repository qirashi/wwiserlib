#include "chunks.h"

#include "../defs/luts.h"
#include "hirc/hirc.h"
#include "plugins.h"

#include <format>

// Project-wide settings chunks, usually in Init.bnk: STMG, ENVS, FXPR.

namespace wwiser::detail {
namespace {

using hirc::parse_rtpc_graph;

void read_state_groups(Object& chunk, std::uint32_t version) {
    chunk.u32("ulNumStateGroups");
    for (Object& group : chunk.list("StateGroups", "AkStateGroup", chunk.last_field())) {
        group.sid("ulStateGroupID").fnv(HashType::Variable);
        group.u32("DefaultTransitionTime");

        if (version <= 52) {
            group.u32("ulNumCustomStates");
            for (Object& custom : group.list("mapTransitions", "AkStateTransition", group.last_field())) {
                custom.tid("ulStateType");  // ulStateID
                Field& type = version <= 48 ? custom.u32("eHircType") : custom.u8x("eHircType");
                type.fmt(chunk.root().defs().hirc_type());
                custom.u32("dwSectionSize");
                hirc::read_state(custom.node("state"));
            }
        }

        group.u32("ulNumTransitions");
        for (Object& transition : group.list("mapTransitions", "AkStateTransition", group.last_field())) {
            transition.tid("StateFrom").fnv(HashType::Value);
            transition.tid("StateTo").fnv(HashType::Value);
            transition.u32("TransitionTime");
        }
    }
}

void read_switch_groups(Object& chunk, std::uint32_t version) {
    chunk.u32("ulNumSwitchGroups");
    for (Object& group : chunk.list("pItems", "SwitchGroups", chunk.last_field())) {
        group.tid("SwitchGroupID").fnv(HashType::Variable);
        group.tid("rtpcID").fnv(HashType::GameVariable);
        if (version > 89) {
            group.u8x("rtpcType").fmt(chunk.root().defs().rtpc_type());
        }
        group.u32("ulSize");
        parse_rtpc_graph(group, "pSwitchMgr");
    }
}

void read_rtpc_ramping(Object& chunk, std::uint32_t version) {
    chunk.u32("ulNumParams");
    for (Object& param : chunk.list("pRTPCMgr", "RTPCRamping", chunk.last_field())) {
        // base definition of a game parameter, not modulators that use guidnames
        param.sid("RTPC_ID").fnv(HashType::BaseGameVariable);
        param.f32("fValue");
        if (version > 89) {
            param.u32("rampType").fmt(luts::AkTransitionRampingType);
            param.f32("fRampUp");
            param.f32("fRampDown");
            param.u8("eBindToBuiltInParam").fmt(chunk.root().defs().builtin_param());
        }
    }
}

void read_acoustic_textures(Object& chunk, std::uint32_t version) {
    if (version <= 118) {
        return;
    }
    chunk.u32("ulNumTextures");
    for (Object& texture : chunk.list("acousticTextures", "AkAcousticTexture", chunk.last_field())) {
        texture.sid("ID").fnv(HashType::AcousticTexture);
        if (version <= 122) {
            for (const char* name :
                 {"OnOffBand1", "OnOffBand2", "OnOffBand3", "FilterTypeBand1", "FilterTypeBand2", "FilterTypeBand3"}) {
                texture.u16(name);
            }
            for (const char* name :
                 {"FrequencyBand1", "FrequencyBand2", "FrequencyBand3", "QFactorBand1", "QFactorBand2", "QFactorBand3",
                  "GainBand1", "GainBand2", "GainBand3", "OutputGain"}) {
                texture.f32(name);
            }
        } else {
            for (const char* name : {"fAbsorptionOffset", "fAbsorptionLow", "fAbsorptionMidLow", "fAbsorptionMidHigh",
                                     "fAbsorptionHigh", "fScattering"}) {
                texture.f32(name);
            }
        }
    }
}

void read_reverberators(Object& chunk, std::uint32_t version) {
    if (version <= 118 || version > 122) {
        return;
    }
    chunk.u32("ulNumReverberator");
    for (Object& reverb : chunk.list("pObjects", "AkDiffuseReverberator", chunk.last_field())) {
        reverb.sid("ID").fnv(HashType::AcousticTexture);
        for (const char* name :
             {"Time", "HFRatio", "DryLevel", "WetLevel", "Spread", "Density", "Quality", "Diffusion", "Scale"}) {
            reverb.f32(name);
        }
    }
}

std::string curve_type_name(const LutFormatter& lut, std::int64_t key) {
    return std::string(lut.find(key).value_or("?"));
}

}  // namespace

void process_global_settings_chunk(Object& chunk) {
    // CAkBankMgr::ProcessGlobalSettingsChunk
    chunk.set_name("GlobalSettingsChunk");
    const auto version = chunk.root().version();

    if (version > 140) {
        chunk.u16x("uFilterBehavior").fmt(luts::AkFilterBehavior);
    }
    chunk.f32("fVolumeThreshold");
    if (version > 53) {
        chunk.u16("maxNumVoicesLimitInternal");  // u16MaxVoices
    }
    if (version > 126) {
        chunk.u16("maxNumDangerousVirtVoicesLimitInternal");  // u16MaxVirtVoices
    }
    if (version > 154) {
        chunk.f32("fHSFEmphasis");
    }

    read_state_groups(chunk, version);
    read_switch_groups(chunk, version);
    if (version <= 38) {
        return;
    }
    read_rtpc_ramping(chunk, version);
    read_acoustic_textures(chunk, version);
    read_reverberators(chunk, version);
}

void process_env_settings_chunk(Object& chunk) {
    // CAkBankMgr::ProcessEnvSettingsChunk
    chunk.set_name("EnvSettingsChunk");
    const auto version = chunk.root().version();

    if (version > 154) {
        chunk.tid("attenuationID");
        return;
    }

    int max_x = 4;
    int max_y = 3;
    if (version <= 89) {
        max_x = 2;
        max_y = 2;
    } else if (version <= 150) {
        max_x = 2;
    }

    // CAkEnvironmentsMgr::ConversionTable
    Object& table = chunk.node("ConversionTable");
    const auto& scaling = chunk.root().defs().curve_scaling();
    for (int x = 0; x < max_x; ++x) {
        for (int y = 0; y < max_y; ++y) {
            Object& curve = table.node(std::format("ObsOccCurve[{}][{}]", curve_type_name(luts::eCurveXType, x),
                                                   curve_type_name(luts::eCurveYType, y)));
            curve.u8("bCurveEnabled");
            if (version <= 36) {
                curve.u32("eCurveScaling").fmt(scaling);
                curve.u32("ulCurveSize");
            } else {
                curve.u8("eCurveScaling").fmt(scaling);
                curve.u16("ulCurveSize");
            }
            parse_rtpc_graph(curve, "aPoints");
        }
    }
}

void process_fx_params_chunk(Object& chunk) {
    // CAkBankMgr::ProcessFxParamsChunk (v26-48)
    chunk.set_name("FxParamsChunk");
    const auto version = chunk.root().version();
    const Defs& defs = chunk.root().defs();

    chunk.u32("ulNumParamSets");
    for (Object& set : chunk.list("pParams", "FXParameterSet", chunk.last_field())) {
        set.tid("EnvID");
        parse_plugin(set, "FXID");
        parse_plugin_params(set, set.last_int(), "ulPresetSize", "pDataBlock");

        if (version > 46) {
            set.u32("ulNumBankData");
            for (Object& param : set.list("pParams", "Plugin", set.last_field())) {
                param.tid("FXParameterSetID");
                param.u32x("item");
            }
        }

        if (version <= 34) {
            set.u32("ulRTPCSize");
        } else {
            set.u16("ulRTPCSize");
        }
        for (Object& rtpc : set.list("pRTPCMgr", "RTPC", set.last_field())) {
            if (version <= 34) {
                parse_plugin(rtpc, "FXID");
            } else {
                rtpc.u32x("pBufferToFill");
                rtpc.u8("uFXIndex");
            }
            rtpc.tid("RTPCID").fnv(HashType::GameVariable);
            rtpc.u32x("ParamID").fmt(defs.rtpc_parameter_id());
            rtpc.sid("rtpcCurveID");
            if (version <= 34) {
                rtpc.u32("eScaling").fmt(defs.curve_scaling());
                rtpc.u32("ulSize");
            } else {
                rtpc.u8x("eScaling").fmt(defs.curve_scaling());
                rtpc.u16("ulSize");
            }
            parse_rtpc_graph(rtpc);
        }
    }
}

}  // namespace wwiser::detail
