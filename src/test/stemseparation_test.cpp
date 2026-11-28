// [AI-generated text: the comments in this file were written by Claude Code.]

#include <gtest/gtest.h>

#include <QFileInfo>
#include <cmath>
#include <complex>
#include <numbers>
#include <random>

#include "sources/soundsourcestem.h"
#include "stems/stemfilewriter.h"
#include "stems/stemmodel.h"
#include "stems/stemseparator.h"
#include "stems/stemstft.h"
#include "test/mixxxtest.h"
#include "track/steminfoimporter.h"
#include "util/samplebuffer.h"

using namespace mixxx;
using namespace mixxx::stems;

namespace {

std::vector<float> noise(int length, unsigned seed) {
    std::mt19937 gen(seed);
    std::uniform_real_distribution<float> dist(-0.5f, 0.5f);
    std::vector<float> x(length);
    for (auto& v : x) {
        v = dist(gen);
    }
    return x;
}

/// A fake model: drums = the input, bass = half of the input, other = the
/// negated input, vocals = silence. Lets the chunking and cross-fading be
/// checked exactly.
class FakeModel : public StemModel {
  public:
    explicit FakeModel(int length)
            : m_length(length) {
    }
    Architecture architecture() const override {
        return Architecture::HTDemucs;
    }
    int segmentLength() const override {
        return m_length;
    }
    std::array<StereoBuffer, kStemCount> process(const StereoBuffer& segment) override {
        ++m_calls;
        std::array<StereoBuffer, kStemCount> out;
        for (int c = 0; c < 2; ++c) {
            out[0][c] = segment[c];
            out[1][c].resize(m_length);
            out[2][c].resize(m_length);
            out[3][c].assign(m_length, 0.0f);
            for (int i = 0; i < m_length; ++i) {
                out[1][c][i] = 0.5f * segment[c][i];
                out[2][c][i] = -segment[c][i];
            }
        }
        return out;
    }
    int m_calls = 0;

  private:
    const int m_length;
};

} // anonymous namespace

TEST(StemStftTest, MatchesDirectDft) {
    constexpr int kNfft = 16;
    constexpr int kHop = 4;
    Stft stft(kNfft, kHop);
    const auto x = noise(40, 1);
    const auto z = stft.forward(x.data(), static_cast<int>(x.size()));
    const int frames = stft.frames(static_cast<int>(x.size()));
    ASSERT_EQ(frames, 11);
    // Reference: torch.stft(center=True, pad_mode="reflect", normalized=True,
    // window=hann_window(16)) evaluated with a direct DFT.
    const int n = static_cast<int>(x.size());
    for (int t = 0; t < frames; ++t) {
        for (int f = 0; f < stft.bins(); ++f) {
            std::complex<double> sum;
            for (int i = 0; i < kNfft; ++i) {
                int j = t * kHop - kNfft / 2 + i;
                if (j < 0) {
                    j = -j;
                } else if (j >= n) {
                    j = 2 * (n - 1) - j;
                }
                const double w = 0.5 - 0.5 * std::cos(2 * std::numbers::pi * i / kNfft);
                sum += x[j] * w * std::polar(1.0, -2 * std::numbers::pi * f * i / kNfft);
            }
            sum /= std::sqrt(static_cast<double>(kNfft));
            const auto v = z[static_cast<size_t>(f) * frames + t];
            EXPECT_NEAR(v.real(), sum.real(), 1e-5) << "t=" << t << " f=" << f;
            EXPECT_NEAR(v.imag(), sum.imag(), 1e-5) << "t=" << t << " f=" << f;
        }
    }
}

TEST(StemStftTest, InverseRestoresSignal) {
    Stft stft(4096, 1024);
    const auto x = noise(30000, 2);
    const int n = static_cast<int>(x.size());
    const auto z = stft.forward(x.data(), n);
    std::vector<float> y(n);
    stft.inverse(z.data(), stft.frames(n), y.data(), n);
    for (int i = 0; i < n; ++i) {
        ASSERT_NEAR(y[i], x[i], 1e-5) << "i=" << i;
    }
}

