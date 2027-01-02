#include "hirc.h"

#include "../../defs/luts.h"

#include <utility>
#include <vector>

// Interactive music: Music Segment ... Music Random Sequence.

namespace wwiser::detail::hirc {
namespace {

// AkMusicFade
void read_music_fade(Object& obj, std::string name) {
    Object& fade = obj.node(std::move(name));
    fade.s32("transitionTime");
    fade.u32("eFadeCurve").fmt(luts::AkCurveInterpolation);
    fade.s32("iFadeOffset");
}

void music_node_set_music_node_params(Object& parent, HircClass& cls) {
    // CAkMusicNode::SetMusicNodeParams
    Object& obj = parent.node("MusicNodeParams");
    const auto version = cls.version;

    if (version > 89) {
        obj.u8x("uFlags")
            .bit("bOverrideParentMidiTempo", obj.last_int(), 1)
            .bit("bOverrideParentMidiTarget", obj.last_int(), 2)
            .bit("bMidiTargetTypeBus", obj.last_int(), 3);
    }

    set_node_base_params(obj, cls);
    set_children(obj, cls);

    Object& meter = obj.node("AkMeterInfo");
    meter.d64("fGridPeriod");
    meter.d64("fGridOffset");
    meter.f32("fTempo");
    meter.u8("uTimeSigNumBeatsBar");
    meter.u8("uTimeSigBeatValue");
    obj.u8x("bMeterInfoFlag");  // override meter

    obj.u32("NumStingers");
    for (Object& stinger : obj.list("pStingers", "CAkStinger", obj.last_field())) {
        stinger.tid("TriggerID").fnv(HashType::Trigger);
        stinger.tid("SegmentID").fnv(HashType::None);
        stinger.u32("SyncPlayAt").fmt(luts::AkSyncType);
        if (version > 62) {
            stinger.u32("uCueFilterHash");
        }
        stinger.s32("DontRepeatTime");
        stinger.u32("numSegmentLookAhead");
    }
}

// ------------------------------------------------------------------ Music Segment

void music_segment_set_initial_values(Object& parent, HircClass& cls) {
    // CAkMusicSegment::SetInitialValues
    Object& obj = parent.node("MusicSegmentInitialValues");
    const auto version = cls.version;

    music_node_set_music_node_params(obj, cls);

    obj.d64("fDuration");
    obj.u32("ulNumMarkers");
    for (Object& marker : obj.list("pArrayMarkers", "AkMusicMarkerWwise", obj.last_field())) {
        if (version <= 62) {
            marker.u32("id");  // may be an id too, but entry/exit use 0/1
        } else {
            marker.tid("id");
        }
        marker.d64("fPosition");

        // AK::ReadBankStringUtf8
        if (version <= 62) {
        } else if (version <= 136) {
            marker.u32("uStringSize");
            if (marker.last_int() > 0) {
                marker.str("pMarkerName", marker.last_int());
            }
        } else {
            marker.stz("pMarkerName");
        }
    }

    if (obj.root().custom() && version <= 129) {
        obj.u32("ulNumUnknown_custom");
        for (Object& elem : obj.list("p_unknown_custom", "Unknown_custom", obj.last_field())) {
            elem.u32("unknown");  // some id, may repeat
            elem.u32("unknown");
            elem.u32("unknown");  // always 0x40nnnnnn?
            elem.u32("unknown");
        }
    }
}

// ------------------------------------------------------------------ Music Track

void track_switch_info_set_trans_params(Object& parent, HircClass& /*cls*/) {
    // TrackSwitchInfo::SetTransParams (v112+)
    Object& obj = parent.node("TransParams");
    read_music_fade(obj, "srcFadeParams");
    obj.u32("eSyncType").fmt(luts::AkSyncType);
    obj.u32("uCueFilterHash");
    read_music_fade(obj, "destFadeParams");
}

void track_switch_info_set_switch_params(Object& parent, HircClass& /*cls*/) {
    // TrackSwitchInfo::SetSwitchParams (v112+)
    Object& obj = parent.node("SwitchParams");
    obj.u8x("eGroupType").fmt(luts::AkGroupType);
    obj.tid("uGroupID").fnv(HashType::Variable);
    obj.tid("uDefaultSwitch").fnv(HashType::Value);
    obj.u32("numSwitchAssoc");
    for (Object& assoc : obj.list("arSwitchAssoc", "TrackSwitchAssoc", obj.last_field())) {
        assoc.tid("ulSwitchAssoc").fnv(HashType::Value);
    }
}

void read_midi_flags(Object& obj, std::string name, bool has_target_bus) {
    Field& flags = obj.u8x(std::move(name));
    flags.bit("bOverrideParentMidiTempo", obj.last_int(), 1).bit("bOverrideParentMidiTarget", obj.last_int(), 2);
    if (has_target_bus) {
        flags.bit("bMidiTargetTypeBus", obj.last_int(), 3);
    }
}

void read_old_track_playlist(Object& obj) {
    obj.u32("numPlaylistItem");
    if (obj.last_int() > 0) {
        for (Object& item : obj.list("pPlaylist", "AkTrackSrcInfo", obj.last_field())) {
            item.u32("unknown");  // 0 even with N subtracks?
            item.tid("sourceID").fnv(HashType::None);
            item.d64("fPlayAt");
            item.d64("fBeginTrimOffset");
            item.d64("fEndTrimOffset");
            item.d64("fSrcDuration");
        }
    }
    obj.u32("unknown");  // flag
}

void read_track_playlist(Object& obj, std::uint32_t version) {
    obj.u32("numPlaylistItem");
    if (obj.last_int() <= 0) {
        return;
    }
    for (Object& item : obj.list("pPlaylist", "AkTrackSrcInfo", obj.last_field())) {
        item.u32("trackID");
        item.tid("sourceID").fnv(HashType::None);
        if (version > 150) {
            item.u32x("cacheID");  // part of a 128-bit hash
        }
        if (version > 132) {
            item.tid("eventID");
        }
        item.d64("fPlayAt");
        item.d64("fBeginTrimOffset");
        item.d64("fEndTrimOffset");
        item.d64("fSrcDuration");
    }
    obj.u32("numSubTrack");
}

void music_track_set_initial_values(Object& parent, HircClass& cls) {
    // CAkMusicTrack::SetInitialValues
    Object& obj = parent.node("MusicTrackInitialValues");
    const auto version = cls.version;

    if (version <= 89) {
    } else if (version <= 112) {
        read_midi_flags(obj, "uOverrides", false);
    } else if (version <= 152) {
        read_midi_flags(obj, "uFlags", true);
    }

    obj.u32("numSources");
    const auto sources = obj.last_int();

    if (version <= 26) {
        Object& indexes = obj.node("DataIndexes");
        for (std::int64_t i = 0; i < sources; ++i) {
            indexes.u32("dataIndex");
        }
    }

    for (Object& source : obj.list("pSource", "AkBankSourceData", sources)) {  // CAkMusicSource
        load_source(source, cls, true);
    }

    if (version > 152) {
        read_midi_flags(obj, "uFlags", true);
    }

    if (version > 26) {
        read_track_playlist(obj, version);
    }

    if (version > 62) {
        obj.u32("numClipAutomationItem");
        for (Object& item : obj.list("pItems", "AkClipAutomation", obj.last_field())) {
            item.u32("uClipIndex");
            item.u32x("eAutoType").fmt(obj.root().defs().clip_automation_type());
            item.u32("uNumPoints");
            parse_rtpc_graph(item, "pArrayGraphPoints");
        }
    }

    set_node_base_params(obj, cls);

    if (version <= 56) {
        obj.s16("Loop");
        obj.s16("LoopMod.min");
        obj.s16("LoopMod.max");
    }

    if (version <= 89) {
        obj.u32("eRSType").fmt(luts::AkMusicTrackRanSeqType);
    } else {
        obj.u8x("eTrackType").fmt(luts::AkMusicTrackType);
        if (obj.last_int() == 0x3) {                        // switch track
            track_switch_info_set_switch_params(obj, cls);  // CAkMusicTrack::SetSwitchParams
            track_switch_info_set_trans_params(obj, cls);   // CAkMusicTrack::SetTransParams
        }
    }

    if (version <= 172) {
        obj.s32("iLookAheadTime");
    }

    if (version <= 26) {
        read_old_track_playlist(obj);
    }
}

// ------------------------------------------------------------------ Music Switch

struct TreeShape {
    std::int64_t count_max;  // nodes that fit in the tree data
    std::int64_t depth;      // leaves are audio nodes
    std::int64_t item_size;
};

void read_tree_weights(Object& elem, std::uint32_t version) {
    // none in v29 (AoT2 test banks) and v37-45
    if ((version > 29 && version <= 36) || version > 45) {
        elem.u16("uWeight");
        elem.u16("uProbability");
    }
}

// AkDecisionTree::Node: a key, then children (index + count) or an audio node.
// The bank stores a flat array (node, its children, children of the first
// child...); this builds the actual tree.
void parse_tree_node(Object& obj, HircClass& cls, std::int64_t count, const TreeShape& shape, std::int64_t depth) {
    std::vector<std::pair<Object*, std::int64_t>> parents;
    for (Object& elem : obj.list("pNodes", "Node", count)) {
        const auto offset = static_cast<std::int64_t>(elem.position());
        const auto max_offset = elem.max_offset();

        elem.tid("key").fnv(HashType::Value);  // 0/default or gamesync

        // Trees should reach max depth, but some v122/v134 dialogue trees mix
        // depth 2 and 3, so detect audio node ids by the next value.
        const auto next = elem.peek32();
        const std::int64_t child_index = next & 0xFFFF;
        const std::int64_t child_count = (next >> 16) & 0xFFFF;
        const bool is_id = child_index > shape.count_max || child_count > shape.count_max;
        const bool is_over = max_offset && *max_offset != 0 && offset + child_count * shape.item_size > *max_offset;
        const bool is_max = depth == shape.depth;

        std::int64_t children = 0;
        if (is_max || is_id || is_over) {
            elem.tid("audioNodeId").fnv(HashType::None);
        } else {
            elem.u16("children.uIdx");
            elem.u16("children.uCount");
            children = elem.last_int();
        }
        read_tree_weights(elem, cls.version);
        parents.emplace_back(&elem, children);
    }

    for (const auto& [elem, children] : parents) {
        if (children > 0) {
            parse_tree_node(*elem, cls, children, shape, depth + 1);
        }
    }
}

void music_switch_set_arguments(Object& parent, std::int64_t count) {
    // CAkMusicSwitchCntr::SetArguments (v88+)
    Object& obj = parent.node("Arguments");
    const auto items = obj.list("pArguments", "AkGameSync", count).preload();
    for (Object* item : items) {
        item->tid("ulGroup").fnv(HashType::Variable);
    }
    for (Object* item : items) {
        item->u8x("eGroupType").fmt(luts::AkGroupType);
    }
}

void music_trans_aware_set_music_trans_node_params(Object& parent, HircClass& cls);

void music_switch_set_initial_values(Object& parent, HircClass& cls) {
    // CAkMusicSwitchCntr::SetInitialValues
    Object& obj = parent.node("MusicSwitchCntrInitialValues");

    music_trans_aware_set_music_trans_node_params(obj, cls);

    if (cls.version <= 72) {
        obj.u32x("eGroupType").fmt(luts::AkGroupType);
        obj.tid("ulGroupID").fnv(HashType::Variable);
        obj.tid("ulDefaultSwitch").fnv(HashType::Value);
        obj.u8x("bIsContinuousValidation");
        obj.u32("numSwitchAssocs");
        for (Object& assoc : obj.list("pAssocs", "AkMusicSwitchAssoc", obj.last_field())) {
            assoc.tid("switchID").fnv(HashType::Value);
            assoc.tid("nodeID").fnv(HashType::None);
        }
        return;
    }

    obj.u8x("bIsContinuePlayback");
    obj.u32("uTreeDepth");
    const auto depth = obj.last_int();
    music_switch_set_arguments(obj, depth);
    obj.u32x("uTreeDataSize");
    const auto size = obj.last_int();
    obj.u8x("uMode").fmt(luts::AkDecisionTree__Mode);
    set_decision_tree(obj, cls, size, depth);
}

// ------------------------------------------------------------------ Music Random Sequence

void read_transition_object(Object& rule, std::uint32_t version) {
    Object& obj = rule.node("AkMusicTransitionObject");

    if (version <= 26) {  // no idea what's going on with all those
        obj.u32("unknown");
    } else {
        obj.tid("segmentID").fnv(HashType::None);
    }

    if (version <= 26) {
        for (const char* name : {"fadeInParams?", "fadeOutParams?"}) {
            Object& fade = obj.node(name);
            fade.s32("transitionTime?");
            fade.u32("eFadeCurve?");
            fade.s32("iFadeOffset?");
        }
    } else if (version <= 34 && obj.last_int() == -1) {
        // only in SM:WoS PC, uninitialized memory?
        for (const char* name : {"_fadeInParams", "_fadeOutParams"}) {
            Object& fade = obj.node(name);
            fade.s32("_transitionTime");
            fade.u32("_eFadeCurve");
            fade.s32("_iFadeOffset");
        }
    } else {
        read_music_fade(obj, "fadeInParams");
        read_music_fade(obj, "fadeOutParams");
    }

    if (version <= 26) {
        obj.u8x("bPlayPreEntry?");
        obj.u8x("bPlayPostExit?");
    } else {
        obj.u8x("bPlayPreEntry");
        obj.u8x("bPlayPostExit");
    }
}

void read_transition_rule(Object& rule, std::uint32_t version) {
    // AkMusicTransitionRule
    std::int64_t sources = 1;
    if (version > 72) {
        rule.u32("uNumSrc");
        sources = rule.last_int();
    }
    for (std::int64_t i = 0; i < sources; ++i) {
        rule.tid("srcID").fnv(HashType::None);  // -1 or sid
    }

    std::int64_t destinations = 1;
    if (version > 72) {
        rule.u32("uNumDst");
        destinations = rule.last_int();
    }
    for (std::int64_t i = 0; i < destinations; ++i) {
        rule.tid("dstID").fnv(HashType::None);
    }

    Object& src = rule.node("AkMusicTransSrcRule");
    src.s32("transitionTime");
    src.u32("eFadeCurve").fmt(luts::AkCurveInterpolation);
    src.s32("iFadeOffset");
    src.u32("eSyncType").fmt(luts::AkSyncType);
    if (version <= 62) {
    } else if (version <= 72) {
        src.u32("uMarkerID");
    } else {
        src.u32("uCueFilterHash");
    }
    src.u8x("bPlayPostExit");

    Object& dst = rule.node("AkMusicTransDstRule");
    dst.s32("transitionTime");
    dst.u32("eFadeCurve").fmt(luts::AkCurveInterpolation);
    dst.s32("iFadeOffset");
    dst.u32(version <= 72 ? "uMarkerID" : "uCueFilterHash");
    dst.tid("uJumpToID").fnv(HashType::None);
    if (version > 132) {
        dst.u16x("eJumpToType").fmt(luts::AkJumpToSelType);
    }
    dst.u16x("eEntryType").fmt(luts::AkEntryType);
    dst.u8x("bPlayPreEntry");
    if (version > 62) {
        dst.u8x("bDestMatchSourceCueName");
    }

    if (rule.root().custom()) {
        rule.tid("ulStateGroupID?_custom").fnv(HashType::Variable);
        rule.tid("ulStateID?_custom").fnv(HashType::Value);
    }

    bool has_transition_object = true;  // v72 and older always have it, the flag is used elsewhere
    if (version <= 72) {
        rule.u8x("bIsTransObjectEnabled");
    } else {
        rule.u8x("AllocTransObjectFlag");
        has_transition_object = rule.last_int() != 0;
    }
    if (has_transition_object) {
        read_transition_object(rule, version);
    }
}

void music_trans_aware_set_music_trans_node_params(Object& parent, HircClass& cls) {
    // CAkMusicTransAware::SetMusicTransNodeParams
    Object& obj = parent.node("MusicTransNodeParams");

    music_node_set_music_node_params(obj, cls);

    obj.u32("numRules");
    for (Object& rule : obj.list("pRules", "AkMusicTransitionRule", obj.last_field())) {
        read_transition_rule(rule, cls.version);
    }
}

void read_old_playlist_item(Object& elem, std::uint32_t version) {
    // v36 and older; seems to work, but some fields may be wrong
    if (elem.last_int() != 0) {  // parent node
        elem.u32x("eRSType").fmt(luts::RSType);
        elem.s16("Loop");
        elem.u16("Weight");
        if (version <= 35) {
            elem.u16("has_subnodes");
        } else {
            elem.u16("subnodes?");
            elem.u16("subnodes?");
        }
        elem.u8x("bIsUsingWeight?");
        elem.u8x("bIsShuffle?");
        return;
    }

    // child node
    elem.tid("nodeId?").fnv(HashType::None);  // same value for multiple children
    elem.s16("Loop");
    elem.u16("Weight");
    if (version <= 35) {
        elem.u16x("unknown");
        elem.u8x("unknown");
        elem.u8x("unknown");
    } else {
        elem.u16x("unknown");
        elem.u16x("unknown");
        elem.u8x("unknown");
        elem.u8x("unknown");
    }
}

void parse_playlist_node(Object& obj, HircClass& cls, std::int64_t count) {
    // Playlists are stored depth-first: each item is followed by its children.
    const auto version = cls.version;
    for (Object& elem : obj.list("pPlayList", "AkMusicRanSeqPlaylistItem", count)) {
        elem.tid("SegmentID").fnv(HashType::None);
        elem.sid("playlistItemID").fnv(HashType::None);
        elem.u32("NumChildren");
        const auto children = elem.last_int();

        if (version <= 36) {
            read_old_playlist_item(elem, version);
        } else {
            if (version <= 44 && children == 0) {
                elem.tid("nodeId?").fnv(HashType::None);  // same value for multiple children
            } else {
                elem.u32("eRSType").fmt(luts::RSType);
            }
            elem.s16("Loop");
            if (version > 89) {
                elem.s16("LoopMin");
                elem.s16("LoopMax");
            }
            if (version <= 56) {
                elem.u16("Weight");
            } else {
                elem.u32("Weight");
            }
            elem.u16("wAvoidRepeatCount");
            elem.u8x("bIsUsingWeight");
            elem.u8x("bIsShuffle");
        }

        parse_playlist_node(elem, cls, children);
    }
}

void music_ran_seq_set_initial_values(Object& parent, HircClass& cls) {
    // CAkMusicRanSeqCntr::SetInitialValues
    Object& obj = parent.node("MusicRanSeqCntrInitialValues");
    music_trans_aware_set_music_trans_node_params(obj, cls);
    obj.u32("numPlaylistItems");
    parse_playlist_node(obj, cls, 1);
}

}  // namespace

void set_decision_tree(Object& parent, HircClass& cls, std::int64_t size, std::int64_t depth) {
    // AkDecisionTree::SetTree (AkDecisionTree::Init v53-)
    Object& obj = parent.node("AkDecisionTree");
    obj.bound(size);

    const auto version = cls.version;
    const std::int64_t item_size = (version <= 29 || (version > 36 && version <= 45)) ? 0x08 : 0x0C;
    const TreeShape shape{.count_max = size / item_size, .depth = depth, .item_size = item_size};

    parse_tree_node(obj, cls, 1, shape, 0);
    obj.consume();
}

void read_music_segment(Object& obj) {
    // CAkBankMgr::StdBankRead<CAkMusicSegment,CAkParameterNodeBase>
    HircClass cls = create_class(obj, "CAkMusicSegment", ClassBase::ParameterNode);
    obj.sid("ulID").fnv(HashType::None);
    music_segment_set_initial_values(obj, cls);
}

void read_music_track(Object& obj) {
    // CAkBankMgr::ReadSourceParent<CAkMusicTrack>
    HircClass cls = create_class(obj, "CAkMusicTrack", ClassBase::ParameterNode);
    obj.sid("ulID").fnv(HashType::None);
    music_track_set_initial_values(obj, cls);
}

void read_music_switch_cntr(Object& obj) {
    // CAkBankMgr::StdBankRead<CAkMusicSwitchCntr,CAkParameterNodeBase>
    HircClass cls = create_class(obj, "CAkMusicSwitchCntr", ClassBase::ParameterNode);
    obj.sid("ulID").fnv(HashType::None);
    music_switch_set_initial_values(obj, cls);
}

void read_music_ran_seq_cntr(Object& obj) {
    // CAkBankMgr::StdBankRead<CAkMusicRanSeqCntr,CAkParameterNodeBase>
    HircClass cls = create_class(obj, "CAkMusicRanSeqCntr", ClassBase::ParameterNode);
    obj.sid("ulID").fnv(HashType::None);
    music_ran_seq_set_initial_values(obj, cls);
}

}  // namespace wwiser::detail::hirc
