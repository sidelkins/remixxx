// [AI-generated text: the comments in this file were written by Claude Code.]

// StemSeparator::separate() for tracks: decoding, resampling and writing the
// stem file. The segment processing is in stemseparator.cpp.

#include "stems/stemseparator.h"

extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

#include <QObject>
#include <algorithm>

#include "sources/audiosourcestereoproxy.h"
#include "sources/soundsourceproxy.h"
#include "stems/stemcache.h"
#include "stems/stemfilewriter.h"
#include "track/track.h"
#include "util/assert.h"
#include "util/logger.h"
#include "util/samplebuffer.h"

namespace mixxx {
namespace stems {

namespace {

const Logger kLogger("StemSeparator");

constexpr SINT kReadChunkFrames = 65536;

/// Streaming resampler for planar float stereo, wrapping libswresample.
class Resampler {
  public:
    Resampler(int fromRate, int toRate) {
        AVChannelLayout stereo;
        av_channel_layout_default(&stereo, 2);
        swr_alloc_set_opts2(&m_pSwr,
                &stereo,
                AV_SAMPLE_FMT_FLTP,
                toRate,
                &stereo,
                AV_SAMPLE_FMT_FLTP,
                fromRate,
                0,
                nullptr);
        if (m_pSwr) {
            // High quality: the stems are played back instead of the original.
            av_opt_set_int(m_pSwr, "filter_size", 64, 0);
            if (swr_init(m_pSwr) < 0) {
                swr_free(&m_pSwr);
            }
        }
    }
    ~Resampler() {
        swr_free(&m_pSwr);
    }
    bool isValid() const {
        return m_pSwr != nullptr;
    }

    /// Resample `count` frames (nullptr/0 flushes) and append them to `out`.
    void process(const float* left, const float* right, int count, StereoBuffer* pOut) {
        const int maxOut = swr_get_out_samples(m_pSwr, count);
        if (maxOut <= 0) {
            return;
        }
        auto& outL = (*pOut)[0];
        auto& outR = (*pOut)[1];
        const size_t offset = outL.size();
        outL.resize(offset + maxOut);
        outR.resize(offset + maxOut);
        uint8_t* outPlanes[2] = {reinterpret_cast<uint8_t*>(outL.data() + offset),
                reinterpret_cast<uint8_t*>(outR.data() + offset)};
        const uint8_t* inPlanes[2] = {reinterpret_cast<const uint8_t*>(left),
                reinterpret_cast<const uint8_t*>(right)};
        const int produced = swr_convert(m_pSwr, outPlanes, maxOut, count ? inPlanes : nullptr, count);
        const int kept = std::max(produced, 0);
        outL.resize(offset + kept);
        outR.resize(offset + kept);
    }

