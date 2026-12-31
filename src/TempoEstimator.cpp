#include "TempoEstimator.h"
#include <algorithm>
#include <numeric>
#include <cmath>

float TempoEstimator::octaveCorrect(float bpm)
{
    // Non-finite input would loop forever (inf/2 == inf) or pass NaN
    // straight through - unreachable from the internal pipeline but this
    // is a public entry point
    if (bpm <= 0.0f || !std::isfinite(bpm))
        return kFallbackBpm;

    while (bpm < kMinBpm)
        bpm *= 2.0f;
    while (bpm > kMaxBpm)
        bpm /= 2.0f;

    return bpm;
}

double TempoEstimator::fitInterval(const std::vector<double>& beats, double interval)
{
    // Split the beats into runs that stay on one steady grid and fit ONE beat
    // interval to all of them, each run with its own phase. Counting beats
    // locally tolerates tempo drift; a breakdown that comes back off the old
    // grid starts a new run instead of bending the slope of the whole piece.
    constexpr double kOffGrid = 0.15;

    double sxy = 0.0, sxx = 0.0;
    std::vector<double> x, y;

    auto closeRun = [&]()
    {
        // Centred sums: raw ones lose the digits that matter on long files
        const double n = static_cast<double>(x.size());
        const double meanX = std::accumulate(x.begin(), x.end(), 0.0) / n;
        const double meanY = std::accumulate(y.begin(), y.end(), 0.0) / n;
        for (size_t i = 0; i < x.size(); ++i)
        {
            sxy += (x[i] - meanX) * (y[i] - meanY);
            sxx += (x[i] - meanX) * (x[i] - meanX);
        }
    };

    x.push_back(0.0);
    y.push_back(beats.front());
    size_t skipped = 0;  // index of a beat left out as a possible false positive

    for (size_t i = 1; i < beats.size(); ++i)
    {
        const double steps = (beats[i] - y.back()) / interval;
        const double whole = std::round(steps);

        if (whole >= 1.0 && std::abs(steps - whole) <= kOffGrid)
        {
            x.push_back(x.back() + whole);
            y.push_back(beats[i]);
            skipped = 0;
        }
        else if (skipped == 0)
        {
            skipped = i;
        }
        else
        {
            // Two beats in a row off the grid: the grid itself moved
            closeRun();
            x.assign(1, 0.0);
            y.assign(1, beats[skipped]);
            i = skipped;
            skipped = 0;
        }
    }
    closeRun();

    return sxx > 0.0 ? sxy / sxx : 0.0;
}

double TempoEstimator::commonGrid(const std::vector<double>& beats, double interval)
{
    // Share of the beats within 30 ms of the best placed grid of this interval
    constexpr double kNear = 0.03;
    std::vector<double> phase;
    auto best = [&](double step)
    {
        phase.clear();
        for (double b : beats)
            phase.push_back(b - std::floor(b / step) * step);
        std::sort(phase.begin(), phase.end());
        const size_t n = phase.size();
        size_t most = 0;
        for (size_t i = 0, end = 0; i < n; ++i)
        {
            while (end < i + n && (end < n ? phase[end] : phase[end - n] + step) - phase[i] <= 2 * kNear)
                ++end;
            most = std::max(most, end - i);
        }
        return static_cast<double>(most) / static_cast<double>(n);
    };

    const double now = best(interval);
    if (now >= 0.8 || beats.size() > kMaxGridBeats)
        return interval;
    double found = now, result = interval;
    // One step moves the last beat by half the tolerance against the first
    const double steps = std::max(1.0, (beats.back() - beats.front()) / interval);
    const double fine = 0.5 * kNear / steps;
    for (double d = fine; d <= 0.01 * interval; d += fine)
        for (double candidate : {interval - d, interval + d})
            if (const double share = best(candidate); share > found)
            {
                found = share;
                result = candidate;
            }
    return found >= 0.6 && found >= now + 0.2 ? result : interval;
}

float TempoEstimator::compute(const std::vector<float>& beats, bool levelIsDecided)
{
    if (beats.size() < 2)
        return kFallbackBpm;

    // Trim 15% from edges (avoid intro/outro drift), unless that leaves
    // too little to work with
    const size_t n = beats.size();
    const auto trim = static_cast<size_t>(static_cast<double>(n) * kEdgeTrimFraction);
    std::vector<double> subset(beats.begin(), beats.end());
    if (n - 2 * trim >= 4)
        subset.assign(beats.begin() + static_cast<std::ptrdiff_t>(trim),
                      beats.end() - static_cast<std::ptrdiff_t>(trim));

    std::vector<double> intervals;
    intervals.reserve(subset.size());
    for (size_t i = 1; i < subset.size(); ++i)
    {
        const double dt = subset[i] - subset[i - 1];
        if (dt > kIntervalMinSec && dt < kIntervalMaxSec)
            intervals.push_back(dt);
    }
    if (intervals.empty())
        return kFallbackBpm;

    auto sorted = intervals;
    std::sort(sorted.begin(), sorted.end());
    const double median = sorted[sorted.size() / 2];

    // Typical interval: mean of everything within +/-15% of the median
    double sum = 0.0;
    int count = 0;
    for (double dt : intervals)
        if (std::abs(dt - median) < median * kMedianFilterTolerance)
        {
            sum += dt;
            ++count;
        }
    const double typical = count > 0 ? sum / count : median;

    const double fitted = fitInterval(subset, typical);
    const bool singleTempo = fitted > 0.0
        && std::abs(fitted - typical) <= kMaxFitDeviation * typical;

    // Steps of the tempo or a passage read wrongly bend the fit. If most beats of the
    // piece are on one even grid, that grid is the tempo
    const std::vector<double> all(beats.begin(), beats.end());
    const auto bpm = static_cast<float>(60.0 / commonGrid(all, singleTempo ? fitted : typical));
    return levelIsDecided ? bpm : octaveCorrect(bpm);
}
