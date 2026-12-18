#include "tree_access.h"

#include <wwiser/finder.h>
#include <wwiser/fnv.h>
#include <wwiser/hierarchy.h>
#include <wwiser/music_length.h>
#include <wwiser/value.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string_view>
#include <unordered_map>

namespace wwiser {
namespace {

constexpr double kSameEndMs = 1.0;       // a segment ends with its clips
constexpr double kSameLengthMs = 0.001;  // a clip already of the new length
// Segment markers have fixed names; their ids are the hashes of the names.
const std::int64_t kEntryCueId = fnv::hash("Entry Cue");
const std::int64_t kExitCueId = fnv::hash("Exit Cue");

// ---------------------------------------------------------------- tree access

// The initial values of a HIRC object: its first object
// ("CAkMusicTrack" -> "MusicTrackInitialValues").
const Node* initial_values(const Object& object) {
    for (const auto& child : object.children()) {
        if (child->kind() == NodeKind::Object) {
            return child;
        }
    }
    return nullptr;
}

// Objects of the list `name` of `owner`.
std::vector<const Node*> list_items(const Node* owner, std::string_view name) {
    std::vector<const Node*> items;
    const Node* list = owner ? detail::direct_child(*owner, NodeKind::List, name) : nullptr;
    if (!list) {
        return items;
    }
    for (const auto& child : list->children()) {
        if (child->kind() == NodeKind::Object) {
            items.push_back(child);
        }
    }
    return items;
}

std::optional<double> number(const Node& node, std::string_view name) {
    const Field* field = direct_field(node, name);
    return field ? as_number(field->value()) : std::nullopt;
}

double number_or(const Node& node, std::string_view name, double fallback) {
    return number(node, name).value_or(fallback);
}

std::int64_t int_or(const Node& node, std::string_view name, std::int64_t fallback) {
    return detail::int_field(node, name).value_or(fallback);
}

// Children of a segment: "MusicNodeParams/Children/ulChildID".
std::vector<std::int64_t> segment_children(const Node& initial) {
    std::vector<std::int64_t> ids;
    const Node* params = detail::direct_child(initial, NodeKind::Object, "MusicNodeParams");
    const Node* children = params ? detail::direct_child(*params, NodeKind::Object, "Children") : nullptr;
    if (!children) {
        return ids;
    }
    for (const auto& child : children->children()) {
        if (child->kind() == NodeKind::Field && child->name() == "ulChildID") {
            if (const auto value = as_int(static_cast<const Field&>(*child).value())) {
                ids.push_back(*value);
            }
        }
    }
    return ids;
}

// ---------------------------------------------------------------- clips

// One AkTrackSrcInfo, with the values it will have.
struct Clip {
    const Node* item = nullptr;
    double play_at = 0;
    double begin_trim = 0;
    double end_trim = 0;
    double duration = 0;
    bool edited = false;

    double end() const noexcept { return play_at + duration + end_trim; }
};

Clip read_clip(const Node& item) {
    return {&item, number_or(item, "fPlayAt", 0), number_or(item, "fBeginTrimOffset", 0),
            number_or(item, "fEndTrimOffset", 0), number_or(item, "fSrcDuration", 0)};
}

// The source is `duration_ms` long now. The only clip of a source plays the
// new sound whole; clips that cut one source into parts keep their trims
// while they fit in it.
void fit_clip(Clip& clip, double duration_ms, bool only_clip) {
    clip.duration = duration_ms;
    if (only_clip) {
        clip.begin_trim = 0;
        clip.end_trim = 0;
    }
    if (clip.begin_trim >= duration_ms) {
        clip.begin_trim = 0;
    }
    if (clip.end_trim < 0 && duration_ms + clip.end_trim <= clip.begin_trim) {
        clip.end_trim = 0;
    }
    clip.edited = true;
}

void add_edit(std::vector<FieldEdit>& edits, const Node& node, std::string_view name, double value) {
    const Field* field = direct_field(node, name);
    const auto old = field ? as_number(field->value()) : std::nullopt;
    if (old && *old != value) {
        edits.emplace_back(field, value);
    }
}

void add_clip_edits(std::vector<FieldEdit>& edits, const Clip& clip) {
    add_edit(edits, *clip.item, "fSrcDuration", clip.duration);
    add_edit(edits, *clip.item, "fBeginTrimOffset", clip.begin_trim);
    add_edit(edits, *clip.item, "fEndTrimOffset", clip.end_trim);
}

bool plays(const Node& item, std::int64_t id) {
    return int_or(item, "sourceID", 0) == id;
}

// The clips of a track; those of `id` fitted to the new length.
std::vector<Clip> track_clips(const Node* initial, std::int64_t id, double duration_ms) {
    const auto items = list_items(initial, "pPlaylist");
    const auto clips_of_id = std::ranges::count_if(items, [id](const Node* item) { return plays(*item, id); });
    std::vector<Clip> clips;
    for (const Node* item : items) {
        Clip clip = read_clip(*item);
        if (plays(*item, id) && std::abs(clip.duration - duration_ms) > kSameLengthMs) {
            fit_clip(clip, duration_ms, clips_of_id == 1);
        }
        clips.push_back(clip);
    }
    return clips;
}

bool track_plays(const Node* initial, std::int64_t id) {
    const auto items = list_items(initial, "pPlaylist");
    return std::ranges::any_of(items, [id](const Node* item) { return plays(*item, id); });
}

// ---------------------------------------------------------------- segments

// Where the last clip of the segment's tracks ends, before and after, and
// whether the last one after is a clip of the new sound.
struct SegmentEnd {
    double before = -std::numeric_limits<double>::infinity();
    double after = -std::numeric_limits<double>::infinity();
    bool new_sound_last = false;

