// [AI-generated text: the comments in this file were written by Claude Code.]

#include "stems/stemmodel.h"

#include <onnxruntime_cxx_api.h>

#include <QFileInfo>
#include <QObject>
#include <algorithm>
#include <complex>

#include "stems/stemstft.h"
#include "util/assert.h"
#include "util/logger.h"

namespace mixxx {
namespace stems {

namespace {

const Logger kLogger("StemModel");

constexpr int kNfft = 4096;
constexpr int kHop = 1024;

/// Reflect-pad `x` (numpy/torch `mode="reflect"`) by `left`/`right` samples.
std::vector<float> reflectPad(const std::vector<float>& x, int left, int right) {
    const int n = static_cast<int>(x.size());
    std::vector<float> out(left + n + right);
    const int period = 2 * (n - 1);
    for (int i = 0; i < static_cast<int>(out.size()); ++i) {
        int j = (i - left) % period;
        if (j < 0) {
            j += period;
        }
        out[i] = x[j < n ? j : period - j];
    }
    return out;
}

Ort::Env& ortEnv() {
    static Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "mixxx-stems");
    return env;
}

std::vector<int64_t> inputShape(const Ort::Session& session, size_t index) {
    return session.GetInputTypeInfo(index).GetTensorTypeAndShapeInfo().GetShape();
}

/// Base for models run with ONNX Runtime.
class OrtStemModel : public StemModel {
  public:
    OrtStemModel(Ort::Session&& session)
            : m_session(std::move(session)),
              m_memoryInfo(Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault)) {
        Ort::AllocatorWithDefaultOptions allocator;
        for (size_t i = 0; i < m_session.GetInputCount(); ++i) {
            m_inputNames.push_back(m_session.GetInputNameAllocated(i, allocator).get());
        }
        for (size_t i = 0; i < m_session.GetOutputCount(); ++i) {
            m_outputNames.push_back(m_session.GetOutputNameAllocated(i, allocator).get());
        }
    }

  protected:
    std::vector<Ort::Value> run(std::vector<Ort::Value>& inputs) {
        std::vector<const char*> in;
        std::vector<const char*> out;
        for (const auto& name : m_inputNames) {
            in.push_back(name.c_str());
        }
        for (const auto& name : m_outputNames) {
            out.push_back(name.c_str());
        }
        return m_session.Run(Ort::RunOptions{nullptr},
                in.data(),
                inputs.data(),
                inputs.size(),
                out.data(),
                out.size());
    }

    Ort::Value tensor(std::vector<float>& data, const std::vector<int64_t>& shape) {
        return Ort::Value::CreateTensor<float>(
                m_memoryInfo, data.data(), data.size(), shape.data(), shape.size());
    }

    Ort::Session m_session;
    Ort::MemoryInfo m_memoryInfo;
    std::vector<std::string> m_inputNames;
    std::vector<std::string> m_outputNames;
};

/// HTDemucs (Rouard et al. 2023), exported with `tools/stems/export_htdemucs.py`.
/// STFT handling follows `HTDemucs._spec()` / `_ispec()`.
class HTDemucsModel : public OrtStemModel {
  public:
    HTDemucsModel(Ort::Session&& session, int segmentLength)
            : OrtStemModel(std::move(session)),
              m_length(segmentLength),
              m_frames((segmentLength + kHop - 1) / kHop),
              m_stft(kNfft, kHop) {
    }

    Architecture architecture() const override {
        return Architecture::HTDemucs;
    }
    int segmentLength() const override {
        return m_length;
    }

