#include "Resampler.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace
{
    constexpr double kPi = 3.14159265358979323846;

    // Filter design, relative to the lower of the two Nyquist frequencies.
    // At rates above 22050 Hz: flat to ~10.06 kHz, fully down at 11.025 kHz,
    // the same transition band soxr (HQ) uses for the reference pipeline.
    constexpr double kPassEdge = 0.9125;
    constexpr double kStopEdge = 1.0;
    constexpr double kAttenuationDb = 80.0;

    // Above this many phases (odd source rates only, e.g. 44101 Hz) the
    // fractional position is rounded to the nearest tabulated phase.
    constexpr int kMaxPhases = 1024;

    double besselI0(double x)
    {
        double sum = 1.0, term = 1.0;
        const double q = x * x / 4.0;
        for (int k = 1; k < 64; ++k)
        {
            term *= q / (static_cast<double>(k) * k);
            sum += term;
            if (term < 1e-14 * sum)
                break;
        }
        return sum;
    }

    // Eight independent accumulators let every compiler vectorise this
    // without -ffast-math.
    float dot(const float* a, const float* b, int n)
    {
        float acc[8] = {};
        int i = 0;
        for (; i + 8 <= n; i += 8)
            for (int j = 0; j < 8; ++j)
                acc[j] += a[i + j] * b[i + j];
        float sum = (acc[0] + acc[4]) + (acc[1] + acc[5])
                  + (acc[2] + acc[6]) + (acc[3] + acc[7]);
        for (; i < n; ++i)
            sum += a[i] * b[i];
        return sum;
    }
}

Resampler::Resampler(int sourceRate)
{
    if (sourceRate < 1)
        sourceRate = kTargetRate;

    const int g = std::gcd(sourceRate, kTargetRate);
    up_ = kTargetRate / g;
    down_ = sourceRate / g;

    if (up_ == down_)
        return;  // already 22050 Hz: pass-through

    const double nyquist = std::min(sourceRate, kTargetRate) / 2.0;
    const double cutoff = 0.5 * (kPassEdge + kStopEdge) * nyquist / sourceRate;  // cycles per input sample
    const double transition = 2.0 * kPi * (kStopEdge - kPassEdge) * nyquist / sourceRate;
    const double beta = 0.1102 * (kAttenuationDb - 8.7);

    half_ = static_cast<int>(std::ceil((kAttenuationDb - 8.0) / (2.285 * transition) / 2.0));
    taps_ = 2 * half_ + 1;
    phases_ = static_cast<int>(std::min<long long>(up_, kMaxPhases));
    kernels_.resize(static_cast<size_t>(phases_) * taps_);

    const double i0Beta = besselI0(beta);
    const double reach = half_ + 1.0;
    std::vector<double> row(static_cast<size_t>(taps_));

    for (int p = 0; p < phases_; ++p)
    {
        const double frac = static_cast<double>(p) / phases_;
        double sum = 0.0;
        for (int k = 0; k < taps_; ++k)
        {
            const double t = (k - half_) - frac;  // tap position relative to the output instant
            const double x = 2.0 * kPi * cutoff * t;
            const double sinc = std::abs(x) < 1e-9 ? 1.0 : std::sin(x) / x;
            const double r = t / reach;
            const double w = besselI0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / i0Beta;
            row[static_cast<size_t>(k)] = sinc * w;
            sum += sinc * w;
        }
        for (int k = 0; k < taps_; ++k)
            kernels_[static_cast<size_t>(p) * taps_ + k] = static_cast<float>(row[static_cast<size_t>(k)] / sum);
    }

    // Silence before the first sample
    history_.assign(static_cast<size_t>(half_), 0.0f);
    historyStart_ = -half_;
}

size_t Resampler::outputLength(size_t inputLength) const
{
    const auto n = static_cast<long long>(inputLength);
    return static_cast<size_t>((n * up_ + down_ - 1) / down_);
}

void Resampler::emit(size_t outputLimit, std::vector<float>& output)
{
    const long long available = historyStart_ + static_cast<long long>(history_.size());

    while (produced_ < outputLimit)
    {
        const long long pos = static_cast<long long>(produced_) * down_;
        long long centre = pos / up_;
        long long phase = pos % up_;
        if (up_ > phases_)
        {
            phase = (phase * phases_ + up_ / 2) / up_;
            if (phase == phases_) { phase = 0; ++centre; }
        }
        if (centre + half_ >= available)
            break;

        const float* x = history_.data() + (centre - half_ - historyStart_);
        output.push_back(dot(x, kernels_.data() + phase * taps_, taps_));
        ++produced_;
    }

    // Drop input no later output can reach
    const long long next = static_cast<long long>(produced_) * down_ / up_ - half_;
    if (next > historyStart_)
    {
        const auto drop = std::min<long long>(next - historyStart_, static_cast<long long>(history_.size()));
        history_.erase(history_.begin(), history_.begin() + static_cast<std::ptrdiff_t>(drop));
        historyStart_ += drop;
    }
}

void Resampler::push(const float* input, size_t count, std::vector<float>& output)
{
    received_ += count;
    if (up_ == down_)
    {
        output.insert(output.end(), input, input + count);
        return;
    }
    history_.insert(history_.end(), input, input + count);
    emit(outputLength(received_), output);
}

void Resampler::finish(std::vector<float>& output)
{
    if (up_ == down_)
        return;
    history_.insert(history_.end(), static_cast<size_t>(half_) + 2, 0.0f);
    emit(outputLength(received_), output);
}
