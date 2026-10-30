#pragma once

#include <optional>
#include <vector>

#include "analyzer/analyzer.h"
#include "analyzer/autohotcues.h"
#include "preferences/beatdetectionsettings.h"
#include "preferences/usersettings.h"
#include "track/beats.h"

class Track;

/// Places hotcues at the phrase changes of a track (see `mixxx::autohotcues`).
///
/// Automatic hotcues never replace or move a hotcue the track already has:
/// they only go into empty hotcue slots, and never onto a beat that already
/// has a hotcue. Without an explicit request
/// (`AnalyzerTrack::Options::generateHotcues`) only a track without any hotcue
/// gets them, and only when its beats are detected in the same run (the first
/// analysis, or a reanalysis), so hotcues the user deleted do not come back
/// the next time the track is loaded.
class AnalyzerHotcues : public Analyzer {
  public:
    AnalyzerHotcues(UserSettingsPointer pConfig, bool enforceBpmDetection);
    ~AnalyzerHotcues() override = default;

    bool initialize(const AnalyzerTrack& track,
            mixxx::audio::SampleRate sampleRate,
            mixxx::audio::ChannelCount channelCount,
            SINT frameLength) override;
    bool processSamples(const CSAMPLE* pIn, SINT count) override;
    void storeResults(TrackPointer pTrack) override;
    void cleanup() override;

    /// The beats from the track start up to `endPosition`.
    static std::vector<mixxx::audio::FramePos> gridBeats(
            const mixxx::Beats& beats, mixxx::audio::FramePos endPosition);

    /// Adds hotcues at `anchors` (most important first) to `pTrack` in the
    /// empty slots among the first `maxHotcues`, assigned in time order.
    /// Anchors on a beat that already has a hotcue are skipped. Returns how
    /// many hotcues were added.
    static int addHotcues(Track* pTrack,
            const mixxx::Beats& beats,
            const std::vector<mixxx::autohotcues::Anchor>& anchors,
            int maxHotcues,
            UserSettingsPointer pConfig);

  private:
    UserSettingsPointer m_pConfig;
    BeatDetectionSettings m_bpmSettings;
    bool m_enforceBpmDetection;
    int m_maxHotcues;
    mixxx::audio::SampleRate m_sampleRate;
    mixxx::audio::ChannelCount m_channelCount;
    std::optional<mixxx::autohotcues::BandPeaks> m_bandPeaks;
};