    std::array<StereoBuffer, kStemCount> process(const StereoBuffer& segment) override {
        DEBUG_ASSERT(static_cast<int>(segment[0].size()) == m_length);
        const int bins = kNfft / 2; // the Nyquist bin is dropped
        const size_t plane = static_cast<size_t>(bins) * m_frames;

        // _spec(): pad so the STFT frames line up with the waveform, then
        // drop the Nyquist bin and two frames on each side.
        const int pad = kHop / 2 * 3;
        std::vector<float> mix(2 * static_cast<size_t>(m_length));
        std::vector<float> spec(4 * plane);
        for (int c = 0; c < 2; ++c) {
            std::copy(segment[c].begin(), segment[c].end(), mix.begin() + c * m_length);
            const auto padded = reflectPad(segment[c], pad, pad + m_frames * kHop - m_length);
            const auto z = m_stft.forward(padded.data(), static_cast<int>(padded.size()));
            const int zFrames = m_stft.frames(static_cast<int>(padded.size()));
            DEBUG_ASSERT(zFrames == m_frames + 4);
            for (int f = 0; f < bins; ++f) {
                for (int t = 0; t < m_frames; ++t) {
                    const auto v = z[static_cast<size_t>(f) * zFrames + t + 2];
                    spec[(2 * c) * plane + f * m_frames + t] = v.real();
                    spec[(2 * c + 1) * plane + f * m_frames + t] = v.imag();
                }
            }
        }

        std::vector<Ort::Value> inputs;
        inputs.push_back(tensor(mix, {1, 2, m_length}));
        inputs.push_back(tensor(spec, {1, 4, bins, m_frames}));
        auto outputs = run(inputs);
        const float* pSpecOut = outputs[0].GetTensorData<float>(); // (1, S, 4, F, T)
        const float* pWaveOut = outputs[1].GetTensorData<float>(); // (1, S, 2, L)

        // _ispec(): restore the Nyquist bin and the two frames on each side.
        const int zFrames = m_frames + 4;
        const int zBins = bins + 1;
        const int istftLength = kHop * m_frames + 2 * pad;
        std::vector<std::complex<float>> z(static_cast<size_t>(zBins) * zFrames);
        std::vector<float> wave(istftLength);
        std::array<StereoBuffer, kStemCount> result;
        for (int s = 0; s < kStemCount; ++s) {
            for (int c = 0; c < 2; ++c) {
                std::fill(z.begin(), z.end(), std::complex<float>());
                const float* pRe = pSpecOut + (static_cast<size_t>(s) * 4 + 2 * c) * plane;
                const float* pIm = pRe + plane;
                for (int f = 0; f < bins; ++f) {
                    for (int t = 0; t < m_frames; ++t) {
                        z[static_cast<size_t>(f) * zFrames + t + 2] = {
                                pRe[f * m_frames + t], pIm[f * m_frames + t]};
                    }
                }
                m_stft.inverse(z.data(), zFrames, wave.data(), istftLength);
                const float* pWave = pWaveOut + (static_cast<size_t>(s) * 2 + c) * m_length;
                auto& out = result[s][c];
                out.resize(m_length);
                for (int i = 0; i < m_length; ++i) {
                    out[i] = wave[pad + i] + pWave[i];
                }
            }
        }
        return result;
    }

  private:
    const int m_length;
    const int m_frames;
    Stft m_stft;
};

} // anonymous namespace

std::unique_ptr<StemModel> StemModel::load(const QString& fileName,
        int threadCount,
        QString* pError) {
    try {
        Ort::SessionOptions options;
        options.SetIntraOpNumThreads(threadCount);
        options.SetInterOpNumThreads(1);
        // Measured on HTDemucs: the arena and memory patterns keep up to
        // 1 GB more allocated, without making inference faster.
        options.DisableCpuMemArena();
        options.DisableMemPattern();
        options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        const std::string path = QFileInfo(fileName).absoluteFilePath().toStdString();
        Ort::Session session(ortEnv(), path.c_str(), options);

        if (session.GetInputCount() == 2) {
            // HTDemucs: mix (1, 2, L), spec (1, 4, F, T)
            const auto shape = inputShape(session, 0);
            if (shape.size() == 3 && shape[1] == 2 && shape[2] > 0) {
                return std::make_unique<HTDemucsModel>(
                        std::move(session), static_cast<int>(shape[2]));
            }
        }
        if (pError) {
            *pError = QObject::tr("Unsupported stem separation model: %1").arg(fileName);
        }
    } catch (const Ort::Exception& e) {
        if (pError) {
            *pError = QString::fromUtf8(e.what());
        }
    }
    kLogger.warning() << "Failed to load" << fileName << (pError ? *pError : QString());
    return nullptr;
}

} // namespace stems
} // namespace mixxx

// [End of AI-generated text.]
