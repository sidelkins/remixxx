// [AI-generated text: the comments in this file were written by Claude Code.]

#include "stems/stemfilewriter.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
}

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <vector>

#include "engine/engine.h"
#include "util/assert.h"
#include "util/logger.h"

#if LIBAVUTIL_VERSION_INT < AV_VERSION_INT(57, 28, 100)
#error "Stem separation requires FFmpeg 5.1 or later (AVChannelLayout API)"
#endif

namespace mixxx {
namespace stems {

namespace {

const Logger kLogger("StemFileWriter");

static_assert(StemFileWriter::kStemCount == mixxx::kMaxSupportedStems);

// Stream 0 is the main mix, streams 1..kStemCount the stems.
constexpr int kStreamCount = StemFileWriter::kStemCount + 1;

QString avErrorString(int error) {
    char buf[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(error, buf, sizeof(buf));
    return QString::fromUtf8(buf);
}

} // anonymous namespace

struct StemFileWriter::Private {
    AVFormatContext* pFormat = nullptr;
    std::array<AVCodecContext*, kStreamCount> codecs = {};
    std::array<AVStream*, kStreamCount> streams = {};
    AVFrame* pFrame = nullptr;
    AVPacket* pPacket = nullptr;
    int frameSize = 0;
    // Planar samples of each stem not yet handed to its encoder.
    std::array<std::array<std::vector<float>, 2>, StemFileWriter::kStemCount> pending;
    std::array<int64_t, kStreamCount> pts = {};
    bool headerWritten = false;
    bool finished = false;

    ~Private() {
        for (auto*& pCodec : codecs) {
            avcodec_free_context(&pCodec);
        }
        av_frame_free(&pFrame);
        av_packet_free(&pPacket);
        if (pFormat) {
            if (pFormat->pb) {
                avio_closep(&pFormat->pb);
            }
            avformat_free_context(pFormat);
        }
    }

    // Send `pFrameOrNull` (nullptr flushes) to the encoder of `stream` and
    // write all packets it returns.
    int encode(int stream, AVFrame* pFrameOrNull) {
        int ret = avcodec_send_frame(codecs[stream], pFrameOrNull);
        if (ret < 0) {
            return ret;
        }
        while (true) {
            ret = avcodec_receive_packet(codecs[stream], pPacket);
            if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
                return 0;
            }
            if (ret < 0) {
                return ret;
            }
            av_packet_rescale_ts(pPacket, codecs[stream]->time_base, streams[stream]->time_base);
            pPacket->stream_index = stream;
            ret = av_interleaved_write_frame(pFormat, pPacket); // unrefs pPacket
            if (ret < 0) {
                return ret;
            }
        }
    }