  private:
    SwrContext* m_pSwr = nullptr;
};

/// Decode the whole track as planar stereo at its own sample rate.
bool decodeTrack(const TrackPointer& pTrack,
        StereoBuffer* pOut,
        mixxx::audio::SampleRate* pSampleRate,
        QString* pError) {
    mixxx::AudioSource::OpenParams openParams;
    openParams.setChannelCount(mixxx::audio::ChannelCount::stereo());
    mixxx::AudioSourcePointer pSource = SoundSourceProxy(pTrack).openAudioSource(openParams);
    if (!pSource) {
        *pError = QObject::tr("Failed to open the track's audio file");
        return false;
    }
    const auto channelCount = pSource->getSignalInfo().getChannelCount();
    if (channelCount != mixxx::audio::ChannelCount::stereo()) {
        if (channelCount > mixxx::audio::ChannelCount::stereo()) {
            // e.g. a stem file: nothing to separate
            *pError = QObject::tr("Only mono and stereo tracks can be separated");
            return false;
        }
        pSource = mixxx::AudioSourceStereoProxy::create(pSource, kReadChunkFrames);
    }
    *pSampleRate = pSource->getSignalInfo().getSampleRate();

    const mixxx::IndexRange range = pSource->frameIndexRange();
    // Frame indices of the stem file must match the original. A range not
    // starting at 0 is padded with silence in front.
    const SINT leading = std::max<SINT>(range.start(), 0);
    auto& left = (*pOut)[0];
    auto& right = (*pOut)[1];
    left.assign(leading, 0.0f);
    right.assign(leading, 0.0f);
    left.reserve(leading + range.length());
    right.reserve(leading + range.length());

    mixxx::SampleBuffer buffer(kReadChunkFrames * 2);
    mixxx::IndexRange remaining = range;
    while (!remaining.empty()) {
        const auto chunk = remaining.splitAndShrinkFront(
                std::min<SINT>(kReadChunkFrames, remaining.length()));
        const auto readable = pSource->readSampleFrames(mixxx::WritableSampleFrames(
                chunk, mixxx::SampleBuffer::WritableSlice(buffer)));
        const SINT frames = readable.frameIndexRange().length();
        const CSAMPLE* pData = readable.readableData();
        for (SINT i = 0; i < frames; ++i) {
            left.push_back(pData[2 * i]);
            right.push_back(pData[2 * i + 1]);
        }
        // Missing frames (decoding errors) are replaced by silence to keep
        // the timing.
        for (SINT i = frames; i < chunk.length(); ++i) {
            left.push_back(0.0f);
            right.push_back(0.0f);
        }
    }
    return true;
}

} // anonymous namespace

bool StemSeparator::separate(const TrackPointer& pTrack,
        const QString& outputFileName,
        const ProgressCallback& progress) {
    StereoBuffer decoded;
    mixxx::audio::SampleRate trackRate;
    if (!decodeTrack(pTrack, &decoded, &trackRate, &m_errorString)) {
        return false;
    }
    const size_t trackFrames = decoded[0].size();
    const int rate = static_cast<int>(trackRate.value());
    const bool resample = rate != StemModel::kSampleRate;

    StereoBuffer mix;
    if (resample) {
        Resampler toModel(rate, StemModel::kSampleRate);
        if (!toModel.isValid()) {
            m_errorString = QObject::tr("Failed to set up resampling");
            return false;
        }
        toModel.process(decoded[0].data(), decoded[1].data(), static_cast<int>(trackFrames), &mix);
        toModel.process(nullptr, nullptr, 0, &mix);
        decoded = StereoBuffer(); // free memory
    } else {
        mix = std::move(decoded);
    }

    StemFileWriter writer;
    if (!writer.open(outputFileName, trackRate)) {
        m_errorString = writer.errorString();
        return false;
    }

    std::array<std::unique_ptr<Resampler>, StemModel::kStemCount> fromModel;
    if (resample) {
        for (auto& pResampler : fromModel) {
            pResampler = std::make_unique<Resampler>(StemModel::kSampleRate, rate);
        }
    }
    size_t written = 0;
    std::vector<float> interleaved;
    // Write planar `stems`, at most up to the original track length.
    auto writeStems = [&](const std::array<StereoBuffer, StemModel::kStemCount>& stems) -> bool {
        size_t count = stems[0][0].size();
        for (const auto& stem : stems) {
            count = std::min(count, stem[0].size());
        }
        count = std::min(count, trackFrames - written);
        if (count == 0) {
            return true;
        }
        std::array<std::vector<float>, StemModel::kStemCount> buffers;
        std::array<const float*, StemModel::kStemCount> pointers;
        for (int s = 0; s < StemModel::kStemCount; ++s) {
            buffers[s].resize(2 * count);
            for (size_t i = 0; i < count; ++i) {
                buffers[s][2 * i] = stems[s][0][i];
                buffers[s][2 * i + 1] = stems[s][1][i];
            }
            pointers[s] = buffers[s].data();
        }
        written += count;
        return writer.write(pointers, static_cast<int>(count));
    };
    // Resampled output not yet written (the resamplers of the four stems may
    // return slightly different counts per call).
    std::array<StereoBuffer, StemModel::kStemCount> pending;
    auto writePending = [&]() -> bool {
        size_t count = pending[0][0].size();
        for (const auto& stem : pending) {
            count = std::min(count, stem[0].size());
        }
        std::array<StereoBuffer, StemModel::kStemCount> block;
        for (int s = 0; s < StemModel::kStemCount; ++s) {
            for (int c = 0; c < 2; ++c) {
                block[s][c].assign(pending[s][c].begin(), pending[s][c].begin() + count);
                pending[s][c].erase(pending[s][c].begin(), pending[s][c].begin() + count);
            }
        }
        return writeStems(block);
    };

    const Sink sink = [&](const std::array<StereoBuffer, StemModel::kStemCount>& stems,
                              int frameCount) -> bool {
        if (!resample) {
            return writeStems(stems);
        }
        for (int s = 0; s < StemModel::kStemCount; ++s) {
            fromModel[s]->process(stems[s][0].data(), stems[s][1].data(), frameCount, &pending[s]);
        }
        return writePending();
    };
    if (!separate(mix, sink, progress)) {
        return false;
    }
    if (resample) {
        for (int s = 0; s < StemModel::kStemCount; ++s) {
            fromModel[s]->process(nullptr, nullptr, 0, &pending[s]);
        }
        if (!writePending()) {
            m_errorString = writer.errorString();
            return false;
        }
    }
    // Resampling may come out a few frames short: pad to the track length so
    // that cue and beat positions stay valid up to the end.
    if (written < trackFrames) {
        std::array<StereoBuffer, StemModel::kStemCount> silence;
        for (auto& stem : silence) {
            stem[0].assign(trackFrames - written, 0.0f);
            stem[1].assign(trackFrames - written, 0.0f);
        }
        writeStems(silence);
    }
    std::array<QString, StemModel::kStemCount> names;
    std::array<QString, StemModel::kStemCount> colors;
    const auto stemInfos = StemCache::stemInfos();
    for (int s = 0; s < StemModel::kStemCount; ++s) {
        names[s] = stemInfos[s].getLabel();
        colors[s] = stemInfos[s].getColor().name();
    }
    if (!writer.finish(StemFileWriter::stemManifest(names, colors))) {
        m_errorString = writer.errorString();
        return false;
    }
    kLogger.info() << "Separated" << pTrack->getLocation() << "into" << outputFileName;
    return true;
}

} // namespace stems
} // namespace mixxx

// [End of AI-generated text.]
