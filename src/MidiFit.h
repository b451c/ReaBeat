#pragma once
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <numbers>
#include <vector>

// Does a MIDI part belong to the grid of the project (programmed, or played to the click), or
// to a recording made without a click (played along with it)? Its notes tell: they are near
// the lines of one of the two. No REAPER in here, tested in tests/unit.
namespace MidiFit
{
    enum class Belongs { kUnknown, kGrid, kRecording };

    // A position counted in beats, and how long the beat there lasts
    struct Place { double beats, seconds; };

    // Notes this close together are one chord
    inline constexpr double kChord = 0.030;

    // How well the places are on beat lines or on equal parts of a beat (2, 3 or 4): 1 = all of
    // them are, 0 = they are anywhere. late: a delay all of them have in common (latency, the
    // attack of the recording) up to this many seconds counts as on the line.
    inline double onLines(const std::vector<Place>& places, double late)
    {
        if (places.empty())
            return 0;
        std::vector<double> lengths;
        for (const auto& p : places)
            lengths.push_back(p.seconds);
        std::nth_element(lengths.begin(), lengths.begin() + static_cast<std::ptrdiff_t>(lengths.size() / 2), lengths.end());
        const double beat = lengths[lengths.size() / 2];

        double best = 0;
        for (int parts = 1; parts <= 4; ++parts)
        {
            const double step = beat / parts;
            if (step < 0.080)
                break;  // nobody plays so exactly that it would tell anything
            std::complex<double> sum = 0;
            for (const auto& p : places)
                sum += std::polar(1.0, 2 * std::numbers::pi * parts * p.beats);
            sum /= static_cast<double>(places.size());
            const double off = std::abs(std::arg(sum)) / (2 * std::numbers::pi) * step;
            best = std::max(best, std::abs(sum) * std::cos(2 * std::numbers::pi * std::max(0.0, off - late) / step));
        }
        return best;
    }

    // The same notes, counted on the project grid and in the beats of the recording
    inline Belongs judge(const std::vector<Place>& grid, const std::vector<Place>& recording)
    {
        // Simulated parts (quarters to 16ths, triplets, swing, off-beats, sparse melodies) on the
        // real beats of 53 songs: 0.3 % wrong at most; what stays unknown is mostly a recording
        // in time with the grid, where the two hardly differ
        constexpr std::size_t kEnough = 6;
        constexpr double kClearly = 0.12;
        if (grid.size() < kEnough || recording.size() < kEnough)
            return Belongs::kUnknown;
        // The more notes, the less of this comes by chance
        const double fits = std::clamp(2.2 / std::sqrt(static_cast<double>(grid.size())), 0.2, 0.5);
        const double onGrid = onLines(grid, 0.015), onBeats = onLines(recording, 0.030);
        if (std::max(onGrid, onBeats) < fits || std::abs(onGrid - onBeats) < kClearly)
            return Belongs::kUnknown;
        return onGrid > onBeats ? Belongs::kGrid : Belongs::kRecording;
    }
}