    // Encode `count` planar samples per channel from `left`/`right`.
    int encodeSamples(int stream, const float* left, const float* right, int count) {
        pFrame->nb_samples = count;
        int ret = av_frame_make_writable(pFrame);
        if (ret < 0) {
            return ret;
        }
        std::copy(left, left + count, reinterpret_cast<float*>(pFrame->data[0]));
        std::copy(right, right + count, reinterpret_cast<float*>(pFrame->data[1]));
        pFrame->pts = pts[stream];
        pts[stream] += count;
        return encode(stream, pFrame);
    }
};

StemFileWriter::StemFileWriter() = default;

StemFileWriter::~StemFileWriter() {
    if (m_d && !m_d->finished) {
        m_d.reset(); // closes the file
        QFile::remove(m_fileName);
    }
}

bool StemFileWriter::fail(const QString& what, int avError) {
    m_errorString = avError ? what + QStringLiteral(": ") + avErrorString(avError) : what;
    kLogger.warning() << m_errorString << m_fileName;
    return false;
}

bool StemFileWriter::open(const QString& fileName,
        mixxx::audio::SampleRate sampleRate,
        int bitrate) {
    VERIFY_OR_DEBUG_ASSERT(!m_d) {
        return false;
    }
    m_d = std::make_unique<Private>();
    m_fileName = fileName;
    const QByteArray fileNameUtf8 = fileName.toUtf8();

    int ret = avformat_alloc_output_context2(&m_d->pFormat, nullptr, "mp4", fileNameUtf8.constData());
    if (ret < 0 || !m_d->pFormat) {
        return fail(QStringLiteral("Failed to create MP4 container"), ret);
    }
    const AVCodec* pCodec = avcodec_find_encoder(AV_CODEC_ID_AAC);
    if (!pCodec) {
        return fail(QStringLiteral("FFmpeg has no AAC encoder"));
    }
    for (int s = 0; s < kStreamCount; ++s) {
        AVCodecContext* pCtx = avcodec_alloc_context3(pCodec);
        m_d->codecs[s] = pCtx;
        if (!pCtx) {
            return fail(QStringLiteral("Out of memory"));
        }
        pCtx->sample_fmt = AV_SAMPLE_FMT_FLTP;
        pCtx->sample_rate = static_cast<int>(sampleRate.value());
        av_channel_layout_default(&pCtx->ch_layout, 2);
        pCtx->bit_rate = bitrate;
        pCtx->time_base = AVRational{1, pCtx->sample_rate};
        if (m_d->pFormat->oformat->flags & AVFMT_GLOBALHEADER) {
            pCtx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        }
        ret = avcodec_open2(pCtx, pCodec, nullptr);
        if (ret < 0) {
            return fail(QStringLiteral("Failed to open AAC encoder"), ret);
        }
        AVStream* pStream = avformat_new_stream(m_d->pFormat, nullptr);
        if (!pStream) {
            return fail(QStringLiteral("Failed to add stream"));
        }
        ret = avcodec_parameters_from_context(pStream->codecpar, pCtx);
        if (ret < 0) {
            return fail(QStringLiteral("Failed to set stream parameters"), ret);
        }
        pStream->time_base = pCtx->time_base;
        m_d->streams[s] = pStream;
    }
    m_d->frameSize = m_d->codecs[0]->frame_size;
    VERIFY_OR_DEBUG_ASSERT(m_d->frameSize > 0) {
        return fail(QStringLiteral("AAC encoder reports no frame size"));
    }

    m_d->pFrame = av_frame_alloc();
    m_d->pPacket = av_packet_alloc();
    if (!m_d->pFrame || !m_d->pPacket) {
        return fail(QStringLiteral("Out of memory"));
    }
    m_d->pFrame->format = AV_SAMPLE_FMT_FLTP;
    m_d->pFrame->sample_rate = m_d->codecs[0]->sample_rate;
    av_channel_layout_default(&m_d->pFrame->ch_layout, 2);
    m_d->pFrame->nb_samples = m_d->frameSize;
    ret = av_frame_get_buffer(m_d->pFrame, 0);
    if (ret < 0) {
        return fail(QStringLiteral("Failed to allocate audio frame"), ret);
    }

    ret = avio_open(&m_d->pFormat->pb, fileNameUtf8.constData(), AVIO_FLAG_WRITE);
    if (ret < 0) {
        return fail(QStringLiteral("Failed to create file"), ret);
    }
    ret = avformat_write_header(m_d->pFormat, nullptr);
    if (ret < 0) {
        return fail(QStringLiteral("Failed to write MP4 header"), ret);
    }
    m_d->headerWritten = true;

    // The main mix: one silent frame (never decoded by SoundSourceSTEM).
    const std::vector<float> silence(m_d->frameSize, 0.0f);
    ret = m_d->encodeSamples(0, silence.data(), silence.data(), m_d->frameSize);
    if (ret >= 0) {
        ret = m_d->encode(0, nullptr);
    }
    if (ret < 0) {
        return fail(QStringLiteral("Failed to encode main mix"), ret);
    }
    return true;
}

bool StemFileWriter::write(const std::array<const float*, kStemCount>& stems, int frameCount) {
    VERIFY_OR_DEBUG_ASSERT(m_d && m_d->headerWritten && !m_d->finished) {
        return false;
    }
    for (int s = 0; s < kStemCount; ++s) {
        auto& left = m_d->pending[s][0];
        auto& right = m_d->pending[s][1];
        left.reserve(left.size() + frameCount);
        right.reserve(right.size() + frameCount);
        for (int i = 0; i < frameCount; ++i) {
            left.push_back(stems[s][2 * i]);
            right.push_back(stems[s][2 * i + 1]);
        }
    }
    return encodeBufferedFrames(false);
}

bool StemFileWriter::encodeBufferedFrames(bool flush) {
    for (int s = 0; s < kStemCount; ++s) {
        auto& left = m_d->pending[s][0];
        auto& right = m_d->pending[s][1];
        size_t offset = 0;
        while (left.size() - offset >= static_cast<size_t>(m_d->frameSize) ||
                (flush && left.size() > offset)) {
            const int count = static_cast<int>(std::min<size_t>(m_d->frameSize, left.size() - offset));
            const int ret = m_d->encodeSamples(s + 1, left.data() + offset, right.data() + offset, count);
            if (ret < 0) {
                return fail(QStringLiteral("Failed to encode stem"), ret);
            }
            offset += count;
        }
        left.erase(left.begin(), left.begin() + offset);
        right.erase(right.begin(), right.begin() + offset);
    }
    return true;
}

bool StemFileWriter::finish(const QByteArray& stemManifest) {
    VERIFY_OR_DEBUG_ASSERT(m_d && m_d->headerWritten && !m_d->finished) {
        return false;
    }
    if (!encodeBufferedFrames(true)) {
        return false;
    }
    for (int s = 1; s < kStreamCount; ++s) {
        const int ret = m_d->encode(s, nullptr);
        if (ret < 0) {
            return fail(QStringLiteral("Failed to flush encoder"), ret);
        }
    }
    const int ret = av_write_trailer(m_d->pFormat);
    if (ret < 0) {
        return fail(QStringLiteral("Failed to finalize MP4 file"), ret);
    }
    avio_closep(&m_d->pFormat->pb);
    if (!insertStemManifest(stemManifest)) {
        return false; // the destructor deletes the file
    }
    m_d->finished = true;
    m_d.reset();
    return true;
}

namespace {

quint32 readBigEndian32(const char* p) {
    return (static_cast<quint32>(static_cast<uchar>(p[0])) << 24) |
            (static_cast<quint32>(static_cast<uchar>(p[1])) << 16) |
            (static_cast<quint32>(static_cast<uchar>(p[2])) << 8) |
            static_cast<quint32>(static_cast<uchar>(p[3]));
}

QByteArray box(const char* type, const QByteArray& payload) {
    const quint32 size = static_cast<quint32>(8 + payload.size());
    QByteArray out;
    out.reserve(size);
    out.append(static_cast<char>(size >> 24));
    out.append(static_cast<char>(size >> 16));
    out.append(static_cast<char>(size >> 8));
    out.append(static_cast<char>(size));
    out.append(type, 4);
    out.append(payload);
    return out;
}

} // anonymous namespace

// static
QByteArray StemFileWriter::stemManifest(const std::array<QString, kStemCount>& names,
        const std::array<QString, kStemCount>& colors) {
    QJsonArray stems;
    for (int s = 0; s < kStemCount; ++s) {
        stems.append(QJsonObject{{QStringLiteral("name"), names[s]},
                {QStringLiteral("color"), colors[s]}});
    }
    // Mastering DSP disabled: the stems are not limited or compressed.
    const QJsonObject dsp{
            {QStringLiteral("compressor"), QJsonObject{{QStringLiteral("enabled"), false}}},
            {QStringLiteral("limiter"), QJsonObject{{QStringLiteral("enabled"), false}}}};
    const QJsonObject manifest{{QStringLiteral("version"), 1},
            {QStringLiteral("stems"), stems},
            {QStringLiteral("mastering_dsp"), dsp}};
    return QJsonDocument(manifest).toJson(QJsonDocument::Compact);
}

bool StemFileWriter::insertStemManifest(const QByteArray& manifest) {
    // Mixxx (StemInfoImporter) and other software only recognize a file as
    // NI stem file if it has the JSON manifest in moov/udta/stem. FFmpeg
    // cannot write custom boxes, so the moov box is rewritten here. The MP4
    // muxer writes moov after the audio data (no "faststart"), so it can be
    // replaced without moving any chunk offsets.
    QFile file(m_fileName);
    if (!file.open(QIODevice::ReadWrite)) {
        return fail(QStringLiteral("Failed to reopen the stem file"));
    }
    const qint64 fileSize = file.size();
    qint64 pos = 0;
    qint64 moovPos = -1;
    quint32 moovSize = 0;
    while (pos + 8 <= fileSize) {
        file.seek(pos);
        const QByteArray header = file.read(8);
        quint64 size = readBigEndian32(header.constData());
        if (size == 1) { // 64-bit size follows
            const QByteArray large = file.read(8);
            size = (static_cast<quint64>(readBigEndian32(large.constData())) << 32) |
                    readBigEndian32(large.constData() + 4);
        } else if (size == 0) { // box extends to the end of the file
            size = fileSize - pos;
        }
        if (size < 8) {
            return fail(QStringLiteral("Malformed MP4 file"));
        }
        if (header.mid(4, 4) == "moov") {
            moovPos = pos;
            moovSize = static_cast<quint32>(size);
        }
        pos += static_cast<qint64>(size);
    }
    if (moovPos < 0 || moovPos + moovSize != fileSize) {
        return fail(QStringLiteral("Unexpected MP4 layout: moov is not the last box"));
    }

    file.seek(moovPos + 8);
    const QByteArray moovPayload = file.read(moovSize - 8);
    const QByteArray stemBox = box("stem", manifest);
    QByteArray newPayload;
    bool hasUdta = false;
    for (int i = 0; i + 8 <= moovPayload.size();) {
        const quint32 size = readBigEndian32(moovPayload.constData() + i);
        if (size < 8 || i + static_cast<qint64>(size) > moovPayload.size()) {
            return fail(QStringLiteral("Malformed moov box"));
        }
        if (moovPayload.mid(i + 4, 4) == "udta" && !hasUdta) {
            newPayload.append(box("udta", moovPayload.mid(i + 8, size - 8) + stemBox));
            hasUdta = true;
        } else {
            newPayload.append(moovPayload.mid(i, size));
        }
        i += static_cast<int>(size);
    }
    if (!hasUdta) {
        newPayload.append(box("udta", stemBox));
    }
    const QByteArray newMoov = box("moov", newPayload);
    if (!file.resize(moovPos) || !file.seek(moovPos) ||
            file.write(newMoov) != newMoov.size()) {
        return fail(QStringLiteral("Failed to write the stem manifest"));
    }
    return true;
}

} // namespace stems
} // namespace mixxx

// [End of AI-generated text.]
