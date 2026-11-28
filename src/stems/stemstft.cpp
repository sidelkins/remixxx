// [AI-generated text: the comments in this file were written by Claude Code.]

#include "stems/stemstft.h"

#include <cmath>
#include <numbers>

#include <dsp/transforms/FFT.h>
#include "util/assert.h"

namespace mixxx {
namespace stems {

namespace {

/// Index into `x[0, length)` after reflect padding (no edge repeat), as numpy
/// `mode="reflect"` and torch `pad_mode="reflect"` do.
inline int reflectIndex(int i, int length) {
    if (length == 1) {
        return 0;
    }
    const int period = 2 * (length - 1);
    i %= period;
    if (i < 0) {
        i += period;
    }
    return i < length ? i : period - i;
}

} // anonymous namespace

Stft::Stft(int nfft, int hop)
        : m_nfft(nfft),
          m_hop(hop),
          m_window(nfft),
          m_fft(std::make_unique<FFTReal>(nfft)) {
    DEBUG_ASSERT(nfft % 2 == 0);
    DEBUG_ASSERT(hop > 0 && hop <= nfft);
    for (int i = 0; i < nfft; ++i) {
        m_window[i] = 0.5 - 0.5 * std::cos(2.0 * std::numbers::pi * i / nfft);
    }
}

Stft::~Stft() = default;

std::vector<std::complex<float>> Stft::forward(const float* x, int length) const {
    const int frameCount = frames(length);
    const int binCount = bins();
    const double scale = 1.0 / std::sqrt(static_cast<double>(m_nfft));
    std::vector<std::complex<float>> out(static_cast<size_t>(binCount) * frameCount);
    std::vector<double> frame(m_nfft);
    std::vector<double> re(m_nfft);
    std::vector<double> im(m_nfft);
    const int pad = m_nfft / 2;
    for (int t = 0; t < frameCount; ++t) {
        const int start = t * m_hop - pad;
        for (int i = 0; i < m_nfft; ++i) {
            const int j = start + i;
            const float sample = (j >= 0 && j < length) ? x[j] : x[reflectIndex(j, length)];
            frame[i] = sample * m_window[i];
        }
        m_fft->forward(frame.data(), re.data(), im.data());
        for (int f = 0; f < binCount; ++f) {
            out[static_cast<size_t>(f) * frameCount + t] = {
                    static_cast<float>(re[f] * scale),
                    static_cast<float>(im[f] * scale)};
        }
    }
    return out;
}

void Stft::inverse(const std::complex<float>* z, int frameCount, float* out, int length) const {
    const int binCount = bins();
    const int pad = m_nfft / 2;
    // FFTReal::inverse() scales by 1/nfft; normalized=True wants sqrt(nfft)
    // on top of the plain inverse DFT.
    const double scale = std::sqrt(static_cast<double>(m_nfft));
    const int outLength = m_nfft + m_hop * (frameCount - 1);
    std::vector<double> sum(outLength, 0.0);
    std::vector<double> windowSum(outLength, 0.0);
    std::vector<double> re(binCount);
    std::vector<double> im(binCount);
    std::vector<double> frame(m_nfft);
    for (int t = 0; t < frameCount; ++t) {
        for (int f = 0; f < binCount; ++f) {
            const auto c = z[static_cast<size_t>(f) * frameCount + t];
            re[f] = c.real();
            im[f] = c.imag();
        }
        m_fft->inverse(re.data(), im.data(), frame.data());
        const int start = t * m_hop;
        for (int i = 0; i < m_nfft; ++i) {
            sum[start + i] += frame[i] * scale * m_window[i];
            windowSum[start + i] += m_window[i] * m_window[i];
        }
    }
    for (int i = 0; i < length; ++i) {
        const int j = i + pad;
        if (j >= outLength) {
            out[i] = 0.0f;
            continue;
        }
        out[i] = static_cast<float>(windowSum[j] > 1e-11 ? sum[j] / windowSum[j] : 0.0);
    }
}

} // namespace stems
} // namespace mixxx

// [End of AI-generated text.]
