// [AI-generated text: the comments in this file were written by Claude Code.]

#include "track/cuemove.h"

#include <cmath>

#include "track/beats.h"
#include "track/cue.h"

namespace mixxx {

bool moveCueByBeats(Cue* pCue,
        const Beats& beats,
        double numBeats,
        audio::FramePos trackEndPosition) {
    if (!pCue || numBeats == 0 || !std::isfinite(numBeats)) {
        return false;
    }
    const auto [startPosition, endPosition] = pCue->getStartAndEndPosition();
    if (!startPosition.isValid()) {
        return false;
    }
    const auto isInsideTrack = [&](audio::FramePos position) {
        return position.isValid() && position >= audio::kStartFramePos &&
                (!trackEndPosition.isValid() || position < trackEndPosition);
    };

    const auto newStartPosition = beats.findNBeatsFromPosition(startPosition, numBeats);
    if (!isInsideTrack(newStartPosition)) {
        return false;
    }
    if (pCue->getType() == CueType::Loop && endPosition.isValid()) {
        const auto newEndPosition = beats.findNBeatsFromPosition(endPosition, numBeats);
        // The loop end may be the very end of the track.
        if (!newEndPosition.isValid() || newEndPosition <= newStartPosition ||
                (trackEndPosition.isValid() && newEndPosition > trackEndPosition)) {
            return false;
        }
        pCue->setStartAndEndPosition(newStartPosition, newEndPosition);
    } else {
        pCue->setStartPosition(newStartPosition);
    }
    return true;
}

} // namespace mixxx

// [End of AI-generated text.]
