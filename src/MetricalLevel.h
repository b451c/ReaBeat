#pragma once
#include <cstddef>
#include <vector>

// Bring all beats to one metrical level.
//
// The network analyses 30 s at a time and decides anew in every chunk (at times
// also inside one) which pulse it taps: a song counted in quarter notes can turn
// to eighths for exactly one chunk, or to 3 beats in the time of 2. Such a
// stretch is not a tempo change - the pulse of its neighbours runs through it.
//
// Only beats that fit that pulse are kept. Nothing is invented here: where the
// kept beats are more than one interval apart, BeatInterpolator fills the gap.
// Half time needs no step of its own for the same reason.

class MetricalLevel
{
public:
    enum class Outcome
    {
        normalised,
        halfTime,     // every other beat was missing (LevelPath)
        otherTempo,   // the interval is no simple fraction of the usual one
        noSeam,       // 3 against 2, but nothing says that the network switched
        brokenPulse   // the pulse of the neighbours does not run through it
    };

    // A stretch where the interval is not the usual one
    struct Section
    {
        float from = 0.0f, to = 0.0f;  // seconds
        Outcome outcome = Outcome::otherTempo;
    };

    struct Result
    {
        std::vector<float> beats;      // a subset of the input
        float interval = 0.0f;         // the usual beat interval, 0 if there is none
        std::vector<Section> sections;
    };

    // beats, downbeats: neural peaks in seconds (sorted)
    // beatLogits: the network output the beats were picked from
    // settled: stretches that stay as they are, because LevelPath has found their level
    static Result normalise(const std::vector<float>& beats,
                            const std::vector<float>& downbeats,
                            const std::vector<float>& beatLogits,
                            float fps = 50.0f,
                            const std::vector<Section>& settled = {});

    // The times that lie outside the corrected sections (normalised, halfTime). Use this to find the
    // time signature: the network counts bars at the level it taps.
    static std::vector<float> outside(const std::vector<Section>& sections, const std::vector<float>& times);

    // Downbeats of the normalised sections: where most bars there do not have
    // beatsPerBar beats, count them on from the bars before the section (at the
    // start of the piece back from the bars after it).
    // In half time the first beat of a bar can be one the network did not tap: there
    // the bars always go on from those before the section (or back from those after it).
    // beats: the final beats; downbeats: a subset of the kept ones
    static std::vector<float> continueBars(const std::vector<Section>& sections,
                                           const std::vector<float>& downbeats,
                                           const std::vector<float>& beats,
                                           int beatsPerBar);

private:
    static constexpr float kOnLevel = 0.20f;       // this close to the usual interval = the usual level
    static constexpr size_t kAnchorGaps = 4;       // so many usual intervals in a row fix the pulse
    static constexpr size_t kMinFastGaps = 3;      // fewer are single extra beats: BeatConsistency
    static constexpr size_t kMinTripletGaps = 8;
    static constexpr double kSeamReach = 1.5;      // seconds
};
