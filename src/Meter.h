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

    // Like octaveFactor, but also knows a pulse tapped 3 against 2 or 4 against 3
    // when the user entered the other one. 0 = the BPM does not fit the beats.
    inline double beatFactor(double displayedBpm, const std::vector<float>& beats)
    {
        const double med = medianInterval(beats);
        const double ratio = displayedBpm * med / 60.0;
        for (double f : {2.0 / 3, 3.0 / 4, 4.0 / 3, 3.0 / 2})
            if (std::abs(ratio / f - 1.0) < 0.03)
                return f;
        const double octave = octaveFactor(displayedBpm, beats);
        return octave != 1.0 || std::abs(ratio - 1.0) < 0.15 ? octave : 0.0;
    }

    struct Signature { int num = 0, denom = 0; };

    // The simplest signature of a bar that is `quarters` long: quarters if it is a
    // whole number of them (eighths in x/8 meters), else the first finer unit that
    // fits. 0/0 = there is none.
    inline Signature signatureFor(double quarters, int denom)
    {
        for (int d : {denom == 8 ? 8 : 4, 8, 16, 32})
        {
            const double num = quarters * d / 4.0;
            if (num > 0.5 && num < 64.5 && std::abs(num - std::round(num)) < 1e-6)
                return {static_cast<int>(std::lround(num)), d};
        }
        return {};
    }

    // beatFactor, or 0 if the item's bars have no signature at the displayed BPM.
    inline double barFactor(double displayedBpm, const std::vector<float>& beats, int num, int denom)
    {
        const double f = beatFactor(displayedBpm, beats);
        return signatureFor(quartersPerBar(num, denom) * f, denom).num > 0 ? f : 0.0;
    }

    // How a bar of num/denom counted in DETECTED beats is written at the displayed BPM.
    // factor: barFactor. The meter itself if the bar is one or more whole bars of it
    // (4/4 shown at twice the beat rate stays 4/4: a bar line at every downbeat and one
    // between), else the simplest signature of its length (6/4 at half the rate = 3/4).
    // Meter list, status texts and tempo map all have to use this one.
    inline Signature writtenSignature(int num, int denom, double factor)
    {
        if (factor <= 0 || (factor > 0.5 && std::abs(factor - std::round(factor)) < 1e-6))
            return {num, denom};
        const auto own = signatureFor(quartersPerBar(num, denom) * factor, denom);
        return own.num > 0 ? own : Signature{num, denom};
    }

    // The reverse, for a meter the user picks: num of the bar in detected beats, so that
    // it is written as picked. 4/4 picked at half the beat rate holds 8 beats.
    inline int countedNumerator(int num, int denom, double factor)
    {
        if (factor <= 0 || std::abs(factor - std::round(factor)) < 1e-6)
            return num;
        const int unit = denom == 8 && num > 3 && num % 3 == 0 ? 3 : 1;     // dotted quarters
        const double beats = num / unit / factor;
        return beats > 0.5 && std::abs(beats - std::round(beats)) < 1e-6
            ? static_cast<int>(std::lround(beats)) * unit : num;
    }
}
