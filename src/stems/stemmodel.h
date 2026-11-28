// [AI-generated text: the comments in this file were written by Claude Code.]

#pragma once

#include <QString>
#include <array>
#include <memory>
#include <vector>

namespace mixxx {
namespace stems {

/// Planar stereo audio: `channel[0]` left, `channel[1]` right.
using StereoBuffer = std::array<std::vector<float>, 2>;

/// A source separation network, run with ONNX Runtime on one fixed-size
/// segment of 44.1 kHz stereo audio at a time. The STFT and iSTFT are done
/// here; the ONNX graph only holds the network between them.
///
/// Stem order of all models: drums, bass, other, vocals.
class StemModel {
  public:
    static constexpr int kSampleRate = 44100;
    static constexpr int kStemCount = 4;

    enum class Architecture {
        HTDemucs, ///< inputs `mix` (1,2,L) + `spec` (1,4,F,T); outputs spectrogram + waveform
    };

    virtual ~StemModel() = default;

    /// Loads an ONNX model. The segment length is taken from the graph's
    /// inputs. Returns nullptr and sets `pError` on failure.
    static std::unique_ptr<StemModel> load(const QString& fileName,
            int threadCount,
            QString* pError);

    virtual Architecture architecture() const = 0;

    /// Length in samples of the segments `process()` takes.
    virtual int segmentLength() const = 0;

    /// Separate one segment of exactly `segmentLength()` samples per channel.
    /// Returns `kStemCount` stereo buffers of `segmentLength()` samples.
    virtual std::array<StereoBuffer, kStemCount> process(const StereoBuffer& segment) = 0;
};

} // namespace stems
} // namespace mixxx

// [End of AI-generated text.]
