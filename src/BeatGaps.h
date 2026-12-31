#pragma once
#include "IntervalStats.h"

// Where beats seem to be missing: the red places in the waveform.
//
// A gap is much longer than the usual interval of the piece AND than the tempo around it.
// The first alone calls the whole slow start of a piece that speeds up a row of gaps. The
// tempo is followed from interval to interval, away from a place with the usual one; it may
// drift or change, but not to twice the interval: there every other beat is missing.

struct BeatGap
{
    size_t endBeat;  // the gap is between this beat and the one before
    float usual;     // the beat interval there
};

inline std::vector<BeatGap> findBeatGaps(const std::vector<float>& beats)
{
    constexpr float kGap = 1.35f;       // so much longer than usual: a beat is missing
    constexpr float kEven = 0.15f;      // the tempo moves by less than this from beat to beat
    constexpr size_t kNewTempo = 4;     // so many even intervals are a tempo of their own,
    constexpr float kSlowest = 1.5f;    // unless they are this much longer than the ones before
    constexpr float kFastest = 1.0f / 1.5f;

    std::vector<BeatGap> found;
    const auto intervals = intervalsOf(beats);
    const auto n = static_cast<std::ptrdiff_t>(intervals.size());
    if (n < 3)
        return found;

    const auto at = [&](std::ptrdiff_t i) { return intervals[static_cast<size_t>(i)]; };
    const auto isNear = [](float a, float b) { return std::abs(a - b) <= kEven * b; };
    const auto isSteady = [&](std::ptrdiff_t i, int direction)
    {
        for (std::ptrdiff_t k = 0; k < static_cast<std::ptrdiff_t>(kNewTempo); ++k)
            if (i + k * direction < 0 || i + k * direction >= n || !isNear(at(i + k * direction), at(i)))
                return false;
        return true;
    };

    // The expected interval at each place; without a steady place it is the usual one
    const float usual = medianOf(intervals);
    std::vector<float> expected(intervals.size(), usual);
    std::ptrdiff_t start = 0;
    while (start < n && !(isNear(at(start), usual) && isSteady(start, 1)))
        ++start;
    if (start < n)
        for (const int direction : {1, -1})
        {
            std::vector<float> recent{usual};
            for (auto i = start; i >= 0 && i < n; i += direction)
            {
                const float tempo = medianOf(recent), ratio = at(i) / tempo;
                expected[static_cast<size_t>(i)] = tempo;
                if (isNear(at(i), tempo))
                {
                    recent.push_back(at(i));
                    if (recent.size() > kNewTempo)
                        recent.erase(recent.begin());
                }
                else if (ratio < kSlowest && ratio > kFastest && isSteady(i, direction))
                {
                    recent.assign(1, at(i));
                    expected[static_cast<size_t>(i)] = at(i);
                }
            }
        }

    for (std::ptrdiff_t i = 0; i < n; ++i)
    {
        const float here = expected[static_cast<size_t>(i)];
        if (at(i) > kGap * std::max(usual, here))
            found.push_back({static_cast<size_t>(i) + 1, here});
    }
    return found;
}
