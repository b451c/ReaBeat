// Resampler and mel spectrogram: the numbers the network sees.
#include "check.h"
#include "signal.h"
#include "MelSpectrogram.h"
#include "Resampler.h"

#include <fstream>

static std::vector<float> resample(const std::vector<float>& input, int sampleRate, size_t block = 1 << 16)
{
    Resampler r(sampleRate);
    std::vector<float> out;
    for (size_t i = 0; i < input.size(); i += block)
        r.push(input.data() + i, std::min(block, input.size() - i), out);
    r.finish(out);
    return out;
}

// Level of the middle of the signal in dB relative to the input sine
static double levelDb(const std::vector<float>& x, double amplitude)
{
    double sum = 0.0;
    size_t n = 0;
    for (size_t i = 2000; i + 2000 < x.size(); ++i, ++n)
        sum += static_cast<double>(x[i]) * x[i];
    return 10.0 * std::log10(sum / static_cast<double>(n) / (amplitude * amplitude / 2.0) + 1e-20);
}

// v2.0.3: 0 dB. Everything above 11 kHz folded back into the mel bands.
TEST(aliasing, "Resampler: tones above 11 kHz are gone")
{
    for (int rate : {44100, 48000, 96000})
        for (double hz : {12000.0, 15000.0, 19000.0})
            CHECK(levelDb(resample(sine(hz, rate, static_cast<size_t>(rate) * 2), rate), 0.5) < -80.0);
}

TEST(passband, "Resampler: tones below 10 kHz keep level and timing")
{
    for (int rate : {8000, 16000, 32000, 44100, 48000, 96000, 192000})
        for (double hz : {440.0, 3000.0, 10000.0})
        {
            if (hz > rate * 0.45)
                continue;
            const auto out = resample(sine(hz, rate, static_cast<size_t>(rate) * 2), rate);
            const auto ideal = sine(hz, Resampler::kTargetRate, out.size());
            double worst = 0.0;
            for (size_t i = 2000; i + 2000 < out.size(); ++i)
                worst = std::max(worst, std::abs(static_cast<double>(out[i]) - ideal[i]));
            CHECK(worst < 0.001);
        }
}

TEST(outputLength, "Resampler: length is ceil(n * 22050 / rate)")
{
    for (int rate : {8000, 22050, 44100, 44101, 48000, 96000})
        for (size_t n : {size_t(1), size_t(1000), size_t(100003)})
        {
            const auto expected = static_cast<size_t>(
                (static_cast<long long>(n) * 22050 + rate - 1) / rate);
            CHECK(resample(std::vector<float>(n, 0.1f), rate).size() == expected);
            CHECK(Resampler(rate).outputLength(n) == expected);
        }
}

TEST(blocks, "Resampler: result does not depend on the block size")
{
    const auto input = sine(1234.5, 48000, 30000);
    const auto whole = resample(input, 48000, input.size());
    CHECK(resample(input, 48000, 1) == whole);
    CHECK(resample(input, 48000, 777) == whole);
}

TEST(impulse, "Resampler: a click stays at its time")
{
    std::vector<float> x(44100, 0.0f);
    x[20000] = 1.0f;
    const auto y = resample(x, 44100);
    CHECK(std::max_element(y.begin(), y.end()) - y.begin() == 10000);
}

// Reference computed by torchaudio with the settings beat_this was trained
// with (fixtures/make_mel_reference.py). Guards the /sqrt(n_fft) scale, the
// Slaney filterbank, the padding and the log.
TEST(melReference, "Mel: equals torchaudio")
{
    constexpr int kFrames = 12;
    std::vector<float> audio(441 * (kFrames - 1));
    for (size_t i = 0; i < audio.size(); ++i)
    {
        const double t = static_cast<double>(i) / 22050.0;
        audio[i] = static_cast<float>(0.4 * std::sin(2 * kPi * 80 * t)
            + 0.2 * std::sin(2 * kPi * 1000 * t * (1 + 2 * t))
            + 0.1 * std::sin(2 * kPi * 7000 * t) * std::exp(-20 * t));
    }

    std::vector<float> reference(kFrames * MelFrames::kBands);
    std::ifstream file(UNIT_TEST_DIR "/fixtures/mel_reference.f32", std::ios::binary);
    file.read(reinterpret_cast<char*>(reference.data()),
              static_cast<std::streamsize>(reference.size() * sizeof(float)));
    CHECK(file.good());

    const auto mel = MelSpectrogram().compute(audio);
    CHECK(mel.frames == kFrames);
    double worst = 0.0;
    for (size_t i = 0; i < std::min(reference.size(), mel.data.size()); ++i)
        worst = std::max(worst, std::abs(static_cast<double>(mel.data[i]) - reference[i]));
    CHECK_NEAR(worst, 0.0, 0.001);
}

// v2.0.3: Cancel was ignored until the whole spectrogram was done.
TEST(melCancel, "Mel: cancellation stops the computation")
{
    int polls = 0;
    const auto mel = MelSpectrogram().compute(std::vector<float>(441 * 5000, 0.1f),
                                              [&] { return ++polls == 2; });
    CHECK(mel.empty());
    CHECK(polls == 2);
}
