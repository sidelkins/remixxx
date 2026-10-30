#include "analyzer/analyzerhotcues.h"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <vector>

#include "analyzer/analyzertrack.h"
#include "analyzer/autohotcues.h"
#include "test/mixxxtest.h"
#include "track/track.h"

using namespace mixxx::autohotcues;

namespace {

constexpr auto kSampleRate = mixxx::audio::SampleRate(16000);
const auto kChannelCount = mixxx::audio::ChannelCount(2);
// 120 BPM: half a second (75 detail columns) per beat, 2 s per bar.
constexpr double kFramesPerBeat = 8000.0;
constexpr int kColumnsPerBar = 300;

/// A song in bars: 0-8 quiet intro, 8-16 build, 16-32 full, 32-40 breakdown
/// without bass, 40-56 full, 56-64 outro, as `(bars, [low, mid, high])`.
const std::vector<std::pair<int, QuantizedBands>> kSections = {
        {8, {20, 30, 20}},
        {8, {20, 70, 50}},
        {16, {110, 100, 80}},
        {8, {10, 60, 50}},
        {16, {105, 100, 80}},
        {8, {70, 60, 50}},
};

std::vector<Beat> grid(int numBeats) {
    std::vector<Beat> beats;
    for (int i = 0; i < numBeats; ++i) {
        beats.push_back(Beat{mixxx::audio::FramePos(i * kFramesPerBeat), i % 4 + 1});
    }
    return beats;
}

std::vector<QuantizedBands> songDetail() {
    std::vector<QuantizedBands> detail;
    for (const auto& [bars, bands] : kSections) {
        detail.insert(detail.end(), bars * kColumnsPerBar, bands);
    }
    return detail;
}

mixxx::audio::FramePos beatPos(int beat) {
    return mixxx::audio::FramePos(beat * kFramesPerBeat);
}

std::vector<mixxx::audio::FramePos> positions(int numBeats) {
    std::vector<mixxx::audio::FramePos> out;
    for (int i = 0; i < numBeats; ++i) {
        out.push_back(beatPos(i));
    }
    return out;
}

/// The test song starting `beats` beats after the grid's first beat (more of
/// the intro before it), with a backbeat: the high band is louder on beats 2
/// and 4 of each bar.
std::vector<QuantizedBands> lateSongDetail(int beats) {
    constexpr int kColumnsPerBeat = kColumnsPerBar / 4;
    auto detail = songDetail();
    detail.insert(detail.begin(), beats * kColumnsPerBeat, kSections.front().second);
    for (std::size_t c = 0; c < detail.size(); ++c) {
        const int beatInBar = static_cast<int>(c / kColumnsPerBeat + 4 - beats) % 4;
        if (beatInBar % 2 == 1) {
            detail[c][2] += 20;
        }
    }
    return detail;
}

} // namespace

TEST(AutoHotcuesTest, PhrasesFollowTheSections) {
    const auto phrases = detectPhrases(grid(256), songDetail(), kSampleRate);
    ASSERT_TRUE(phrases);
    EXPECT_EQ(Mood::High, phrases->mood);
    std::vector<std::pair<int, PhraseKind>> got;
    for (const auto& phrase : phrases->list) {
        got.emplace_back(phrase.beat, phrase.kind);
    }
    const std::vector<std::pair<int, PhraseKind>> expected = {
            {0, PhraseKind::Intro},
            {32, PhraseKind::Up},
            {64, PhraseKind::Chorus},
            {128, PhraseKind::Down},
            {160, PhraseKind::Chorus},
            {224, PhraseKind::Outro},
    };
    EXPECT_EQ(expected, got);
    EXPECT_EQ(QStringLiteral("Intro 2"), phrases->list.front().label());
    EXPECT_EQ(QStringLiteral("Down"), phrases->list[3].label());
}

TEST(AutoHotcuesTest, UnusableInputGivesNoPhrases) {
    EXPECT_FALSE(detectPhrases({}, songDetail(), kSampleRate));
    EXPECT_FALSE(detectPhrases(grid(256), {}, kSampleRate));
    EXPECT_FALSE(detectPhrases(grid(4), songDetail(), kSampleRate)) << "one bar is one phrase";
}

