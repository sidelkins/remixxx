// [AI-generated text: the comments in this file were written by Claude Code.]

#pragma once

#include <QString>
#include <atomic>
#include <functional>
#include <memory>

#include "stems/stemmodel.h"

class Track;
typedef std::shared_ptr<Track> TrackPointer; // as in track/track_decl.h

namespace mixxx {
namespace stems {

/// Splits a whole track into stems with a `StemModel` and writes them to a
/// stem file with `StemFileWriter`.
///
/// The track is decoded and resampled to the model's 44.1 kHz, cut into
/// overlapping segments, and the separated segments are cross-faded with
/// triangular weights (as `demucs.apply.apply_model()` does). Finished audio
/// is resampled back to the track's sample rate and written as soon as no
/// later segment overlaps it, so only about one segment of output is kept in
/// memory, besides the decoded track.
class StemSeparator {
  public:
    /// Called with the progress in [0, 1]. Return false to cancel.
    using ProgressCallback = std::function<bool(double progress)>;

    /// `overlap`: fraction of each segment shared with the next one, in [0, 0.9].
    StemSeparator(StemModel* pModel, double overlap);

    /// Separate `pTrack` into `outputFileName`. Blocks until done; returns
    /// false on error or cancellation (see `errorString()`).
    bool separate(const TrackPointer& pTrack,
            const QString& outputFileName,
            const ProgressCallback& progress);

    /// Separate 44.1 kHz planar stereo audio already in memory. `sink` gets
    /// consecutive blocks of finished stems; return false from it to abort.
    using Sink = std::function<bool(const std::array<StereoBuffer, StemModel::kStemCount>& stems,
            int frameCount)>;
    bool separate(const StereoBuffer& mix, const Sink& sink, const ProgressCallback& progress);

    const QString& errorString() const {
        return m_errorString;
    }

  private:
    StemModel* const m_pModel;
    const double m_overlap;
    QString m_errorString;
};

} // namespace stems
} // namespace mixxx

// [End of AI-generated text.]
