#pragma once
#include "MetricalLevel.h"

// One beat level for a piece whose tempo drifts a long way.
//
// MetricalLevel compares everything with the usual interval of the piece. A piece that
// speeds up from 100 to 180 BPM has none: when the network falls to every other beat at
// 180, that is 90 and looks usual, and where it taps every beat again, that looks like
// double time. Even without any change of level its slow part can look like half time.
// So here the pulse is followed from place to place instead. Tempo moves on gradually;
// from one beat to the next only the level can change, by 2 : 1.
//
// Pieces with a steady tempo are left to MetricalLevel, also when their level changes.
// What it has to leave (the tempo drifts a little, so half of it fits no simple
// fraction of the usual one) is filled in a second pass after it.

class LevelPath
{
public:
    struct Result
    {
        std::vector<float> beats;  // the input at one level: some removed, others added half way between two
        std::vector<MetricalLevel::Section> sections;  // halfTime = filled, normalised = thinned out
        std::vector<MetricalLevel::Section> settled;   // from..to: here the level is decided
        float slowest = 0.0f;                          // the longest interval in there, 0 = nothing settled
    };

    // For pieces whose tempo drifts by more than kDrift. beats: neural peaks in seconds (sorted)
    static Result follow(const std::vector<float>& beats);

    // For any piece, after the gaps are filled: what is still in half time gets its beats.
    // Where beats would have to go instead, everything stays as it is.
    static Result fillRest(const std::vector<float>& beats);

private:
    static Result run(const std::vector<float>& beats, double minDrift, bool mayRemove);

    static constexpr double kDrift = 1.4;       // slowest : fastest interval at one level
    static constexpr size_t kSteadyGaps = 4;    // so many even intervals are a pulse
    static constexpr double kSmooth = 0.15;     // change from one interval to the next
    static constexpr double kStep = 0.2;        // how close to 1 : 1 or 2 : 1 from pulse to pulse
    static constexpr double kLongestBreak = 16.0;       // beats between two pulses that belong together
    static constexpr double kLongestBreakAtStep = 4.0;  // the same where the level changes
    static constexpr double kWholePiece = 0.75;         // share of the piece a path without steps has to cover
    static constexpr double kFastest = 60.0 / 215.0, kSlowest = 60.0 / 66.0;  // seconds
};