TEST(AutoHotcuesTest, ATrackWithoutBassGetsSongLabels) {
    auto detail = songDetail();
    for (auto& d : detail) {
        d[0] /= 20;
    }
    const auto phrases = detectPhrases(grid(256), detail, kSampleRate);
    ASSERT_TRUE(phrases);
    EXPECT_EQ(Mood::Low, phrases->mood);
    EXPECT_EQ(PhraseKind::Intro, phrases->list.front().kind);
    EXPECT_EQ(PhraseKind::Outro, phrases->list.back().kind);
    bool chorus = false;
    bool bridge = false;
    for (std::size_t i = 1; i + 1 < phrases->list.size(); ++i) {
        const PhraseKind kind = phrases->list[i].kind;
        EXPECT_TRUE(kind == PhraseKind::Verse || kind == PhraseKind::Bridge ||
                kind == PhraseKind::Chorus);
        chorus |= kind == PhraseKind::Chorus;
        bridge |= kind == PhraseKind::Bridge;
    }
    EXPECT_TRUE(chorus);
    EXPECT_TRUE(bridge);
}

TEST(AutoHotcuesTest, AnchorsSitOnPhraseChanges) {
    const auto beats = grid(256);
    const auto phrases = detectPhrases(beats, songDetail(), kSampleRate);
    ASSERT_TRUE(phrases);
    const auto anchors = hotcueAnchors(beats, *phrases);
    // Intro and Outro first, then the first of each other kind, then the rest.
    const std::vector<int> expected = {0, 224, 32, 64, 128, 160};
    ASSERT_EQ(expected.size(), anchors.size());
    for (std::size_t i = 0; i < expected.size(); ++i) {
        EXPECT_EQ(beatPos(expected[i]), anchors[i].position);
    }
    EXPECT_EQ(QStringLiteral("Outro 1"), anchors[1].label);
}

TEST(AutoHotcuesTest, MoreThanEightChangesKeepIntroOutroAndFirstOfEachKind) {
    using K = PhraseKind;
    const std::vector<K> kinds = {K::Intro,
            K::Up,
            K::Chorus,
            K::Down,
            K::Chorus,
            K::Down,
            K::Chorus,
            K::Down,
            K::Chorus,
            K::Up,
            K::Chorus,
            K::Down,
            K::Outro};
    Phrases phrases{Mood::High, {}};
    for (std::size_t i = 0; i < kinds.size(); ++i) {
        phrases.list.push_back(Phrase{static_cast<int>(i) * 32, kinds[i], 0});
    }
    const auto anchors = hotcueAnchors(grid(13 * 32), phrases);
    // Intro (0) and Outro (12), then the first Up, Chorus, Down (1, 2, 3),
    // then the earliest of the rest (4, 5, ...).
    const std::vector<int> expected = {0, 12, 1, 2, 3, 4, 5, 6};
    for (std::size_t i = 0; i < expected.size(); ++i) {
        EXPECT_EQ(beatPos(expected[i] * 32), anchors[i].position) << i;
    }
}

TEST(AutoHotcuesTest, DownbeatsComeFromTheAudioNotTheFirstBeat) {
    for (int late = 0; late < 4; ++late) {
        const auto beats = estimateBars(positions(260), lateSongDetail(late), kSampleRate);
        for (int i = 0; i < 260; ++i) {
            EXPECT_EQ((i - late + 4) % 4 + 1, beats[i].barPos) << late << " " << i;
        }
    }
}

TEST(AutoHotcuesTest, ChorusIsOnTheDownbeatWhenTheGridStartsBeforeIt) {
    // The grid's first beat is one beat before the first downbeat.
    const auto beats = estimateBars(positions(257), lateSongDetail(1), kSampleRate);
    const auto phrases = detectPhrases(beats, lateSongDetail(1), kSampleRate);
    ASSERT_TRUE(phrases);
    std::vector<std::pair<int, PhraseKind>> got;
    for (const auto& phrase : phrases->list) {
        got.emplace_back(phrase.beat, phrase.kind);
    }
    const std::vector<std::pair<int, PhraseKind>> expected = {
            {1, PhraseKind::Intro},
            {33, PhraseKind::Up},
            {65, PhraseKind::Chorus},
            {129, PhraseKind::Down},
            {161, PhraseKind::Chorus},
            {225, PhraseKind::Outro},
    };
    EXPECT_EQ(expected, got);
}

TEST(AutoHotcuesTest, BandPeaksSeparateTheBands) {
    const auto tone = [](double hz) {
        BandPeaks peaks(kSampleRate, kSampleRate.value());
        std::vector<CSAMPLE> samples;
        for (SINT i = 0; i < static_cast<SINT>(kSampleRate.value()); ++i) {
            const auto x = static_cast<CSAMPLE>(
                    0.5 * std::sin(2 * std::numbers::pi * hz * i / kSampleRate.value()));
            samples.push_back(x);
            samples.push_back(x);
        }
        peaks.process(samples.data(), kSampleRate.value(), kChannelCount);
        const auto detail = peaks.quantized();
        EXPECT_EQ(static_cast<std::size_t>(kColumnsPerSecond), detail.size());
        return detail.back();
    };
    const auto low = tone(50);
    EXPECT_GT(low[0], 2 * low[1]);
    EXPECT_GT(low[0], 2 * low[2]);
    const auto mid = tone(700);
    EXPECT_GT(mid[1], mid[0]);
    EXPECT_GT(mid[1], mid[2]);
    const auto high = tone(7000);
    EXPECT_GT(high[2], 2 * high[0]);
    EXPECT_GT(high[2], high[1]);
}

