#pragma once

#include <wwiser/bank_edit.h>
#include <wwiser/node.h>

#include <cstdint>
#include <span>
#include <vector>

// Music tracks keep the length of their sources in the bank: a clip has
// fSrcDuration and its trims, a segment its fDuration and cues. A .wem of
// another length needs them changed, or the music is cut or a gap of
// silence follows it.

namespace wwiser {

// The edits for the clips that play `id` with `duration_ms` as the new
// length of the source:
// - fSrcDuration is the new length;
// - the only clip of the source in a track plays the new sound whole (no
//   trims); clips that cut one source into parts keep their trims while
//   they fit;
// - a segment that ended where its last clip ended (within 1 ms) ends where
//   its last clip ends now. The playlist goes on at the exit cue: it moves
//   to the new end when the new sound ends the segment, else stays (pulled
//   back to the end if past it). Other cues at the old end move to the new
//   one, cues past it are pulled back to it.
// Nothing for the clips already of that length. Every bank is looked at: a
// track can be in several.
std::vector<FieldEdit> music_length_edits(std::span<const Root* const> banks, std::int64_t id, double duration_ms);

}  // namespace wwiser
