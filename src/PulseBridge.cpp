#include "PulseBridge.h"
#include "IntervalStats.h"

namespace
{
double meanStrength(const std::vector<double>& strength, size_t from, size_t to)
{
    double sum = 0;
    for (size_t i = from; i < to; ++i)
        sum += strength[i];
    return to > from ? sum / static_cast<double>(to - from) : 0.0;
}
} // namespace

void PulseBridge::apply(MetricalLevel::Result& level, const std::vector<float>& beatLogits, float fps)
{
    const auto beats = level.beats;
    const auto gaps = intervalsOf(beats);
    const double usual = level.interval;
    if (usual <= 0.0 || beatLogits.empty() || gaps.size() < 2 * kTrustedGaps)
        return;

    std::vector<double> strength;
    for (float beat : beats)
    {
        const auto frame = static_cast<size_t>(std::max(0.0f, std::round(beat * fps)));
        strength.push_back(std::max(0.0f, beatLogits[std::min(frame, beatLogits.size() - 1)]));
    }

    // Runs of usual intervals, as ranges of gaps. The usual interval may drift by 20 %
    // over the piece, but not from one gap to the next.
    struct Run { size_t from, to; };
    std::vector<Run> runs;
    for (size_t i = 0; i < gaps.size();)
    {
        size_t end = i;
        while (end < gaps.size() && std::abs(gaps[end] - usual) <= 0.2 * usual
               && (end == i || std::abs(gaps[end] - gaps[end - 1]) <= 2.0 * kOnLevel * usual))
            ++end;
        if (end - i >= kTrustedGaps)
            runs.push_back({i, end});
        i = std::max(end, i + 1);
    }

    std::vector<bool> keep(beats.size(), true);
    for (size_t r = 0; r + 1 < runs.size(); ++r)
        for (size_t next = r + 1; next < runs.size(); ++next)
        {
            const auto& before = runs[r];
            const auto& after = runs[next];

            std::vector<float> around;
            for (size_t i = before.to - std::min<size_t>(16, before.to - before.from); i < before.to; ++i)
                around.push_back(gaps[i]);
            for (size_t i = after.from; i < std::min(after.to, after.from + 16); ++i)
                around.push_back(gaps[i]);
            const double interval = medianOf(around);

            // The first and the last beat on the pulse: a run can end with an uneven gap
            size_t first = before.to, last = after.from;
            while (first > before.from + kTrustedGaps / 2 && std::abs(gaps[first - 1] - interval) > kOnLevel * interval)
                --first;
            while (last < after.to - kTrustedGaps / 2 && std::abs(gaps[last] - interval) > kOnLevel * interval)
                ++last;

            const double length = (beats[last] - beats[first]) / interval;
            if (length > kLongest)
                break;
            const double count = std::round(length);
            if (std::abs(length - count) > kOffPhase)
                continue;

            const double inside = meanStrength(strength, first + 1, last);
            const double outside = 0.5 * (meanStrength(strength, first + 1 - std::min(first + 1, kTrustedGaps), first + 1)
                                          + meanStrength(strength, last, std::min(last + kTrustedGaps, beats.size())));
            if (last > first + 1 && inside > kWeak * outside)
                break;

            size_t equal = 1, mostEqual = 1;
            for (size_t i = first + 1; i < last; ++i)
            {
                const bool same = std::abs(gaps[i] - gaps[i - 1]) <= 0.08 * gaps[i]
                    && std::abs(gaps[i] - interval) > kOnLevel * interval;
                equal = same ? equal + 1 : 1;
                mostEqual = std::max(mostEqual, equal);
            }
            if (mostEqual >= kOwnTempoGaps)
                break;

            // The nearest beat to every place on the pulse
            for (size_t i = first + 1; i < last; ++i)
                keep[i] = false;
            const double step = (beats[last] - beats[first]) / count;
            for (double n = 1; n < count; ++n)
            {
                const double place = beats[first] + n * step;
                size_t best = 0;
                double bestOff = kOffPhase * interval;
                for (size_t i = first + 1; i < last; ++i)
                    if (std::abs(beats[i] - place) < bestOff)
                    {
                        best = i;
                        bestOff = std::abs(beats[i] - place);
                    }
                if (best > 0)
                    keep[best] = true;
            }
            level.sections.push_back({beats[first], beats[last], MetricalLevel::Outcome::normalised});
            r = next - 1;
            break;
        }

    level.beats.clear();
    for (size_t i = 0; i < beats.size(); ++i)
        if (keep[i])
            level.beats.push_back(beats[i]);
    std::sort(level.sections.begin(), level.sections.end(),
              [](const auto& a, const auto& b) { return a.from < b.from; });
}