TEST(StemSeparatorTest, CrossFadedSegmentsRestoreTheModelOutput) {
    // Segment lengths and overlaps that do not divide the track length, so
    // the centred last segment is exercised.
    for (const double overlap : {0.0, 0.1, 0.25}) {
        FakeModel model(1000);
        StemSeparator separator(&model, overlap);
        StereoBuffer mix = {noise(4321, 3), noise(4321, 4)};
        std::array<StereoBuffer, StemModel::kStemCount> collected;
        int sinkCalls = 0;
        const bool ok = separator.separate(
                mix,
                [&](const std::array<StereoBuffer, StemModel::kStemCount>& stems,
                        int frameCount) {
                    ++sinkCalls;
                    for (int s = 0; s < StemModel::kStemCount; ++s) {
                        for (int c = 0; c < 2; ++c) {
                            EXPECT_EQ(static_cast<int>(stems[s][c].size()), frameCount);
                            collected[s][c].insert(collected[s][c].end(),
                                    stems[s][c].begin(),
                                    stems[s][c].end());
                        }
                    }
                    return true;
                },
                nullptr);
        ASSERT_TRUE(ok);
        // Output is streamed in several blocks, not collected at the end.
        EXPECT_GT(sinkCalls, 1);
        for (int c = 0; c < 2; ++c) {
            ASSERT_EQ(collected[0][c].size(), mix[c].size()) << "overlap=" << overlap;
            for (size_t i = 0; i < mix[c].size(); ++i) {
                ASSERT_NEAR(collected[0][c][i], mix[c][i], 1e-5);
                ASSERT_NEAR(collected[1][c][i], 0.5f * mix[c][i], 1e-5);
                ASSERT_NEAR(collected[2][c][i], -mix[c][i], 1e-5);
                ASSERT_EQ(collected[3][c][i], 0.0f);
            }
        }
    }
}

TEST(StemSeparatorTest, ShortTrackAndCancel) {
    FakeModel model(1000);
    StemSeparator separator(&model, 0.25);
    StereoBuffer mix = {noise(10, 5), noise(10, 6)};
    size_t frames = 0;
    ASSERT_TRUE(separator.separate(
            mix,
            [&](const auto&, int frameCount) {
                frames += frameCount;
                return true;
            },
            nullptr));
    EXPECT_EQ(frames, 10u);

    StereoBuffer longMix = {noise(10000, 7), noise(10000, 8)};
    FakeModel model2(1000);
    StemSeparator separator2(&model2, 0.25);
    EXPECT_FALSE(separator2.separate(
            longMix, [](const auto&, int) { return true; }, [](double) { return false; }));
    EXPECT_EQ(model2.m_calls, 1);
}

class StemFileWriterTest : public MixxxTest {};