    void add(const Clip& clip) {
        before = std::max(before, read_clip(*clip.item).end());
        if (clip.end() > after) {
            after = clip.end();
            new_sound_last = clip.edited;
        }
    }
};

void add_segment_edits(std::vector<FieldEdit>& edits, const Node& initial, const SegmentEnd& end) {
    const auto duration = number(initial, "fDuration");
    if (!duration || !std::isfinite(end.before) || std::abs(end.before - *duration) >= kSameEndMs ||
        std::abs(end.after - end.before) <= kSameLengthMs) {
        return;
    }
    add_edit(edits, initial, "fDuration", end.after);
    const auto markers = list_items(&initial, "pArrayMarkers");
    double entry = 0;
    for (const Node* marker : markers) {
        if (int_or(*marker, "id", 0) == kEntryCueId) {
            entry = number_or(*marker, "fPosition", 0);
        }
    }
    for (const Node* marker : markers) {
        const double position = number_or(*marker, "fPosition", 0);
        if (int_or(*marker, "id", 0) == kExitCueId) {
            // The playlist goes on at the exit cue: after the new sound, when it
            // ends the segment now, else where it was.
            add_edit(edits, *marker, "fPosition",
                     end.new_sound_last ? end.after : std::clamp(position, entry, end.after));
        } else if (std::abs(position - *duration) < kSameEndMs || position > end.after) {
            add_edit(edits, *marker, "fPosition", end.after);
        }
    }
}

void add_bank_edits(std::vector<FieldEdit>& edits, const Root& bank, std::int64_t id, double duration_ms) {
    std::vector<const Object*> tracks;  // in bank order
    std::unordered_map<std::int64_t, const Object*> tracks_by_id;
    for (const Object* item : hirc_items(bank)) {
        if (item->name() == "CAkMusicTrack") {
            tracks.push_back(item);
            if (const auto track_id = Hierarchy::id(*item)) {
                tracks_by_id.emplace(*track_id, item);
            }
        }
    }
    for (const Object* track : tracks) {
        for (const Clip& clip : track_clips(initial_values(*track), id, duration_ms)) {
            if (clip.edited) {
                add_clip_edits(edits, clip);
            }
        }
    }
    for (const Object* item : hirc_items(bank)) {
        const Node* initial = item->name() == "CAkMusicSegment" ? initial_values(*item) : nullptr;
        if (!initial) {
            continue;
        }
        SegmentEnd end;
        bool touched = false;
        for (const auto child : segment_children(*initial)) {
            const auto track = tracks_by_id.find(child);
            if (track == tracks_by_id.end()) {
                continue;
            }
            const Node* track_initial = initial_values(*track->second);
            touched = touched || track_plays(track_initial, id);
            for (const Clip& clip : track_clips(track_initial, id, duration_ms)) {
                end.add(clip);
            }
        }
        if (touched) {
            add_segment_edits(edits, *initial, end);
        }
    }
}

}  // namespace

std::vector<FieldEdit> music_length_edits(std::span<const Root* const> banks, std::int64_t id, double duration_ms) {
    std::vector<FieldEdit> edits;
    for (const Root* bank : banks) {
        add_bank_edits(edits, *bank, id, duration_ms);
    }
    return edits;
}

}  // namespace wwiser
