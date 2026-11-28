// [AI-generated text: the comments in this file were written by Claude Code.]

#pragma once

#include "audio/frame.h"

class Cue;

namespace mixxx {

class Beats;

/// Move `cue` by `numBeats` beats of the beat grid (negative: backwards).
///
/// The offset to the beat is kept: a cue slightly before a beat stays
/// slightly before the target beat. A saved loop moves as a whole, keeping its
/// length in beats. Nothing is changed if the cue would leave the track
/// [0, trackEndPosition) (an invalid `trackEndPosition` means unknown).
///
/// Returns whether the cue was moved.
bool moveCueByBeats(Cue* pCue,
        const Beats& beats,
        double numBeats,
        audio::FramePos trackEndPosition);

} // namespace mixxx

// [End of AI-generated text.]
