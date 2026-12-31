#pragma once
#include <algorithm>
#include <utility>
#include <vector>

// A part of a source file, in seconds from its start. Empty = the whole file.
struct SourceRange
{
    double from = 0.0;
    double to = 0.0;

    bool empty() const { return to <= from; }
    bool operator==(const SourceRange& other) const { return from == other.from && to == other.to; }

    // First and end index of the sorted times in this part. A beat on the edge is audible
    std::pair<size_t, size_t> inside(const std::vector<float>& times) const
    {
        constexpr double kSameTime = 0.001;
        const auto first = std::lower_bound(times.begin(), times.end(), static_cast<float>(from - kSameTime));
        const auto end = std::upper_bound(first, times.end(), static_cast<float>(to + kSameTime));
        return {static_cast<size_t>(first - times.begin()), static_cast<size_t>(end - times.begin())};
    }

    size_t count(const std::vector<float>& times) const
    {
        const auto [first, end] = inside(times);
        return end - first;
    }

    // Bars that start in this part. The downbeat an item is cut at belongs to the next bar:
    // eight bars have nine downbeats, but there are eight of them
    size_t countBars(const std::vector<float>& downbeats, const std::vector<float>& beats) const
    {
        const auto [first, end] = inside(downbeats);
        const auto [beat, beatEnd] = inside(beats);
        if (end - first < 2 || beatEnd - beat < 2)
            return end - first;
        const double interval = beats[beatEnd - 1] - beats[beatEnd - 2];
        return end - first - (to - downbeats[end - 1] < 0.5 * interval ? 1 : 0);
    }
};
