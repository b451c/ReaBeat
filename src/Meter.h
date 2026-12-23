#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

// Conversions between DETECTED beats and REAPER units.
// REAPER tempo is always quarter-note BPM. In x/8 compound meters the model
// taps dotted quarters, so one detected beat is 1.5 quarters there and a 6/8
// bar holds 2 beats. Every BPM or bar length that crosses the REAPER boundary
// must go through these helpers.
namespace Meter
{
    inline double quartersPerBeat(int denom) { return denom == 8 ? 1.5 : 1.0; }

    inline double toQuarterBpm(double beatBpm, int denom) { return beatBpm * quartersPerBeat(denom); }

    inline double quartersPerBar(int num, int denom) { return num * 4.0 / std::max(1, denom); }

    inline double medianInterval(const std::vector<float>& beats)
    {
        std::vector<double> iv;
        for (size_t i = 1; i < beats.size(); ++i)
            if (beats[i] > beats[i - 1])
                iv.push_back(static_cast<double>(beats[i]) - beats[i - 1]);
        if (iv.empty())
            return 0.0;
        std::nth_element(iv.begin(), iv.begin() + static_cast<long>(iv.size() / 2), iv.end());
        return iv[iv.size() / 2];
    }

    // The BPM shown to the user can be an octave away from the real beat rate
    // (/2, x2 or the estimator's own octave correction). Returns how many
    // displayed beats one real beat stands for: 0.25, 0.5, 1, 2 or 4. Anything
    // that is not close to an octave counts as 1 (variable tempo material).
    inline double octaveFactor(double displayedBpm, const std::vector<float>& beats)
    {
        const double med = medianInterval(beats);
        if (displayedBpm <= 0 || med <= 0)
            return 1.0;
        const double ratio = displayedBpm * med / 60.0;
        for (double o : {0.25, 0.5, 2.0, 4.0})
            if (std::abs(ratio / o - 1.0) < 0.15)
                return o;
        return 1.0;
    }
}
