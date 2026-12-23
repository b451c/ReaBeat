#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

// Small helpers for inter-beat intervals, shared by the post-processing steps.

// Upper median; 0 for an empty list.
inline float medianOf(std::vector<float> v)
{
    if (v.empty())
        return 0.0f;
    const auto mid = v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2);
    std::nth_element(v.begin(), mid, v.end());
    return *mid;
}

// Differences between consecutive (sorted) positions.
inline std::vector<float> intervalsOf(const std::vector<float>& positions)
{
    std::vector<float> out;
    if (positions.size() < 2)
        return out;
    out.reserve(positions.size() - 1);
    for (size_t i = 1; i < positions.size(); ++i)
        out.push_back(positions[i] - positions[i - 1]);
    return out;
}

// Median of the intervals around index i (up to kLocalReach on each side).
// The tempo of the piece AT this point - a median over the whole file calls
// every beat of a section in another tempo an outlier.
inline constexpr size_t kLocalReach = 8;

inline float localMedian(const std::vector<float>& intervals, size_t i)
{
    const size_t from = i > kLocalReach ? i - kLocalReach : 0;
    const size_t to = std::min(intervals.size(), i + kLocalReach + 1);
    if (from >= to)
        return 0.0f;
    return medianOf({intervals.begin() + static_cast<std::ptrdiff_t>(from),
                     intervals.begin() + static_cast<std::ptrdiff_t>(to)});
}
