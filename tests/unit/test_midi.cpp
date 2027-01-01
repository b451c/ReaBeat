// Does a MIDI part belong to the project grid or to the recording it was played along with?
#include "check.h"
#include "MidiFit.h"

#include <random>

namespace
{
using MidiFit::Belongs;
using MidiFit::Place;

// A recording that goes from 115 to 160 BPM, the project at 120
std::vector<double> recording()
{
    std::vector<double> beats;
    double t = 2.0;
    for (int i = 0; i < 64; ++i)
    {
        beats.push_back(t);
        t += 60.0 / (115 + 45 * i / 63.0);
    }
    return beats;
}

// Notes at these parts of every beat, count beats long
Belongs judge(bool played, const std::vector<double>& parts, int count, double jitter, double late = 0)
{
    const auto beats = recording();
    std::mt19937 random(5);
    std::normal_distribution<double> error(0, jitter > 0 ? jitter : 1e-9);
    std::vector<Place> grid, along;
    for (int i = 4; i < 4 + count; ++i)
        for (double part : parts)
        {
            const auto n = static_cast<size_t>(i);
            const double t = (played ? beats[n] + part * (beats[n + 1] - beats[n]) + late : 2.0 + 0.5 * (i + part)) + error(random);
            size_t k = 0;
            while (k + 2 < beats.size() && beats[k + 1] <= t)
                ++k;
            const double length = beats[k + 1] - beats[k];
            grid.push_back({t / 0.5, 0.5});
            along.push_back({static_cast<double>(k) + (t - beats[k]) / length, length});
        }
    return MidiFit::judge(grid, along);
}
}

TEST(midi_on_the_grid, "MIDI: programmed parts belong to the grid, also swung, in triplets or a little loose")
{
    for (const auto& parts : std::vector<std::vector<double>>{{0}, {0, 0.5}, {0, 0.25, 0.5, 0.75}, {0, 1 / 3.0, 2 / 3.0}, {0, 0.64}, {0.5}})
        for (double jitter : {0.0, 0.012})
            for (int count : {16, 48})
                CHECK(judge(false, parts, count, jitter) == Belongs::kGrid);
}

TEST(midi_played_along, "MIDI: parts played along with a recording belong to it, also late ones")
{
    for (const auto& parts : std::vector<std::vector<double>>{{0}, {0, 0.5}, {0, 1 / 3.0, 2 / 3.0}, {0, 0.64}, {0.5}})
        for (double late : {0.0, 0.025})
            for (int count : {12, 48})
                CHECK(judge(true, parts, count, 0.015, late) == Belongs::kRecording);
}

TEST(midi_too_little, "MIDI: a few notes, or notes anywhere, tell nothing")
{
    CHECK(judge(false, {0}, 5, 0) == Belongs::kUnknown);
    CHECK(judge(true, {0}, 5, 0) == Belongs::kUnknown);
    CHECK(MidiFit::judge({}, {}) == Belongs::kUnknown);
    std::mt19937 random(3);
    std::uniform_real_distribution<double> any(0, 60);
    int decided = 0;
    for (int run = 0; run < 200; ++run)
    {
        std::vector<Place> grid, along;
        for (int i = 0; i < 40; ++i)
        {
            grid.push_back({any(random), 0.5});
            along.push_back({any(random), 0.45});
        }
        decided += MidiFit::judge(grid, along) != Belongs::kUnknown;
    }
    CHECK(decided <= 20);
}
