// [AI-generated text: the comments in this file were written by Claude Code.]

#pragma once

#include <complex>
#include <memory>
#include <vector>

class FFTReal;

namespace mixxx {
namespace stems {

/// Short-time Fourier transform with the conventions of `torch.stft` /
/// `torch.istft` as used by the stem separation models:
/// `center=True`, reflect padding, `normalized=True` (scaled by 1/sqrt(nfft)),
/// `onesided=True`, periodic Hann window. Not real-time safe (allocates).
class Stft {
  public:
    Stft(int nfft, int hop);
    ~Stft();
    Stft(const Stft&) = delete;
    Stft& operator=(const Stft&) = delete;

    int nfft() const {
        return m_nfft;
    }
    int hop() const {
        return m_hop;
    }
    int bins() const {
        return m_nfft / 2 + 1;
    }
    /// Number of frames `forward()` produces for a signal of `length` samples.
    int frames(int length) const {
        return 1 + length / m_hop;
    }

    /// `x`: `length` samples of one channel.
    /// Result: `bins() * frames(length)` values, bin-major
    /// (`out[bin * frames + frame]`), like torch's (F, T) layout.
    std::vector<std::complex<float>> forward(const float* x, int length) const;

    /// Inverse of `forward()`. `z` has the layout `forward()` returns with
    /// `frameCount` frames, `out` receives `length` samples.
    void inverse(const std::complex<float>* z, int frameCount, float* out, int length) const;

  private:
    const int m_nfft;
    const int m_hop;
    std::vector<double> m_window;
    std::unique_ptr<FFTReal> m_fft;
};

} // namespace stems
} // namespace mixxx

// [End of AI-generated text.]
