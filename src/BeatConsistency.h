#pragma once
#include <vector>

// Remove isolated false-positive beats: beats whose intervals to BOTH
// neighbours deviate more than 25% from the local beat interval, and whose
// removal does not open a gap longer than that interval (+25%). An extra beat
// splits a regular interval in two; a run of beats at another spacing is a
// tempo change, and deleting it would leave a hole.
// "Local" is the point: compared with the median of the whole file, every
// beat of a section in another tempo looks like an outlier.

class BeatConsistency
{
public:
    static std::vector<float> removeOutliers(const std::vector<float>& beats);

private:
    static constexpr float kMaxDeviation = 0.25f;
    static constexpr float kShortestLastGap = 0.5f;
};