class AnalyzerHotcuesTest : public MixxxTest {
  protected:
    void SetUp() override {
        m_pTrack = Track::newTemporary();
        m_pTrack->setAudioProperties(kChannelCount,
                kSampleRate,
                mixxx::audio::Bitrate(),
                mixxx::Duration::fromSeconds(128));
    }

    mixxx::BeatsPointer beats() const {
        return mixxx::Beats::fromConstTempo(
                kSampleRate, mixxx::audio::kStartFramePos, mixxx::Bpm(120));
    }

    /// The anchors of the test song (best first).
    std::vector<Anchor> anchors() const {
        const auto beats = grid(256);
        return hotcueAnchors(beats, *detectPhrases(beats, songDetail(), kSampleRate));
    }

    bool initialize(AnalyzerHotcues* pAnalyzer, AnalyzerTrack::Options options = {}) {
        const bool init = pAnalyzer->initialize(AnalyzerTrack(m_pTrack, options),
                kSampleRate,
                kChannelCount,
                128 * kSampleRate.value());
        pAnalyzer->cleanup();
        return init;
    }

    CuePointer hotcue(int index) const {
        return m_pTrack->findHotcueByIndex(index);
    }

    TrackPointer m_pTrack;
};

TEST_F(AnalyzerHotcuesTest, FillsAllSlotsOfATrackWithoutHotcuesInTimeOrder) {
    const auto pBeats = beats();
    EXPECT_EQ(6, AnalyzerHotcues::addHotcues(m_pTrack.get(), *pBeats, anchors(), 8, config()));
    const std::vector<int> expected = {0, 32, 64, 128, 160, 224};
    for (int i = 0; i < 6; ++i) {
        ASSERT_TRUE(hotcue(i)) << i;
        EXPECT_EQ(mixxx::CueType::HotCue, hotcue(i)->getType());
        EXPECT_EQ(beatPos(expected[i]), hotcue(i)->getPosition()) << i;
    }
    EXPECT_EQ(QStringLiteral("Intro 2"), hotcue(0)->getLabel());
    EXPECT_EQ(QStringLiteral("Outro 1"), hotcue(5)->getLabel());
    EXPECT_FALSE(hotcue(6));
}

TEST_F(AnalyzerHotcuesTest, CountKeepsTheMostImportant) {
    const auto pBeats = beats();
    EXPECT_EQ(3, AnalyzerHotcues::addHotcues(m_pTrack.get(), *pBeats, anchors(), 3, config()));
    // Intro, Outro and the first Up, in time order
    EXPECT_EQ(beatPos(0), hotcue(0)->getPosition());
    EXPECT_EQ(beatPos(32), hotcue(1)->getPosition());
    EXPECT_EQ(beatPos(224), hotcue(2)->getPosition());
    EXPECT_FALSE(hotcue(3));
}

TEST_F(AnalyzerHotcuesTest, ManualHotcuesAreNeverOverwritten) {
    const auto pBeats = beats();
    // A manual hotcue in slot 1 on the first Chorus (beat 64, slightly off the
    // beat), and a saved loop in slot 3 elsewhere.
    const auto manualPosition = beatPos(64) + 100;
    m_pTrack->createAndAddCue(mixxx::CueType::HotCue,
                    1,
                    manualPosition,
                    mixxx::audio::kInvalidFramePos)
            ->setLabel(QStringLiteral("My drop"));
    m_pTrack->createAndAddCue(mixxx::CueType::Loop, 3, beatPos(100), beatPos(108));

    EXPECT_EQ(5, AnalyzerHotcues::addHotcues(m_pTrack.get(), *pBeats, anchors(), 8, config()));

    EXPECT_EQ(manualPosition, hotcue(1)->getPosition());
    EXPECT_EQ(QStringLiteral("My drop"), hotcue(1)->getLabel());
    EXPECT_EQ(mixxx::CueType::Loop, hotcue(3)->getType());
    EXPECT_EQ(beatPos(100), hotcue(3)->getPosition());
    EXPECT_EQ(beatPos(108), hotcue(3)->getEndPosition());
    // The other phrase changes, without the one the manual hotcue sits on, in
    // the free slots 0, 2, 4, 5, 6.
    const std::vector<std::pair<int, int>> expected = {
            {0, 0}, {2, 32}, {4, 128}, {5, 160}, {6, 224}};
    for (const auto& [slot, beat] : expected) {
        ASSERT_TRUE(hotcue(slot)) << slot;
        EXPECT_EQ(beatPos(beat), hotcue(slot)->getPosition()) << slot;
    }
    EXPECT_FALSE(hotcue(7));

    // Running again changes nothing: every phrase change has a hotcue.
    EXPECT_EQ(0, AnalyzerHotcues::addHotcues(m_pTrack.get(), *pBeats, anchors(), 8, config()));
}

