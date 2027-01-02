#include "plugins.h"

#include "../defs/luts.h"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <string_view>

// Parameter blocks of Audiokinetic plugins. Plugins live in
// separate libraries and change independently of the bank version, so their
// layout is mostly told apart by block size. Values marked "db" use
// value = pow(10, f * 0.05) in the SDK.

namespace wwiser::detail {
namespace {

void read_f32s(Object& obj, std::initializer_list<std::string_view> names) {
    for (const auto name : names) {
        obj.f32(std::string(name));
    }
}

Object& params_node(Object& parent, std::string name, std::int64_t size) {
    return parent.node(std::move(name)).bound(size);
}

// AkSineTone
void sine_params(Object& parent, std::int64_t size) {
    // CAkFxSrcSineParams::SetParamsBlock
    Object& obj = params_node(parent, "AkSineFXParams", size);
    read_f32s(obj, {"fFrequency", "fGain", "fDuration"});
    obj.u32x("uChannelMask").fmt(formats::channel_config);
    obj.consume();
}

// AkSoundEngineDLL (part of the engine)
void silence_params(Object& parent, std::int64_t size) {
    // CAkFxSrcSilenceParams::SetParamsBlock
    Object& obj = params_node(parent, "AkFXSrcSilenceParams", size);
    read_f32s(obj, {"fDuration", "fRandomizedLengthMinus", "fRandomizedLengthPlus"});
    obj.consume();
}

// AkToneGen
void tone_gen_params(Object& parent, std::int64_t size) {
    // CAkToneGenParams::SetParamsBlock
    Object& obj = params_node(parent, "AkToneGenParams", size);
    read_f32s(obj, {"fGain", "fStartFreq", "fStopFreq", "fStartFreqRandMin", "fStartFreqRandMax"});
    obj.u8x("bFreqSweep");
    obj.u32x("eGenSweep").fmt(luts::CAkToneGen__AkToneGenSweep);
    read_f32s(obj, {"fStopFreqRandMin", "fStopFreqRandMax"});
    obj.u32x("eGenType").fmt(luts::CAkToneGen__AkToneGenType);
    obj.u32x("eGenMode").fmt(luts::CAkToneGen__AkToneGenMode);
    read_f32s(obj, {"fFixDur", "fAttackDur", "fDecayDur", "fSustainDur", "fSustainVal", "fReleaseDur"});
    if (size == 0x45) {  // v72+ (0x41 before)
        obj.u32x("uChannelMask").fmt(formats::channel_config);
    }
    obj.consume();
}

// AkParametricEQ
void parametric_eq_params(Object& parent, std::int64_t size) {
    // CAkParameterEQFXParams::SetParamsBlock, CAkParametricEQFXParams (v168+)
    Object& obj = params_node(parent, "AkParameterEQFXParams", size);
    const auto version = obj.root().version();

    if (version <= 168) {
        for (Object& band : obj.list("Band", "EQModuleParams", 3)) {
            band.u32x("eFilterType").fmt(luts::CAkParameterEQ__AkFilterType);
            read_f32s(band, {"fGain", "fFrequency", "fQFactor"});
            band.u8x("bOnOff");
        }
        obj.f32("fOutputLevel");
        if (version > 26) {
            obj.u8x("bProcessLFE");
        }
    } else if (version <= 169) {
        obj.f32("fOutputLevel");
        obj.u8x("bProcessLFE");
        for (Object& band : obj.list("Band", "EQModuleParams", 8)) {
            band.u8x("bOnOff");
            band.u32x("gap0");
            band.u32x("uRolloff");
            read_f32s(band, {"fGain", "fFrequency", "fQFactor"});
        }
    } else {
        obj.f32("fOutputGain");  // calculated from fOutputLevel
        obj.u8x("bProcessLFE");
        obj.tid("uSidechainId");
        obj.u8x("bSidechainGlobalScope");
        obj.u8x("uNumBands");
        const auto count = obj.last_int();
        obj.u32x("uBandEnabledBitfield");
        obj.u32x("uBandDynamicsEnabledBitfield");
        for (Object& band : obj.list("Band", "EQModuleParams", count)) {
            band.u8x("gap0");
            band.u8x("uBandRolloff");
            read_f32s(band, {"fBandFrequency", "fBandGainDb", "fBandQFactor"});
        }
    }
    obj.consume();
}

// AkDelay
void delay_params(Object& parent, std::int64_t size) {
    // CAkDelayFXParams::SetParamsBlock
    Object& obj = params_node(parent, "AkDelayFXParams", size);
    read_f32s(obj, {"NonRTPC.fDelayTime", "RTPC.fFeedback", "RTPC.fWetDryMix", "RTPC.fOutputLevel"});
    obj.u8x("RTPC.bFeedbackEnabled");
    if (size == 0x12) {  // 0x11 in v26
        obj.u8x("NonRTPC.bProcessLFE");
    }
    obj.consume();
}

// AkPeakLimiter
void peak_limiter_params(Object& parent, std::int64_t size) {
    // CAkPeakLimiterFXParams::SetParamsBlock
    Object& obj = params_node(parent, "AkPeakLimiterFXParams", size);
    read_f32s(obj, {"RTPC.fThreshold", "RTPC.fRatio", "NonRTPC.fLookAhead", "RTPC.fRelease", "RTPC.fOutputLevel"});
    obj.u8x("NonRTPC.bProcessLFE");
    obj.u8x("NonRTPC.bChannelLink");
    obj.consume();
}

// AkMatrixReverb
void fdn_reverb_params(Object& parent, std::int64_t size) {
    // CAkFDNReverbFXParams::SetParamsBlock
    Object& obj = params_node(parent, "AkFDNReverbFXParams", size);
    const auto version = obj.root().version();

    read_f32s(obj, {"RTPC.fReverbTime", "RTPC.fHFRatio"});
    std::int64_t delays = 0;
    if (version <= 26) {
        obj.u32("unknown");
    } else {
        obj.u32("NonRTPC.uNumberOfDelays");
        delays = obj.last_int();
    }

    read_f32s(obj, {"RTPC.fDryLevel", "RTPC.fWetLevel", "NonRTPC.fPreDelay"});
    obj.u8x("NonRTPC.uProcessLFE");

    std::int64_t delay_mode = 0;
    if (version <= 26) {
        obj.u32("unknown");
        obj.u32("unknown");
    } else {
        obj.u32x("NonRTPC.uDelayLengthsMode").fmt(luts::CAkFDNReverbFX__AkDelayLengthsMode);
        delay_mode = obj.last_int();
    }

    if (delay_mode == 1) {
        for (std::int64_t i = 0; i < delays; ++i) {
            obj.f32("RTPC.fDelayTime");
        }
    }
    obj.consume();
}

// AkRoomVerb
void room_verb_params(Object& parent, std::int64_t size) {
    // CAkRoomVerbFXParams::SetParamsBlock
    Object& obj = params_node(parent, "AkStereoDelayFXParams", size);  // sic

    read_f32s(obj.node("RTPCParams"), {"fDecayTime",   "fHFDamping",   "fDiffusion",   "fStereoWidth", "fFilter1Gain",
                                       "fFilter1Freq", "fFilter1Q",    "fFilter2Gain", "fFilter2Freq", "fFilter2Q",
                                       "fFilter3Gain", "fFilter3Freq", "fFilter3Q",    "fFrontLevel",  "fRearLevel",
                                       "fCenterLevel", "fLFELevel",    "fDryLevel",    "fERLevel",     "fReverbLevel"});

    Object& invariant = obj.node("InvariantParams");
    invariant.u8x("bEnableEarlyReflections");
    invariant.u32("uERPattern");
    read_f32s(invariant, {"fReverbDelay", "fRoomSize", "fERFrontBackDelay", "fDensity", "fRoomShape"});
    invariant.u32("uNumReverbUnits");
    invariant.u8x("bEnableToneControls");
    for (const char* filter : {"eFilter1", "eFilter2", "eFilter3"}) {
        invariant.u32x(std::string(filter) + "Pos").fmt(luts::CAkRoomVerbFX__FilterInsertType);
        invariant.u32x(std::string(filter) + "Curve").fmt(luts::CAkRoomVerbFX__FilterCurveType);
    }
    read_f32s(invariant, {"fInputCenterLevel", "fInputLFELevel"});

    read_f32s(obj.node("AlgorithmTunings"),
              {"fDensityDelayMin", "fDensityDelayMax", "fDensityDelayRdmPerc", "fRoomShapeMin", "fRoomShapeMax",
               "fDiffusionDelayScalePerc", "fDiffusionDelayMax", "fDiffusionDelayRdmPerc", "fDCFilterCutFreq",
               "fReverbUnitInputDelay", "fReverbUnitInputDelayRmdPerc"});
    obj.consume();
}

// AkFlanger
void flanger_params(Object& parent, std::int64_t size) {
    // CAkFlangerFXParams::SetParamsBlock
    Object& obj = params_node(parent, "AkFlangerFXParams", size);
    read_f32s(obj, {"NonRTPC.fDelayTime", "RTPC.fDryLevel", "RTPC.fFfwdLevel", "RTPC.fFbackLevel", "RTPC.fModDepth",
                    "RTPC.modParams.lfoParams.fFrequency"});
    obj.u32x("RTPC.modParams.lfoParams.eWaveform").fmt(luts::CAkFlangerFX__Waveform);
    read_f32s(obj, {"RTPC.modParams.lfoParams.fSmooth", "RTPC.modParams.lfoParams.fPWM",
                    "RTPC.modParams.phaseParams.fPhaseOffset"});
    obj.u32x("RTPC.modParams.phaseParams.ePhaseMode").fmt(luts::CAkFlangerFX__PhaseMode);
    read_f32s(obj, {"RTPC.modParams.phaseParams.fPhaseSpread", "RTPC.fOutputLevel", "RTPC.fWetDryMix"});
    obj.u8x("NonRTPC.bEnableLFO");
    obj.u8x("NonRTPC.bProcessCenter");
    obj.u8x("NonRTPC.bProcessLFE");
    obj.consume();
}

void guitar_filter_bands(Object& obj, std::string name) {
    for (Object& band : obj.list(std::move(name), "AkFilterBand", 3)) {
        band.u32x("eFilterType").fmt(luts::CAkGuitarDistortion__AkFilterType);
        read_f32s(band, {"fGain", "fFrequency", "fQFactor"});
        band.u8x("bOnOff");
    }
}

// AkGuitarDistortion
void guitar_distortion_params(Object& parent, std::int64_t size) {
    // CAkGuitarDistortionFXParams::SetParamsBlock
    Object& obj = params_node(parent, "AkGuitarDistortionFXParams", size);
    guitar_filter_bands(obj, "PreEQ");
    guitar_filter_bands(obj, "PostEQ");

    Object& distortion = obj.node("AkDistortionParams");
    distortion.u32x("eDistortionType").fmt(luts::CAkGuitarDistortion__AkDistortionType);
    read_f32s(distortion, {"fDrive", "fTone", "fRectification", "fOutputLevel", "fWetDryMix"});
    obj.consume();
}

// AkConvolutionReverb
void convolution_reverb_params(Object& parent, std::int64_t size) {
    // CAkConvolutionReverbFXParams::SetParamsBlock
    Object& obj = params_node(parent, "AkConvolutionReverbFXParams", size);
    read_f32s(obj, {"fPreDelay", "fFrontRearDelay", "fStereoWidth", "fInputCenterLevel", "fInputLFELevel"});
    if (size >= 0x34) {  // v120+
        obj.f32("fInputStereoWidth");
    }
    read_f32s(obj, {"fFrontLevel", "fRearLevel", "fCenterLevel", "fLFELevel", "fDryLevel", "fWetLevel"});
    obj.u32x("eAlgoType").fmt(luts::CAkConvolutionReverbFX__AkConvolutionAlgoType);
    if (size >= 0x38) {  // ~v135
        obj.f32("unknown?");
    }
    if (size >= 0x39) {  // ~v145
        obj.u8x("unknown?");
    }
    obj.consume();
}

// AkSoundEngineDLL
void meter_params(Object& parent, std::int64_t size) {
    // CAkMeterFXParams::SetParamsBlock
    Object& obj = params_node(parent, "AkMeterFXParams", size);

    if (size < 0x20) {  // v56+, size 0x19+
        read_f32s(obj, {"RTPC.fAttack", "RTPC.fRelease", "RTPC.fMin", "RTPC.fMax", "RTPC.fHold"});
        if (size >= 0x1C) {  // v144+
            obj.u8x("RTPC.bInfiniteHold");
        }
        obj.u8x("NonRTPC.eMode").fmt(luts::CAkMeterFX__AkMeterMode);
        if (size >= 0x1B) {  // v125+
            obj.u8x("NonRTPC.eScope").fmt(luts::CAkMeterFX__AkMeterScope);
        }
        if (size >= 0x1A) {
            obj.u8x("NonRTPC.bApplyDownstreamVolume");
        }
        obj.u32x("NonRTPC.uGameParamID");
    } else if (size < 0x28) {  // v172+
        obj.u16("MeterParams.gap4");
        obj.u32("MeterParams.mixdownCfg.uFullCfg");
        obj.u8x("MeterParams.bApplyDownstreamVolume");
        obj.u8x("MeterParams.bInfiniteHold");
        obj.u32x("BallisticParams.uGameParamID");
        read_f32s(obj, {"BallisticParams.fAttack", "BallisticParams.fHold", "BallisticParams.fRelease",
                        "BallisticParams.fMin", "BallisticParams.fMax"});
    } else {  // v176+
        obj.u16("MeterParams.gap4");
        obj.u32("MeterParams.mixdownCfg.uFullCfg");
        obj.u8x("MeterParams.bApplyDownstreamVolume");
        obj.u8x("MeterParams.bInfiniteHold");
        obj.f32("MeterParams.fInputGain");
        obj.u32x("BallisticParams.uGameParamID");
        read_f32s(obj, {"BallisticParams.fAttack", "BallisticParams.fHold", "BallisticParams.fRelease",
                        "BallisticParams.fMin", "BallisticParams.fMax", "BallisticParams.fGain"});
    }
    obj.consume();
}

// AkStereoDelay
void stereo_delay_params(Object& parent, std::int64_t size) {
    // CAkStereoDelayFXParams::SetParamsBlock
    Object& obj = params_node(parent, "AkStereoDelayFXParams", size);
    for (Object& channel : obj.list("StereoDelayParams", "AkStereoDelayChannelParams", 2)) {
        channel.u32x("eInputType").fmt(luts::CAkStereoDelayFX__AkInputChannelType);  // own array in SDK
        read_f32s(channel, {"fDelayTime", "fFeedback", "fCrossFeed"});
    }
    obj.u32x("eFilterType").fmt(luts::CAkStereoDelayFX__AkFilterType);
    read_f32s(obj.node("AkStereoDelayFilterParams"), {"fFilterGain", "fFilterFrequency", "fFilterQFactor"});
    read_f32s(obj, {"fDryLevel", "fWetLevel", "fFrontRearBalance"});
    obj.u8x("bEnableFeedback");
    obj.u8x("bEnableCrossFeed");
    obj.consume();
}

// AkGain
void gain_params(Object& parent, std::int64_t size) {
    // CAkGainFXParams::SetParamsBlock
    Object& obj = params_node(parent, "AkGainFXParams", size);
    read_f32s(obj, {"fFullbandGain", "fLFEGain"});
    obj.consume();
}

// AkHarmonizer (v62+)
void harmonizer_params(Object& parent, std::int64_t size) {
    // CAkHarmonizerFXParams::SetParamsBlock
    Object& obj = params_node(parent, "AkHarmonizerFXParams", size);
    for (Object& voice : obj.list("Voice", "AkPitchVoiceParams", 2)) {
        voice.u8x("bEnable");
        read_f32s(voice, {"fPitchFactor", "fGain"});
        Object& filter = voice.node("AkVoiceFilterParams");
        filter.u32x("eFilterType").fmt(luts::CAkHarmonizerFX__AkFilterType_0);
        read_f32s(filter, {"fFilterGain", "fFilterFrequency", "fFilterQFactor"});
    }
    obj.u32x("eInputType").fmt(luts::CAkHarmonizerFX__AkInputType);
    read_f32s(obj, {"fDryLevel", "fWetLevel"});
    obj.u32("uWindowSize");
    obj.u8x("bProcessLFE");
    obj.u8x("bSyncDry");
    obj.consume();
}

void synth_one_oscillator(Object& obj, const std::string& osc) {
    obj.u8x("e" + osc + "Waveform").fmt(luts::CAkSynthOne__AkSynthOneWaveType);
    obj.u8x("b" + osc + "Invert");
    obj.u32("i" + osc + "Transpose");
    obj.f32("f" + osc + "Level");
    obj.f32("f" + osc + "Pwm");
}

// AkSynthOne
void synth_one_params(Object& parent, std::int64_t size) {
    // CAkSynthOneParams::SetParamsBlock
    Object& obj = params_node(parent, "AkSynthOneParams", size);
    obj.u8x("eFreqMode").fmt(luts::CAkSynthOne__AkSynthOneFrequencyMode);
    obj.f32("fBaseFreq");
    obj.u8x("eOpMode").fmt(luts::CAkSynthOne__AkSynthOneOperationMode);
    obj.f32("fOutputLevel");
    obj.u8x("eNoiseType").fmt(luts::CAkSynthOne__AkSynthOneNoiseType);
    read_f32s(obj, {"fNoiseLevel", "fFmAmount"});
    obj.u8x("bOverSampling");
    synth_one_oscillator(obj, "Osc1");
    synth_one_oscillator(obj, "Osc2");
    obj.consume();
}

void audio_input_params(Object& parent, std::int64_t size) {
    // CAkFxSrcAudioInputParams::SetParamsBlock
    Object& obj = params_node(parent, "AkFXSrcAudioInputParams", size);
    obj.f32("fGain");
    obj.consume();
}

void trash_delay_params(Object& parent, std::int64_t size) {
    // iZTrashDelayFXParams::SetParamsBlock
    Object& obj = params_node(parent, "iZTrashDelayFXParams", size);
    read_f32s(obj,
              {"fDryOut", "fWetOut", "fLowCutoff", "fLowQ", "fHighCutoff", "fHighQ", "fAmount", "fFeedback", "fTrash"});
    obj.u32x("bHasChanged");
    obj.consume();
}

using ParamsReader = void (*)(Object&, std::int64_t);

struct PluginParams {
    std::int64_t plugin_id;
    ParamsReader reader;
};

// Parameter readers by plugin id. CREVFxSrcModelPlayerParams is left out.
constexpr auto kPluginParams = std::to_array<PluginParams>({
    {0x00640002, sine_params},
    {0x00650002, silence_params},
    {0x00660002, tone_gen_params},
    {0x00690003, parametric_eq_params},
    {0x006A0003, delay_params},
    {0x006E0003, peak_limiter_params},
    {0x00730003, fdn_reverb_params},
    {0x00760003, room_verb_params},
    {0x007D0003, flanger_params},
    {0x007E0003, guitar_distortion_params},
    {0x007F0003, convolution_reverb_params},
    {0x00810003, meter_params},
    {0x00870003, stereo_delay_params},
    {0x008B0003, gain_params},
    {0x008A0003, harmonizer_params},
    {0x00940002, synth_one_params},
    {0x00C80002, audio_input_params},
    {0x00041033, trash_delay_params},
});

}  // namespace

void parse_plugin_params(Object& obj, std::int64_t plugin_id, std::string size_name, std::string params_name,
                         bool always) {
    if (plugin_id == 0 || (plugin_id < 0 && !always)) {
        return;
    }

    obj.u32x(std::move(size_name));
    const auto size = obj.last_int();
    if (size == 0) {
        return;
    }

    const auto it = std::ranges::find(kPluginParams, plugin_id, &PluginParams::plugin_id);
    if (it != kPluginParams.end()) {
        it->reader(obj, size);
        return;
    }
    // others, e.g. Motion Source (0x01990002): rumble/force feedback config
    obj.node("AkPluginParam").gap(std::move(params_name), size);
}

}  // namespace wwiser::detail
