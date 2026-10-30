#include "analyzer/autohotcues.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace mixxx {
namespace autohotcues {

namespace {

// Band split corner frequencies (low|mid and mid|high).
constexpr float kLowMidHz = 200.0f;
constexpr float kMidHighHz = 2500.0f;

// Segmentation: shortest and longest phrase in bars.
constexpr int kMinBars = 2;
constexpr int kMaxBars = 16;
// Weight of the [low, mid, high] levels in the squared deviation.
constexpr Bands kBandWeight = {1.0f, 2.0f, 1.0f};
// Price of one more segment (squared weighted level units; a bar of
// full-scale change is 1).
constexpr float kPerSegmentPrice = 0.15f;
// Price of a length that is not a multiple of 8 / 4 / 2 bars (they add up).
constexpr std::array<std::pair<int, float>, 3> kNotMultiplePrice = {{
        {8, 0.4f},
        {4, 0.5f},
        {2, 1.0f},
}};

// Classification: a Chorus has a mean low level and total level (relative to
// the track) of at least these.
constexpr float kChorusLow = 0.6f;
constexpr float kChorusTotal = 0.85f;
// Mid/Low mood: below this total level (relative to the track) a phrase is a
// Bridge.
constexpr float kBridgeTotal = 0.7f;
// Share of the waveform's height the low band must hold for High / Mid mood.
constexpr float kHighMoodLowShare = 0.2f;
constexpr float kMidMoodLowShare = 0.1f;

float total(const Bands& bands) {
    return bands[0] + bands[1] + bands[2];
}

/// The detail column of `position`, at most `numColumns`.
std::size_t columnOf(audio::FramePos position,
        std::size_t numColumns,
        audio::SampleRate sampleRate) {
    const double frames = std::max(0.0, position.value());
    const auto column = static_cast<std::size_t>(
            frames * kColumnsPerSecond / sampleRate.value());
    return std::min(column, numColumns);
}

/// The track cut into whole bars, each bar's mean [low, mid, high] level
/// scaled so the track's 90th percentile is 1.
struct Bars {
    /// 0-based index of each bar's first beat (a downbeat).
    std::vector<int> start;
    std::vector<Bands> level;
    /// Mean [low, mid, high] height of the whole waveform, unscaled (0..=127).
    Bands absolute;

