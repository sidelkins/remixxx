#pragma once

#include <QString>
#include <array>
#include <optional>
#include <vector>

#include "audio/frame.h"
#include "audio/types.h"
#include "util/types.h"

/// Automatic hotcues: phrase detection from the beat grid and a 3-band
/// waveform, and hotcue positions at the phrase changes.
///
/// Ported from OpenFadeR (`src/analysis/auto`). The pipeline is:
/// 1. `BandPeaks`: per column (`kColumnsPerSecond`) peak of the low, mid and
///    high band of the mono mix.
/// 2. `detectPhrases`: the track is cut into whole bars, the bars into
///    segments by least-squares segmentation with a bar-length prior, and each
///    segment gets a phrase kind from its band levels.
/// 3. `hotcueAnchors`: the start of every phrase whose kind differs from the
///    one before it, Intro and Outro first, then the first of each other kind,
///    then the earliest rest.
///
/// The constants were tuned on electronic music (all "High" mood); the
/// Verse/Bridge labelling of Mid/Low mood tracks is untested.
namespace mixxx {
namespace autohotcues {

constexpr int kColumnsPerSecond = 150;
constexpr int kBeatsPerBar = 4;
constexpr int kMaxHotcues = 8;

/// `[low, mid, high]`
using Bands = std::array<float, 3>;
using QuantizedBands = std::array<quint8, 3>;

/// Collects the per-column band peaks of the mono mix. The bands are
/// independent one-pole chains: low = 2 low-passes at 200 Hz, mid = 2
/// high-passes at 200 Hz then 2 low-passes at 2.5 kHz, high = 2 high-passes at
/// 2.5 kHz.
class BandPeaks {
  public:
    BandPeaks(audio::SampleRate sampleRate, SINT expectedFrameLength);

    void process(const CSAMPLE* pIn, SINT numFrames, audio::ChannelCount channelCount);

    /// The peaks scaled so the loudest band peak is 127.
    std::vector<QuantizedBands> quantized() const;

    SINT framesProcessed() const {
        return m_framesProcessed;
    }

  private:
    struct Pole {
        float a;
        float y;
        float lowPass(float x) {
            y += a * (x - y);
            return y;
        }
    };

    audio::SampleRate m_sampleRate;
    std::array<Pole, 8> m_poles;
    std::vector<Bands> m_peaks;
    SINT m_framesProcessed;
};

struct Beat {
    audio::FramePos position;
    /// 1..=kBeatsPerBar, 1 is a downbeat.
    int barPos;
};

enum class Mood {
    High,
    Mid,
    Low,
};

enum class PhraseKind {
    Intro,
    Verse,
    Chorus,
    Bridge,
    Outro,
    Up,
    Down,
};

struct Phrase {
    /// 0-based index into the beats of the first beat.
    int beat;
    PhraseKind kind;
    /// Style number shown after the name ("Up 1"), 0 for none.
    int variant;

    QString label() const;
};

struct Phrases {
    Mood mood;
    std::vector<Phrase> list;
};

/// `positions` (ascending beats) with their position in the bar.
///
/// Mixxx's beat grids carry no downbeat: the first beat is merely the
/// earliest one in the track. The downbeats are taken to be the beats where
/// the band levels of the bar before and the bar after differ the most. A
/// steady groove differs at no beat (each window holds one whole bar), only
/// arrangement changes do, and those start on a downbeat.
std::vector<Beat> estimateBars(const std::vector<audio::FramePos>& positions,
        const std::vector<QuantizedBands>& detail,
        audio::SampleRate sampleRate);

/// Phrases of a track with grid `beats` (ascending) and 3-band `detail` at
/// `kColumnsPerSecond`. The first phrase starts at the first downbeat.
/// `std::nullopt` when the track lacks a whole bar or a waveform, or is too
/// short for two phrases.
std::optional<Phrases> detectPhrases(const std::vector<Beat>& beats,
        const std::vector<QuantizedBands>& detail,
        audio::SampleRate sampleRate);

struct Anchor {
    audio::FramePos position;
    QString label;
};

/// Hotcue candidates at the phrase changes, most important first (see the
/// namespace doc), without duplicate positions.
std::vector<Anchor> hotcueAnchors(const std::vector<Beat>& beats, const Phrases& phrases);

/// Segment start bars of `level` (exposed for tests).
std::vector<int> segmentBars(const std::vector<Bands>& level);

} // namespace autohotcues
} // namespace mixxx
