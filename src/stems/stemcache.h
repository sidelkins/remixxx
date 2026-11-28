// [AI-generated text: the comments in this file were written by Claude Code.]

#pragma once

#include <QList>
#include <QString>

#include "track/steminfo.h"
#include "track/track_decl.h"

namespace mixxx {
namespace stems {

/// Location of generated stem files.
///
/// Stems generated for a track are cached as `<directory>/<key>.stem.mp4`,
/// where the key is derived from the track file's path. The directory and the
/// playback switch are process-wide and set from the preferences.
class StemCache {
  public:
    /// The default cache directory below the Mixxx settings directory.
    static QString defaultDirectory(const QString& settingsPath);

    static void setDirectory(const QString& directory);
    static QString directory();

    /// Whether decks play generated stems instead of the original file.
    static void setPlaybackEnabled(bool enabled);
    static bool isPlaybackEnabled();

    /// The cache file for the track's current file (it may not exist).
    static QString fileNameForTrack(const TrackPointer& pTrack);

    /// The cache file of the track if it exists, otherwise an empty string.
    static QString existingFileForTrack(const TrackPointer& pTrack);

    /// False for tracks whose file is a stem file already.
    static bool canGenerateFor(const TrackPointer& pTrack);

    /// Names and colors of the generated stems, in file order.
    static QList<StemInfo> stemInfos();

    enum class Status {
        None,    ///< no stems generated
        Pending, ///< queued or being separated
        Ready,   ///< stems generated
    };
    /// Status of the track with the file at `location`. Cheap: answered from
    /// memory (the cache directory is scanned once), so it can be called
    /// when painting the library table.
    static Status status(const QString& location);
    /// Updated by StemSeparationManager.
    static void setPending(const QString& location, bool pending);
    static void setReady(const QString& location, bool ready);
    /// Forget everything known about the cache directory, e.g. after its
    /// files have been deleted.
    static void rescan();

  private:
    static QString keyForLocation(const QString& location);
};

} // namespace stems
} // namespace mixxx

// [End of AI-generated text.]
