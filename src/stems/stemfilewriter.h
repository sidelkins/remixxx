// [AI-generated text: the comments in this file were written by Claude Code.]

#pragma once

#include <QByteArray>
#include <QString>
#include <array>
#include <memory>

#include "audio/types.h"

namespace mixxx {
namespace stems {

/// Writes separated stems into an MP4 container that `SoundSourceSTEM` can
/// play: stream 0 is the (unused) main mix, streams 1..4 are the stems, all
/// stereo AAC at the same sample rate.
///
/// `SoundSourceSTEM` never decodes the main mix stream, so it is written as a
/// single silent AAC frame to save space. The NI stem manifest with the stem
/// names and colors is added by `finish()`.
///
/// Usage: `open()`, `write()` any number of times, `finish()`. Not real-time
/// safe. Destroying an unfinished writer deletes the incomplete file.
class StemFileWriter {
  public:
    static constexpr int kStemCount = 4;

    StemFileWriter();
    ~StemFileWriter();
    StemFileWriter(const StemFileWriter&) = delete;
    StemFileWriter& operator=(const StemFileWriter&) = delete;

    /// `bitrate` per stem in bit/s.
    bool open(const QString& fileName,
            mixxx::audio::SampleRate sampleRate,
            int bitrate = 256000);

    /// Append `frameCount` stereo frames to every stem. `stems[s]` points to
    /// `2 * frameCount` interleaved samples of stem `s`.
    bool write(const std::array<const float*, kStemCount>& stems, int frameCount);

    /// Flush the encoders and finalize the file. `stemManifest` is the NI
    /// stem manifest (JSON, see `stemManifest()`), without it Mixxx does not
    /// recognize the file as a stem file.
    bool finish(const QByteArray& stemManifest);

    /// An NI stem manifest for stems with these names and colors (#rrggbb).
    static QByteArray stemManifest(const std::array<QString, kStemCount>& names,
            const std::array<QString, kStemCount>& colors);

    const QString& errorString() const {
        return m_errorString;
    }

  private:
    struct Private;
    bool fail(const QString& what, int avError = 0);
    bool encodeBufferedFrames(bool flush);
    bool insertStemManifest(const QByteArray& manifest);

    std::unique_ptr<Private> m_d;
    QString m_fileName;
    QString m_errorString;
};

} // namespace stems
} // namespace mixxx

// [End of AI-generated text.]
