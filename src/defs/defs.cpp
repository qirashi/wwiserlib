#include <wwiser/defs.h>

#include "luts.h"

namespace wwiser {
namespace {

using namespace luts;

// Version thresholds: many enums insert new values in the
// middle, so the right table depends on the bank version.

const LutFormatter& pick_curve_scaling(std::uint32_t v) {
    if (v <= 62)
        return AkCurveScaling_062;
    if (v <= 65)
        return AkCurveScaling_065;
    return AkCurveScaling_072;
}

const LutFormatter& pick_prop_id(std::uint32_t v) {
    if (v <= 62)
        return AkPropID_062;
    if (v <= 65)
        return AkPropID_065;
    if (v <= 89)
        return AkPropID_088;
    if (v <= 113)
        return AkPropID_113;
    if (v <= 126)
        return AkPropID_126;
    if (v <= 145)
        return AkPropID_128;
    if (v <= 150)
        return AkPropID_150;
    if (v <= 154)
        return AkPropID_154;
    return AkPropID_168;
}

// Since v146 (Wwise 2023.1) RTPC and state parameter ids are AkPropIDs
// (no LFE: 1 Pitch, 2 LPF, 3 HPF), not the v135 table, which would show
// every id shifted; checked on v150 banks by accumType/inDb.
const LutFormatter& pick_rtpc_parameter_id(std::uint32_t v) {
    if (v <= 45)
        return AkRTPC_ParameterID_045;
    if (v <= 53)
        return AkRTPC_ParameterID_053;
    if (v <= 65)
        return AkRTPC_ParameterID_065;
    if (v <= 72)
        return AkRTPC_ParameterID_072;
    if (v <= 89)
        return AkRTPC_ParameterID_088;
    if (v <= 113)
        return AkRTPC_ParameterID_113;
    if (v <= 118)
        return AkRTPC_ParameterID_118;
    if (v <= 134)
        return AkRTPC_ParameterID_134;
    if (v <= 145)
        return AkRTPC_ParameterID_135;
    return pick_prop_id(v);
}

}  // namespace

Defs::Defs(std::uint32_t v) noexcept
    : curve_scaling_(&pick_curve_scaling(v)),
      rtpc_type_(v <= 140 ? &AkRtpcType_140 : &AkRtpcType_144),
      rtpc_parameter_id_(&pick_rtpc_parameter_id(v)),
      modulator_prop_id_(v <= 145 ? &AkModulatorPropID_112 : &AkModulatorPropID_150),
      rtpc_accum_(v <= 125 ? &AkRtpcAccum_125 : &AkRtpcAccum_128),
      action_type_(v <= 56 ? &AkActionType_056 : &AkActionType_062),
      source_type_(v <= 89 ? &AkBank__AKBKSourceType_088 : &AkBank__AKBKSourceType_112),
      prop_id_(&pick_prop_id(v)),
      hirc_type_(v <= 126 ? &AkBank__AKBKHircType_126 : &AkBank__AKBKHircType_128),
      builtin_param_(v <= 126 ? &AkBuiltInParam_126 : &AkBuiltInParam_128),
      clip_automation_type_(v <= 89 ? &AkClipAutomationType_088 : &AkClipAutomationType_112) {}

}  // namespace wwiser
