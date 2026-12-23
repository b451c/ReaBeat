#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

// Synthetic inputs shared by the tests.

inline constexpr double kPi = 3.14159265358979323846;

inline std::vector<float> sine(double hz, int sampleRate, size_t samples, double amplitude = 0.5)
{
    std::vector<float> out(samples);
    for (size_t i = 0; i < samples; ++i)
        out[i] = static_cast<float>(amplitude * std::sin(2.0 * kPi * hz * static_cast<double>(i) / sampleRate));
    return out;
}

// count beats every `interval` seconds, the first at `start`
inline std::vector<float> steadyBeats(double start, double interval, int count)
{
    std::vector<float> out;
    for (int i = 0; i < count; ++i)
        out.push_back(static_cast<float>(start + interval * i));
    return out;
}

inline double longestGap(const std::vector<float>& beats)
{
    double gap = 0.0;
    for (size_t i = 1; i < beats.size(); ++i)
        gap = std::max(gap, static_cast<double>(beats[i]) - beats[i - 1]);
    return gap;
}

// Logits as the network produces them: about -8 everywhere, a peak of the
// given height at each (fractional) beat position. 50 frames per second.
inline std::vector<float> logitsWithPeaks(const std::vector<float>& beats, double seconds, float height = 4.0f)
{
    std::vector<float> out(static_cast<size_t>(seconds * 50.0), -8.0f);
    for (float beat : beats)
    {
        const double centre = beat * 50.0;
        for (int k = static_cast<int>(centre) - 2; k <= static_cast<int>(centre) + 3; ++k)
        {
            if (k < 0 || k >= static_cast<int>(out.size()))
                continue;
            const double value = height - 3.0 * (k - centre) * (k - centre);
            out[static_cast<size_t>(k)] = std::max(out[static_cast<size_t>(k)], static_cast<float>(value));
        }
    }
    return out;
}
