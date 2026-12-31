#include "BeatConsistency.h"
#include "IntervalStats.h"

std::vector<float> BeatConsistency::removeOutliers(const std::vector<float>& beats)
{
    if (beats.size() < 5)
        return beats;

    const auto intervals = intervalsOf(beats);

    std::vector<float> kept;
    kept.reserve(beats.size());
    kept.push_back(beats.front());

    for (size_t k = 1; k + 1 < beats.size(); ++k)
    {
        const float prevGap = beats[k] - kept.back();
        const float nextGap = intervals[k];
        const float expected = localMedian(intervals, k - 1);

        const bool outlier = expected > 0.0f
            && std::abs(prevGap - expected) > kMaxDeviation * expected
            && std::abs(nextGap - expected) > kMaxDeviation * expected
            && prevGap + nextGap <= (1.0f + kMaxDeviation) * expected;
        if (!outlier)
            kept.push_back(beats[k]);
    }

    // After the last beat nothing follows that could confirm it. At the cut end of a
    // file the network can tap once more, right after a beat
    if (beats.back() - kept.back() >= kShortestLastGap * localMedian(intervals, intervals.size() - 1))
        kept.push_back(beats.back());
    return kept;
}
