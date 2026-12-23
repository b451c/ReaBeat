#include "MelSpectrogram.h"
#include "pocketfft_hdronly.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <numbers>

MelSpectrogram::MelSpectrogram()
{
    createFilterbank();
    createWindow();
}

float MelSpectrogram::hzToMel(float hz)
{
    // Slaney scale (matches librosa/torchaudio)
    constexpr double fMin = 0.0;
    constexpr double fSp = 200.0 / 3.0;
    double mels = (hz - fMin) / fSp;

    constexpr double minLogHz = 1000.0;
    constexpr double minLogMel = (minLogHz - fMin) / fSp;
    const double logstep = std::log(6.4) / 27.0;

    if (hz >= minLogHz)
        mels = minLogMel + std::log(hz / minLogHz) / logstep;

    return static_cast<float>(mels);
}

float MelSpectrogram::melToHz(float mel)
{
    constexpr double fMin = 0.0;
    constexpr double fSp = 200.0 / 3.0;
    double freqs = fMin + fSp * mel;

    constexpr double minLogHz = 1000.0;
    constexpr double minLogMel = (minLogHz - fMin) / fSp;
    const double logstep = std::log(6.4) / 27.0;

    if (mel >= minLogMel)
        freqs = minLogHz * std::exp(logstep * (mel - minLogMel));

    return static_cast<float>(freqs);
}

void MelSpectrogram::createWindow()
{
    window_.resize(kNfft);
    for (int i = 0; i < kNfft; ++i)
        window_[i] = 0.5f * (1.0f - std::cos(2.0f * static_cast<float>(std::numbers::pi) * i / kNfft));
}

void MelSpectrogram::createFilterbank()
{
    constexpr int nFreqs = kNfft / 2 + 1;

    double melMin = hzToMel(kFmin);
    double melMax = hzToMel(kFmax);

    // n_mels + 2 evenly spaced mel points
    std::vector<double> melPoints(kNmels + 2);
    for (int i = 0; i < kNmels + 2; ++i)
        melPoints[i] = melMin + (melMax - melMin) * i / (kNmels + 1);

    // Convert to Hz
    std::vector<double> hzPoints(kNmels + 2);
    for (int i = 0; i < kNmels + 2; ++i)
        hzPoints[i] = melToHz(static_cast<float>(melPoints[i]));

    // Frequency of each FFT bin
    std::vector<double> freqs(nFreqs);
    for (int i = 0; i < nFreqs; ++i)
        freqs[i] = static_cast<double>(i) * kSampleRate / kNfft;

    // Build triangular filterbank [nFreqs][kNmels]
    filterbank_.resize(nFreqs, std::vector<double>(kNmels, 0.0));
    for (int i = 0; i < nFreqs; ++i)
    {
        double hzI = freqs[i];
        for (int j = 0; j < kNmels; ++j)
        {
            double hzLeft = hzPoints[j];
            double hzCenter = hzPoints[j + 1];
            double hzRight = hzPoints[j + 2];

            double leftSlope = (hzCenter != hzLeft) ? (hzI - hzLeft) / (hzCenter - hzLeft) : 0.0;
            double rightSlope = (hzRight != hzCenter) ? (hzRight - hzI) / (hzRight - hzCenter) : 0.0;

            filterbank_[i][j] = std::max(0.0, std::min(leftSlope, rightSlope));
        }
    }

    firstBin_.assign(kNmels, nFreqs);
    endBin_.assign(kNmels, 0);
    for (int j = 0; j < kNmels; ++j)
        for (int i = 0; i < nFreqs; ++i)
            if (filterbank_[i][j] > 0.0)
            {
                firstBin_[j] = std::min(firstBin_[j], i);
                endBin_[j] = i + 1;
            }
}

MelFrames MelSpectrogram::compute(const std::vector<float>& audio,
                                  const std::function<bool()>& shouldCancel) const
{
    constexpr int nFreqs = kNfft / 2 + 1;
    constexpr long long pad = kNfft / 2;  // center=True

    MelFrames result;

    // Reflect padding needs pad+1 samples
    const auto size = static_cast<long long>(audio.size());
    if (size <= pad)
        return result;

    const size_t numFrames = getFrameCount(audio.size());
    result.data.resize(numFrames * kNmels);

    // PocketFFT setup
    pocketfft::shape_t shape = {static_cast<size_t>(kNfft)};
    pocketfft::stride_t strideIn = {sizeof(float)};
    pocketfft::stride_t strideOut = {sizeof(std::complex<float>)};

    std::vector<float> frame(kNfft);
    std::vector<std::complex<float>> fftOut(nFreqs);
    std::vector<double> amplitude(nFreqs);

    // beat_this uses torchaudio MelSpectrogram with normalized="frame_length",
    // which divides FFT output by sqrt(n_fft) = sqrt(1024) = 32.
    // This is REQUIRED to match the model's training pipeline.
    // Previous code omitted this, causing ~3.4 higher log-mel values and
    // model hallucinating beats everywhere (714 vs 413 on Mark Ronson).
    constexpr double kNormFactor = 1.0 / 32.0;  // 1/sqrt(1024)

    for (size_t i = 0; i < numFrames; ++i)
    {
        if (shouldCancel && i % kCancelPollFrames == 0 && shouldCancel())
            return {};

        // Frame i is centred on sample i * hop. Only the first and last few
        // frames reach outside the signal; those mirror the index
        // (pad_mode="reflect") instead of padding a copy of the whole file.
        const long long start = static_cast<long long>(i) * kHopLength - pad;
        if (start >= 0 && start + kNfft <= size)
        {
            const float* x = audio.data() + start;
            for (int j = 0; j < kNfft; ++j)
                frame[j] = x[j] * window_[j];
        }
        else
        {
            for (int j = 0; j < kNfft; ++j)
            {
                long long idx = start + j;
                if (idx < 0) idx = -idx;
                if (idx >= size) idx = 2 * (size - 1) - idx;
                frame[j] = audio[static_cast<size_t>(idx)] * window_[j];
            }
        }

        // FFT (PocketFFT r2c, unnormalized)
        pocketfft::r2c(shape, strideIn, strideOut, 0, true, frame.data(), fftOut.data(), 1.0f);

        // Amplitude spectrum (magnitude, power=1), normalized by sqrt(n_fft)
        for (int k = 0; k < nFreqs; ++k)
        {
            const double real = fftOut[k].real();
            const double imag = fftOut[k].imag();
            amplitude[k] = std::sqrt(real * real + imag * imag) * kNormFactor;
        }

        // Mel filterbank + log scaling
        float* out = result.data.data() + i * kNmels;
        for (int m = 0; m < kNmels; ++m)
        {
            double melEnergy = 0.0;
            for (int k = firstBin_[m]; k < endBin_[m]; ++k)
                melEnergy += amplitude[k] * filterbank_[k][m];
            out[m] = static_cast<float>(std::log1p(kLogMultiplier * std::max(melEnergy, kAmin)));
        }
    }

    result.frames = static_cast<int>(numFrames);
    return result;
}