    /// Mean level of bars `a..b`.
    Bands mean(int a, int b) const {
        Bands m = {};
        for (int i = a; i < b; ++i) {
            for (int k = 0; k < 3; ++k) {
                m[k] += level[i][k];
            }
        }
        for (auto& v : m) {
            v /= static_cast<float>(b - a);
        }
        return m;
    }
};

std::optional<Bars> makeBars(const std::vector<Beat>& beats,
        const std::vector<QuantizedBands>& detail,
        audio::SampleRate sampleRate) {
    const int numBeats = static_cast<int>(beats.size());
    const auto column = [&](int beat) {
        return columnOf(beats[beat].position, detail.size(), sampleRate);
    };
    Bars bars;
    for (int i = 0; i + kBeatsPerBar <= numBeats; ++i) {
        if (beats[i].barPos != 1) {
            continue;
        }
        const std::size_t a = column(i);
        const std::size_t b = i + kBeatsPerBar < numBeats
                ? column(i + kBeatsPerBar)
                : detail.size();
        if (a >= b) {
            continue;
        }
        Bands m = {};
        for (std::size_t c = a; c < b; ++c) {
            for (int k = 0; k < 3; ++k) {
                m[k] += detail[c][k];
            }
        }
        for (auto& v : m) {
            v /= static_cast<float>(b - a);
        }
        bars.start.push_back(i);
        bars.level.push_back(m);
    }
    if (bars.level.empty()) {
        return std::nullopt;
    }
    bars.absolute = {};
    for (const auto& d : detail) {
        for (int k = 0; k < 3; ++k) {
            bars.absolute[k] += d[k] / static_cast<float>(detail.size());
        }
    }
    for (int k = 0; k < 3; ++k) {
        std::vector<float> values;
        values.reserve(bars.level.size());
        for (const auto& l : bars.level) {
            values.push_back(l[k]);
        }
        std::sort(values.begin(), values.end());
        const float top = std::max(values[(values.size() - 1) * 9 / 10], 1e-3f);
        for (auto& l : bars.level) {
            l[k] /= top;
        }
    }
    return bars;
}

float lengthPrice(int length) {
    float price = 0.0f;
    for (const auto& [multiple, p] : kNotMultiplePrice) {
        if (length % multiple != 0) {
            price += p;
        }
    }
    return price;
}

Mood moodOf(const Bars& bars) {
    const float lowShare = bars.absolute[0] / std::max(total(bars.absolute), 1e-3f);
    if (lowShare >= kHighMoodLowShare) {
        return Mood::High;
    }
    if (lowShare >= kMidMoodLowShare) {
        return Mood::Mid;
    }
    return Mood::Low;
}

/// Kind and variant of each segment; `cuts` are the segments' start bars.
///
/// First phrase Intro, last Outro. High mood: loud with bass is a Chorus, else
/// Up if the next phrase is louder than the previous one, else Down. Mid/Low
/// mood: loud is a Chorus, quiet a Bridge, in between a Verse.
std::vector<std::pair<PhraseKind, int>> classify(
        const Bars& bars, const std::vector<int>& cuts, Mood mood) {
    const int numBars = static_cast<int>(bars.level.size());
    const int numCuts = static_cast<int>(cuts.size());
    std::vector<Bands> mean;
    mean.reserve(numCuts);
    for (int i = 0; i < numCuts; ++i) {
        mean.push_back(bars.mean(cuts[i], i + 1 < numCuts ? cuts[i + 1] : numBars));
    }
    const float track = std::max(total(bars.mean(0, numBars)), 1e-3f);
    const int last = numCuts - 1;
    const bool high = mood == Mood::High;
    std::vector<std::pair<PhraseKind, int>> kinds;
    kinds.reserve(numCuts);
    for (int i = 0; i < numCuts; ++i) {
        const float rel = total(mean[i]) / track;
        if (i == 0) {
            kinds.emplace_back(PhraseKind::Intro, high ? 2 : 0);
        } else if (i == last) {
            kinds.emplace_back(PhraseKind::Outro, high ? 1 : 0);
        } else if (high && mean[i][0] >= kChorusLow && rel >= kChorusTotal) {
            kinds.emplace_back(PhraseKind::Chorus, 1);
        } else if (high && total(mean[i + 1]) > total(mean[i - 1])) {
            kinds.emplace_back(PhraseKind::Up, 1);
        } else if (high) {
            kinds.emplace_back(PhraseKind::Down, 0);
        } else if (rel >= kChorusTotal) {
            kinds.emplace_back(PhraseKind::Chorus, 0);
        } else if (rel < kBridgeTotal) {
            kinds.emplace_back(PhraseKind::Bridge, 0);
        } else {
            kinds.emplace_back(PhraseKind::Verse, 1);
        }
    }
    return kinds;
}

QString kindName(PhraseKind kind) {
    switch (kind) {
    case PhraseKind::Intro:
        return QStringLiteral("Intro");
    case PhraseKind::Verse:
        return QStringLiteral("Verse");
    case PhraseKind::Chorus:
        return QStringLiteral("Chorus");
    case PhraseKind::Bridge:
        return QStringLiteral("Bridge");
    case PhraseKind::Outro:
        return QStringLiteral("Outro");
    case PhraseKind::Up:
        return QStringLiteral("Up");
    case PhraseKind::Down:
        return QStringLiteral("Down");
    }
    return QString();
}

} // anonymous namespace

BandPeaks::BandPeaks(audio::SampleRate sampleRate, SINT expectedFrameLength)
        : m_sampleRate(sampleRate),
          m_framesProcessed(0) {
    const auto pole = [sampleRate](float hz) {
        return Pole{1.0f -
                        std::exp(-2.0f * std::numbers::pi_v<float> * hz /
                                static_cast<float>(sampleRate.value())),
                0.0f};
    };
    m_poles = {
            pole(kLowMidHz),
            pole(kLowMidHz),
            pole(kLowMidHz),
            pole(kLowMidHz),
            pole(kMidHighHz),
            pole(kMidHighHz),
            pole(kMidHighHz),
            pole(kMidHighHz),
    };
    if (expectedFrameLength > 0) {
        m_peaks.reserve(static_cast<std::size_t>(
                expectedFrameLength * kColumnsPerSecond / sampleRate.value() + 1));
    }
}

void BandPeaks::process(const CSAMPLE* pIn,
        SINT numFrames,
        audio::ChannelCount channelCount) {
    auto& p = m_poles;
    for (SINT frame = 0; frame < numFrames; ++frame) {
        // The scale of the mono mix does not matter: quantized() normalizes.
        float x = 0.0f;
        for (int ch = 0; ch < channelCount; ++ch) {
            x += pIn[frame * channelCount + ch];
        }
        x /= static_cast<float>(channelCount);

        const float low = p[1].lowPass(p[0].lowPass(x));
        float h = x - p[2].lowPass(x);
        h = h - p[3].lowPass(h);
        const float mid = p[5].lowPass(p[4].lowPass(h));
        const float g = x - p[6].lowPass(x);
        const float high = g - p[7].lowPass(g);

        const auto column = static_cast<std::size_t>(
                static_cast<quint64>(m_framesProcessed) * kColumnsPerSecond /
                m_sampleRate.value());
        if (column >= m_peaks.size()) {
            m_peaks.resize(column + 1, Bands{});
        }
        Bands& peak = m_peaks[column];
        peak[0] = std::max(peak[0], std::abs(low));
        peak[1] = std::max(peak[1], std::abs(mid));
        peak[2] = std::max(peak[2], std::abs(high));
        ++m_framesProcessed;
    }
}

std::vector<QuantizedBands> BandPeaks::quantized() const {
    float loudest = 0.0f;
    for (const auto& peak : m_peaks) {
        loudest = std::max({loudest, peak[0], peak[1], peak[2]});
    }
    const float scale = loudest > 0.0f ? 127.0f / loudest : 0.0f;
    std::vector<QuantizedBands> out;
    out.reserve(m_peaks.size());
    for (const auto& peak : m_peaks) {
        QuantizedBands q;
        for (int k = 0; k < 3; ++k) {
            q[k] = static_cast<quint8>(std::min(std::round(peak[k] * scale), 127.0f));
        }
        out.push_back(q);
    }
    return out;
}

QString Phrase::label() const {
    if (variant == 0) {
        return kindName(kind);
    }
    return QStringLiteral("%1 %2").arg(kindName(kind)).arg(variant);
}

std::vector<int> segmentBars(const std::vector<Bands>& level) {
    const int n = static_cast<int>(level.size());
    std::vector<Bands> s1(n + 1, Bands{});
    std::vector<float> s2(n + 1, 0.0f);
    for (int i = 0; i < n; ++i) {
        Bands l;
        for (int k = 0; k < 3; ++k) {
            l[k] = level[i][k] * kBandWeight[k];
            s1[i + 1][k] = s1[i][k] + l[k];
        }
        s2[i + 1] = s2[i] + l[0] * l[0] + l[1] * l[1] + l[2] * l[2];
    }
    // Squared deviation of the bars a..b from their mean.
    const auto sse = [&](int a, int b) {
        const float w = static_cast<float>(b - a);
        float sum = 0.0f;
        for (int k = 0; k < 3; ++k) {
            const float d = s1[b][k] - s1[a][k];
            sum += d * d;
        }
        return s2[b] - s2[a] - sum / w;
    };
    // best[j]: cheapest cover of bars 0..j; from[j]: where its last segment starts.
    std::vector<float> best(n + 1, std::numeric_limits<float>::infinity());
    std::vector<int> from(n + 1, 0);
    best[0] = 0.0f;
    for (int j = std::min(kMinBars, n); j <= n; ++j) {
        for (int i = std::max(0, j - kMaxBars); i <= std::max(0, j - kMinBars); ++i) {
            if (!std::isfinite(best[i]) || i == j) {
                continue;
            }
            const float cost = best[i] + sse(i, j) + kPerSegmentPrice + lengthPrice(j - i);
            if (cost < best[j]) {
                best[j] = cost;
                from[j] = i;
            }
        }
    }
    // Every j >= kMinBars is reachable (one segment of up to kMaxBars, more
    // beyond), and so is j == n == 1.
    std::vector<int> cuts;
    int j = n;
    while (j > 0) {
        j = from[j];
        cuts.push_back(j);
    }
    std::reverse(cuts.begin(), cuts.end());
    return cuts;
}

std::vector<Beat> estimateBars(const std::vector<audio::FramePos>& positions,
        const std::vector<QuantizedBands>& detail,
        audio::SampleRate sampleRate) {
    const int numBeats = static_cast<int>(positions.size());
    // Mean level of each beat
    std::vector<Bands> level(numBeats, Bands{});
    if (sampleRate.isValid()) {
        for (int i = 0; i < numBeats; ++i) {
            const std::size_t a = columnOf(positions[i], detail.size(), sampleRate);
            const std::size_t b = i + 1 < numBeats
                    ? columnOf(positions[i + 1], detail.size(), sampleRate)
                    : detail.size();
            for (std::size_t c = a; c < b; ++c) {
                for (int k = 0; k < 3; ++k) {
                    level[i][k] += detail[c][k] / static_cast<float>(b - a);
                }
            }
        }
    }
    // Squared weighted difference of the bar after and the bar before each
    // beat, summed per position in the bar (counted from the first beat).
    std::array<float, kBeatsPerBar> change = {};
    for (int i = kBeatsPerBar; i + kBeatsPerBar <= numBeats; ++i) {
        float d = 0.0f;
        for (int k = 0; k < 3; ++k) {
            float diff = 0.0f;
            for (int j = 0; j < kBeatsPerBar; ++j) {
                diff += level[i + j][k] - level[i - kBeatsPerBar + j][k];
            }
            diff *= kBandWeight[k] / kBeatsPerBar;
            d += diff * diff;
        }
        change[i % kBeatsPerBar] += d;
    }
    const int downbeat = static_cast<int>(
            std::max_element(change.cbegin(), change.cend()) - change.cbegin());

    std::vector<Beat> beats;
    beats.reserve(numBeats);
    for (int i = 0; i < numBeats; ++i) {
        const int inBar = ((i - downbeat) % kBeatsPerBar + kBeatsPerBar) % kBeatsPerBar;
        beats.push_back(Beat{positions[i], inBar + 1});
    }
    return beats;
}

std::optional<Phrases> detectPhrases(const std::vector<Beat>& beats,
        const std::vector<QuantizedBands>& detail,
        audio::SampleRate sampleRate) {
    if (!sampleRate.isValid()) {
        return std::nullopt;
    }
    const auto bars = makeBars(beats, detail, sampleRate);
    if (!bars) {
        return std::nullopt;
    }
    const std::vector<int> cuts = segmentBars(bars->level);
    if (cuts.size() < 2) {
        return std::nullopt;
    }
    const Mood mood = moodOf(*bars);
    const auto kinds = classify(*bars, cuts, mood);
    Phrases phrases{mood, {}};
    phrases.list.reserve(cuts.size());
    for (std::size_t i = 0; i < cuts.size(); ++i) {
        phrases.list.push_back(Phrase{
                bars->start[cuts[i]],
                kinds[i].first,
                kinds[i].second});
    }
    return phrases;
}

std::vector<Anchor> hotcueAnchors(const std::vector<Beat>& beats, const Phrases& phrases) {
    const auto& list = phrases.list;
    // (priority, phrase index), lowest priority first
    std::vector<std::pair<int, int>> pick;
    std::vector<PhraseKind> seen;
    for (int i = 0; i < static_cast<int>(list.size()); ++i) {
        const PhraseKind kind = list[i].kind;
        if (i > 0 && list[i - 1].kind == kind) {
            continue;
        }
        const bool first = std::find(seen.begin(), seen.end(), kind) == seen.end();
        seen.push_back(kind);
        int priority = 2;
        if (kind == PhraseKind::Intro || kind == PhraseKind::Outro) {
            priority = 0;
        } else if (first) {
            priority = 1;
        }
        pick.emplace_back(priority, i);
    }
    std::sort(pick.begin(), pick.end());

    std::vector<Anchor> anchors;
    for (const auto& [priority, i] : pick) {
        const int beat = list[i].beat;
        if (beat < 0 || beat >= static_cast<int>(beats.size())) {
            continue;
        }
        const audio::FramePos position = beats[beat].position;
        const bool duplicate = std::any_of(anchors.cbegin(),
                anchors.cend(),
                [position](const Anchor& anchor) {
                    return anchor.position == position;
                });
        if (!duplicate) {
            anchors.push_back(Anchor{position, list[i].label()});
        }
    }
    return anchors;
}

} // namespace autohotcues
} // namespace mixxx
