// [AI-generated text: the comments in this file were written by Claude Code.]

#include "stems/stemseparator.h"

#include <QObject>
#include <algorithm>

#include "util/assert.h"

namespace mixxx {
namespace stems {

StemSeparator::StemSeparator(StemModel* pModel, double overlap)
        : m_pModel(pModel),
          m_overlap(std::clamp(overlap, 0.0, 0.9)) {
    DEBUG_ASSERT(m_pModel);
}

bool StemSeparator::separate(const StereoBuffer& mix,
        const Sink& sink,
        const ProgressCallback& progress) {
    const int length = m_pModel->segmentLength();
    const int stride = std::max(1, static_cast<int>((1.0 - m_overlap) * length));
    const int64_t total = static_cast<int64_t>(mix[0].size());
    if (total == 0) {
        return true;
    }

    // Triangular weights with their maximum in the middle of the segment,
    // like demucs.apply.apply_model().
    std::vector<float> weight(length);
    const int half = length / 2;
    for (int i = 0; i < length; ++i) {
        weight[i] = static_cast<float>(i < half ? i + 1 : length - i) /
                static_cast<float>(std::max(half, length - half));
    }

    // Output not yet finished, starting at absolute frame `base`.
    std::array<StereoBuffer, StemModel::kStemCount> acc;
    std::vector<float> weightSum;
    int64_t base = 0;

    auto emitUpTo = [&](int64_t end) -> bool {
        const int count = static_cast<int>(end - base);
        if (count <= 0) {
            return true;
        }
        std::array<StereoBuffer, StemModel::kStemCount> block;
        for (int s = 0; s < StemModel::kStemCount; ++s) {
            for (int c = 0; c < 2; ++c) {
                auto& a = acc[s][c];
                block[s][c].resize(count);
                for (int i = 0; i < count; ++i) {
                    block[s][c][i] = a[i] / weightSum[i];
                }
                a.erase(a.begin(), a.begin() + count);
            }
        }
        weightSum.erase(weightSum.begin(), weightSum.begin() + count);
        base = end;
        return sink(block, count);
    };

    StereoBuffer segment;
    segment[0].resize(length);
    segment[1].resize(length);
    for (int64_t offset = 0;; offset += stride) {
        // A short last segment is extended with the audio before it (centred),
        // like demucs' TensorChunk.padded(); zeros only outside of the track.
        const int count = static_cast<int>(std::min<int64_t>(length, total - offset));
        const int64_t start = offset - (length - count) / 2;
        for (int c = 0; c < 2; ++c) {
            for (int i = 0; i < length; ++i) {
                const int64_t j = start + i;
                segment[c][i] = (j >= 0 && j < total) ? mix[c][j] : 0.0f;
            }
        }

        const auto separated = m_pModel->process(segment);

        const size_t needed = static_cast<size_t>(offset + count - base);
        if (weightSum.size() < needed) {
            weightSum.resize(needed, 0.0f);
            for (auto& stem : acc) {
                stem[0].resize(needed, 0.0f);
                stem[1].resize(needed, 0.0f);
            }
        }
        const int64_t accOffset = offset - base;
        const int64_t segOffset = offset - start;
        for (int s = 0; s < StemModel::kStemCount; ++s) {
            for (int c = 0; c < 2; ++c) {
                float* pAcc = acc[s][c].data() + accOffset;
                const float* pSeg = separated[s][c].data() + segOffset;
                for (int i = 0; i < count; ++i) {
                    pAcc[i] += pSeg[i] * weight[i];
                }
            }
        }
        for (int i = 0; i < count; ++i) {
            weightSum[accOffset + i] += weight[i];
        }

        const bool last = offset + length >= total;
        if (!emitUpTo(last ? total : std::min<int64_t>(offset + stride, total))) {
            m_errorString = QObject::tr("Writing the stems failed");
            return false;
        }
        if (progress && !progress(static_cast<double>(offset + count) / total)) {
            m_errorString = QObject::tr("Cancelled");
            return false;
        }
        if (last) {
            return true;
        }
    }
}

} // namespace stems
} // namespace mixxx

// [End of AI-generated text.]