TEST_F(StemFileWriterTest, StemsAreSampleAlignedAfterDecoding) {
    // Each stem is a burst of a different sine. After AAC encoding and
    // decoding with SoundSourceSTEM, the bursts must start at the same frame:
    // the encoder delay must be compensated, or cues would be shifted when
    // playing generated stems.
    constexpr int kRate = 44100;
    constexpr int kFrames = 3 * kRate + 123;
    constexpr int kBurstStart = kRate + 777;
    constexpr int kBurstLength = kRate / 2;
    std::array<std::vector<float>, StemFileWriter::kStemCount> stems;
    for (int s = 0; s < StemFileWriter::kStemCount; ++s) {
        stems[s].assign(2 * kFrames, 0.0f);
        const double freq = 220.0 * (s + 1);
        for (int i = kBurstStart; i < kBurstStart + kBurstLength; ++i) {
            const auto v = static_cast<float>(
                    0.5 * std::sin(2 * std::numbers::pi * freq * (i - kBurstStart) / kRate));
            stems[s][2 * i] = v;
            stems[s][2 * i + 1] = v;
        }
    }
    const QString fileName = getTestDataDir().filePath(QStringLiteral("generated.stem.mp4"));
    {
        StemFileWriter writer;
        ASSERT_TRUE(writer.open(fileName, mixxx::audio::SampleRate(kRate)));
        // Write in uneven blocks.
        int written = 0;
        while (written < kFrames) {
            const int count = std::min(5000 + written % 777, kFrames - written);
            std::array<const float*, StemFileWriter::kStemCount> pointers;
            for (int s = 0; s < StemFileWriter::kStemCount; ++s) {
                pointers[s] = stems[s].data() + 2 * written;
            }
            ASSERT_TRUE(writer.write(pointers, count));
            written += count;
        }
        ASSERT_TRUE(writer.finish(StemFileWriter::stemManifest(
                {QStringLiteral("Drums"),
                        QStringLiteral("Bass"),
                        QStringLiteral("Other"),
                        QStringLiteral("Vocals")},
                {QStringLiteral("#009e73"),
                        QStringLiteral("#d55e00"),
                        QStringLiteral("#cc79a7"),
                        QStringLiteral("#56b4e9")})));
    }

    // Recognized as stem file by Mixxx (requires the NI manifest). Without
    // it, the file is played as plain MP4: the silent main mix stream only.
    EXPECT_EQ(SoundSource::getTypeFromFile(QFileInfo(fileName)), QStringLiteral("stem.mp4"));
    const auto stemInfos = StemInfoImporter::importStemInfos(fileName);
    ASSERT_EQ(stemInfos.size(), StemFileWriter::kStemCount);
    EXPECT_EQ(stemInfos[0].getLabel(), QStringLiteral("Drums"));
    EXPECT_EQ(stemInfos[3].getLabel(), QStringLiteral("Vocals"));
    EXPECT_EQ(stemInfos[3].getColor(), QColor(0x56, 0xb4, 0xe9));

    for (int s = 0; s < StemFileWriter::kStemCount; ++s) {
        SoundSourceSTEM source(QUrl::fromLocalFile(fileName));
        AudioSource::OpenParams params;
        params.setChannelCount(mixxx::audio::ChannelCount::stereo());
        params.setStemMask(mixxx::StemChannelSelection::fromInt(1 << s));
        ASSERT_EQ(source.open(AudioSource::OpenMode::Strict, params),
                AudioSource::OpenResult::Succeeded);
        ASSERT_EQ(source.getSignalInfo().getSampleRate(), mixxx::audio::SampleRate(kRate));
        const SINT length = source.frameIndexRange().length();
        // AAC pads the end to whole frames; no frames may be missing.
        EXPECT_GE(length, kFrames);
        EXPECT_LT(length, kFrames + 2048);

        SampleBuffer buffer(2 * length);
        const auto readable = source.readSampleFrames(WritableSampleFrames(
                source.frameIndexRange(), SampleBuffer::WritableSlice(buffer)));
        ASSERT_EQ(readable.frameIndexRange().length(), length);
        const CSAMPLE* pData = readable.readableData();

        // Lag with the highest correlation between original and decoded.
        int bestLag = 0;
        double best = -1e9;
        for (int lag = -2048; lag <= 2048; ++lag) {
            double sum = 0;
            for (int i = kBurstStart; i < kBurstStart + kBurstLength; i += 7) {
                const int j = i + lag;
                if (j >= 0 && j < length) {
                    sum += stems[s][2 * i] * pData[2 * j];
                }
            }
            if (sum > best) {
                best = sum;
                bestLag = lag;
            }
        }
        EXPECT_EQ(bestLag, 0) << "stem " << s;
        source.close();
    }
}

// [End of AI-generated text.]
