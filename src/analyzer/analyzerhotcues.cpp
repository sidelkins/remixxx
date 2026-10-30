#include "analyzer/analyzerhotcues.h"

#include <algorithm>

#include "analyzer/analyzertrack.h"
#include "preferences/colorpalettesettings.h"
#include "track/track.h"
#include "util/logger.h"
#include "util/math.h"

namespace {

const mixxx::Logger kLogger("AnalyzerHotcues");

bool hasHotcues(const Track& track) {
    const QList<CuePointer> cues = track.getCuePoints();
    return std::any_of(cues.cbegin(), cues.cend(), [](const CuePointer& pCue) {
        return pCue->getHotCue() != Cue::kNoHotCue;
    });
}

/// The color a hotcue set by hand in slot `hotcueIndex` gets (see
/// `CueControl::hotcueSet`).
mixxx::RgbColor hotcueColor(UserSettingsPointer pConfig, int hotcueIndex) {
    const ColorPalette palette = ColorPaletteSettings(pConfig).getHotcueColorPalette();
    if (pConfig->getValue(ConfigKey("[Controls]", "auto_hotcue_colors"), false)) {
        return palette.colorForHotcueIndex(hotcueIndex);
    }
    const int colorIndex = pConfig->getValue(
            ConfigKey("[Controls]", "HotcueDefaultColorIndex"), -1);
    if (colorIndex < 0 || colorIndex >= palette.size()) {
        return palette.defaultColor();
    }
    return palette.at(colorIndex);
}

} // anonymous namespace

AnalyzerHotcues::AnalyzerHotcues(UserSettingsPointer pConfig, bool enforceBpmDetection)
        : m_pConfig(pConfig),
          m_bpmSettings(pConfig),
          m_enforceBpmDetection(enforceBpmDetection),
          m_maxHotcues(0) {
}

bool AnalyzerHotcues::initialize(const AnalyzerTrack& track,
        mixxx::audio::SampleRate sampleRate,
        mixxx::audio::ChannelCount channelCount,
        SINT frameLength) {
    if (frameLength <= 0 || !sampleRate.isValid() || !channelCount.isValid()) {
        return false;
    }
    const TrackPointer& pTrack = track.getTrack();
    if (!track.getOptions().generateHotcues.value_or(false)) {
        if (!m_bpmSettings.getAutoHotcuesEnabled()) {
            return false;
        }
        // Only together with beats detected in this run: a track that has
        // beats was analyzed before, and its hotcues (or their absence) are
        // the user's choice.
        const bool beatsDetectedNow = !pTrack->getBeats() &&
                !pTrack->isBpmLocked() &&
                (m_enforceBpmDetection || m_bpmSettings.getBpmDetectionEnabled());
        if (!beatsDetectedNow || hasHotcues(*pTrack)) {
            return false;
        }
    }

    m_maxHotcues = math_clamp(m_bpmSettings.getAutoHotcuesCount(),
            1,
            mixxx::autohotcues::kMaxHotcues);
    m_sampleRate = sampleRate;
    m_channelCount = channelCount;
    m_bandPeaks.emplace(sampleRate, frameLength);
    return true;
}

bool AnalyzerHotcues::processSamples(const CSAMPLE* pIn, SINT count) {
    VERIFY_OR_DEBUG_ASSERT(m_bandPeaks) {
        return false;
    }
    m_bandPeaks->process(pIn, count / m_channelCount, m_channelCount);
    return true;
}

void AnalyzerHotcues::storeResults(TrackPointer pTrack) {
    VERIFY_OR_DEBUG_ASSERT(m_bandPeaks) {
        return;
    }
    const mixxx::BeatsPointer pBeats = pTrack->getBeats();
    if (!pBeats) {
        kLogger.debug() << "No beats, no automatic hotcues for" << pTrack->getLocation();
        return;
    }
    const auto detail = m_bandPeaks->quantized();
    const auto beats = mixxx::autohotcues::estimateBars(
            gridBeats(*pBeats,
                    mixxx::audio::FramePos(
                            static_cast<double>(m_bandPeaks->framesProcessed()))),
            detail,
            m_sampleRate);
    const auto phrases = mixxx::autohotcues::detectPhrases(beats, detail, m_sampleRate);
    if (!phrases) {
        kLogger.debug() << "No phrases found in" << pTrack->getLocation();
        return;
    }
    const int added = addHotcues(pTrack.get(),
            *pBeats,
            mixxx::autohotcues::hotcueAnchors(beats, *phrases),
            m_maxHotcues,
            m_pConfig);
    kLogger.debug() << "Added" << added << "automatic hotcues to" << pTrack->getLocation();
}

void AnalyzerHotcues::cleanup() {
    m_bandPeaks.reset();
}

// static
std::vector<mixxx::audio::FramePos> AnalyzerHotcues::gridBeats(
        const mixxx::Beats& beats, mixxx::audio::FramePos endPosition) {
    std::vector<mixxx::audio::FramePos> out;
    for (auto it = beats.iteratorFrom(mixxx::audio::kStartFramePos); *it < endPosition; ++it) {
        out.push_back(*it);
    }
    return out;
}

// static
int AnalyzerHotcues::addHotcues(Track* pTrack,
        const mixxx::Beats& beats,
        const std::vector<mixxx::autohotcues::Anchor>& anchors,
        int maxHotcues,
        UserSettingsPointer pConfig) {
    // The slots and beats the track's own hotcues (of any type) take.
    std::vector<bool> slotUsed(maxHotcues, false);
    std::vector<mixxx::audio::FramePos> usedBeats;
    for (const CuePointer& pCue : pTrack->getCuePoints()) {
        const int hotcue = pCue->getHotCue();
        if (hotcue == Cue::kNoHotCue) {
            continue;
        }
        if (hotcue >= 0 && hotcue < maxHotcues) {
            slotUsed[hotcue] = true;
        }
        const mixxx::audio::FramePos position = pCue->getPosition();
        if (position.isValid()) {
            usedBeats.push_back(beats.findClosestBeat(position));
        }
    }
    std::vector<int> freeSlots;
    for (int i = 0; i < maxHotcues; ++i) {
        if (!slotUsed[i]) {
            freeSlots.push_back(i);
        }
    }

    std::vector<mixxx::autohotcues::Anchor> selected;
    for (const auto& anchor : anchors) {
        if (selected.size() >= freeSlots.size()) {
            break;
        }
        const bool onUsedBeat = std::any_of(usedBeats.cbegin(),
                usedBeats.cend(),
                [&anchor](mixxx::audio::FramePos used) {
                    return used.isValid() && std::abs(used - anchor.position) < 1.0;
                });
        if (!onUsedBeat) {
            selected.push_back(anchor);
        }
    }
    std::sort(selected.begin(), selected.end(), [](const auto& lhs, const auto& rhs) {
        return lhs.position < rhs.position;
    });

    int added = 0;
    for (std::size_t i = 0; i < selected.size(); ++i) {
        const int hotcue = freeSlots[i];
        // The user may have set this hotcue while the track was analyzed.
        if (pTrack->findHotcueByIndex(hotcue)) {
            continue;
        }
        CuePointer pCue = pTrack->createAndAddCue(mixxx::CueType::HotCue,
                hotcue,
                selected[i].position,
                mixxx::audio::kInvalidFramePos,
                hotcueColor(pConfig, hotcue));
        if (pCue) {
            pCue->setLabel(selected[i].label);
            ++added;
        }
    }
    return added;
}
