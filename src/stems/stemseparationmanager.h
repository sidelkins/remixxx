// [AI-generated text: the comments in this file were written by Claude Code.]

#pragma once

#include <QMutex>
#include <QObject>
#include <QQueue>
#include <QThread>
#include <QWaitCondition>
#include <atomic>
#include <memory>
#include <vector>

#include "preferences/usersettings.h"
#include "track/trackid.h"
#include "track/track_decl.h"

class ControlObject;
class TrackCollectionManager;

namespace mixxx {
namespace stems {

/// Quality/speed presets for stem separation. All use HTDemucs; they differ
/// in model file (segment length, int8 or float weights) and in how much
/// consecutive segments overlap.
enum class StemSeparationPreset {
    Fast = 0,     ///< 3.9 s segments, int8, 10 % overlap; ~650 MB
    Balanced = 1, ///< 3.9 s segments, int8, 25 % overlap; ~650 MB
    Best = 2,     ///< 7.8 s segments, float, 25 % overlap; ~2 GB
};

/// Settings group and keys of the stem separation preferences.
struct StemSeparationSettings {
    static const QString kGroup;
    static const ConfigKey kPlaybackEnabled;   ///< bool, default true
    static const ConfigKey kPreset;            ///< int StemSeparationPreset, default Fast
    static const ConfigKey kThreads;           ///< int, 0 = all cores but one
    static const ConfigKey kModelDirectory;    ///< path, default <settings>/models/stems
    static const ConfigKey kCacheDirectory;    ///< path, default <settings>/stems

    static QString modelDirectory(const UserSettingsPointer& pConfig);
    static QString cacheDirectory(const UserSettingsPointer& pConfig);
    static StemSeparationPreset preset(const UserSettingsPointer& pConfig);
    static int threadCount(const UserSettingsPointer& pConfig);
    /// The model file name the preset needs (in the model directory).
    static QString modelFileName(StemSeparationPreset preset);
    static double overlap(StemSeparationPreset preset);
    /// Full path of the model file the configured preset needs.
    static QString modelPath(const UserSettingsPointer& pConfig);
};

/// Separates tracks into stems in a background thread, one at a time, and
/// stores them in the `StemCache`. The model is loaded for a batch of tracks
/// and released when the queue is empty, so it only uses memory while busy.
///
/// Controls for skins and controller mappings:
/// `[Stem Separation],progress` (read-only): 0..1 for the track being
///     separated, -1 when idle;
/// `[Stem Separation],queued` (read-only): number of tracks waiting;
/// `[ChannelN],stems_generate` (button): separate the track loaded in deck N;
/// `[ChannelN],stems_status` (read-only): stems of the track loaded in deck N:
///     0 = none, 1 = queued or separating, 2 = available.
class StemSeparationManager : public QObject {
    Q_OBJECT
  public:
    StemSeparationManager(UserSettingsPointer pConfig,
            TrackCollectionManager* pTrackCollectionManager,
            QObject* pParent = nullptr);
    ~StemSeparationManager() override;

    /// Apply changed preferences (cache directory, playback switch).
    void reloadSettings();

    /// Queue tracks. Tracks that already have stems are separated again.
    /// Tracks already queued or being separated are not queued twice.
    void separate(const TrackIdList& trackIds);
    void separate(const QList<TrackPointer>& tracks);

    /// Cancel the running and all queued separations.
    void cancelAll();

    int queuedCount() const;

  signals:
    /// `progress` in [0, 1] of `pTrack`, the track currently separated.
    void progress(TrackPointer pTrack, double progress, int queuedCount);
    /// `message` explains a failure; it is empty if the separation was cancelled.
    void finished(TrackPointer pTrack, bool success, const QString& message);
    /// The stem status of tracks changed (queued, finished or failed).
    void statusChanged();

  private slots:
    void slotGenerate(double value);
    void updateDeckStatus();

  private:
    void run();

    const UserSettingsPointer m_pConfig;
    TrackCollectionManager* const m_pTrackCollectionManager;

    mutable QMutex m_mutex;
    QWaitCondition m_queueNotEmpty;
    QQueue<TrackPointer> m_queue;
    TrackId m_currentTrackId; // being separated
    std::atomic<bool> m_cancelCurrent{false};
    std::atomic<bool> m_stopping{false};
    std::unique_ptr<ControlObject> m_pProgressControl;
    std::unique_ptr<ControlObject> m_pQueuedControl;
    struct DeckControls {
        QString group;
        std::unique_ptr<ControlObject> pGenerate;
        std::unique_ptr<ControlObject> pStatus;
    };
    std::vector<DeckControls> m_deckControls;
    QThread* m_pThread;
};

} // namespace stems
} // namespace mixxx

// [End of AI-generated text.]