TEST_F(AnalyzerHotcuesTest, OnlyNewTracksWithoutHotcuesUnlessRequested) {
    AnalyzerHotcues analyzer(config(), true);
    AnalyzerTrack::Options requested;
    requested.generateHotcues = true;

    EXPECT_TRUE(initialize(&analyzer)) << "no beats and no hotcues yet";

    config()->setValue(ConfigKey(BPM_CONFIG_KEY, BPM_AUTO_HOTCUES_ENABLED), false);
    EXPECT_FALSE(initialize(&analyzer)) << "disabled";
    EXPECT_TRUE(initialize(&analyzer, requested));
    config()->setValue(ConfigKey(BPM_CONFIG_KEY, BPM_AUTO_HOTCUES_ENABLED), true);

    m_pTrack->createAndAddCue(mixxx::CueType::HotCue,
            5,
            beatPos(8),
            mixxx::audio::kInvalidFramePos);
    EXPECT_FALSE(initialize(&analyzer)) << "the track has a hotcue";
    EXPECT_TRUE(initialize(&analyzer, requested));
    m_pTrack->removeCue(hotcue(5));

    ASSERT_TRUE(m_pTrack->trySetBeats(beats()));
    EXPECT_FALSE(initialize(&analyzer)) << "analyzed before";
    EXPECT_TRUE(initialize(&analyzer, requested));
}

TEST_F(AnalyzerHotcuesTest, BeatDetectionDisabled) {
    config()->setValue(ConfigKey(BPM_CONFIG_KEY, BPM_DETECTION_ENABLED), false);
    AnalyzerHotcues library(config(), true);
    AnalyzerHotcues deck(config(), false);
    EXPECT_TRUE(initialize(&library)) << "library analysis detects beats anyway";
    EXPECT_FALSE(initialize(&deck)) << "no beats will be detected";
}

TEST_F(AnalyzerHotcuesTest, AnalyzesAudio) {
    // The test song as sines: 50 Hz, 700 Hz and 7 kHz at the section levels.
    std::vector<CSAMPLE> samples;
    SINT frame = 0;
    for (const auto& [bars, bands] : kSections) {
        const SINT end = frame + static_cast<SINT>(bars * 4 * kFramesPerBeat);
        for (; frame < end; ++frame) {
            const double t = static_cast<double>(frame) / kSampleRate.value();
            const auto x = static_cast<CSAMPLE>(
                    (bands[0] * std::sin(2 * std::numbers::pi * 50 * t) +
                            bands[1] * std::sin(2 * std::numbers::pi * 700 * t) +
                            bands[2] * std::sin(2 * std::numbers::pi * 7000 * t)) /
                    1000.0);
            samples.push_back(x);
            samples.push_back(x);
        }
    }
    AnalyzerHotcues analyzer(config(), true);
    ASSERT_TRUE(analyzer.initialize(AnalyzerTrack(m_pTrack),
            kSampleRate,
            kChannelCount,
            frame));
    // Chunks as the analyzer thread sends them.
    constexpr SINT kChunk = 4096 * 2;
    for (SINT i = 0; i < static_cast<SINT>(samples.size()); i += kChunk) {
        ASSERT_TRUE(analyzer.processSamples(samples.data() + i,
                std::min(kChunk, static_cast<SINT>(samples.size()) - i)));
    }
    // AnalyzerBeats stores the beats before.
    ASSERT_TRUE(m_pTrack->trySetBeats(beats()));
    analyzer.storeResults(m_pTrack);
    analyzer.cleanup();

    const std::vector<int> expected = {0, 32, 64, 128, 160, 224};
    for (int i = 0; i < 6; ++i) {
        ASSERT_TRUE(hotcue(i)) << i;
        EXPECT_EQ(beatPos(expected[i]), hotcue(i)->getPosition()) << i;
    }
    EXPECT_FALSE(hotcue(6));
}
