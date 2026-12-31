#pragma once
#include <vector>

// Clean neural downbeat positions: remove erroneous extras, fill gaps, and
// make sure every downbeat sits exactly on a beat.

class DownbeatCleaner
{
public:
    // rawDownbeats: neural downbeats (sorted)
    // beats: final beat list; every returned downbeat equals one of these
    // tempo: detected BPM
    // timeSigNum: beats per bar (3, 4, etc.)
    // drifting: the tempo changes a lot, so bars are counted in beats, not measured in seconds
    static std::vector<float> clean(const std::vector<float>& rawDownbeats,
                                    const std::vector<float>& beats,
                                    float tempo,
                                    int timeSigNum,
                                    bool drifting = false);

    // False when most downbeats are only one beat apart: the network marked
    // (nearly) every beat, as it does on a bare metronome, and says nothing
    // about bars.
    static bool showBars(const std::vector<float>& downbeats, const std::vector<float>& beats);

private:
    static constexpr float kTooCloseRatio = 0.6f;   // < 60% of expected = erroneous extra
    static constexpr float kTooFarRatio = 1.35f;    // > 135% of expected = missing
    static constexpr float kRefTolerance = 0.15f;    // +/-15% tolerance for reference interval

    // Number of leading downbeats that disagree with the bar phase of the
    // downbeats after them.
    static size_t spuriousLeadingCount(const std::vector<float>& downbeats,
                                       const std::vector<float>& beats,
                                       int timeSigNum);

    // Bars of timeSigNum beats, placed where most of the given downbeats (all of them beats)
    // begin one. A shorter or longer bar needs kIrregular downbeats that speak for it.
    static std::vector<float> countBars(const std::vector<float>& downbeats,
                                        const std::vector<float>& beats,
                                        int timeSigNum);
    static constexpr int kIrregular = 4;

    // Move each downbeat onto its nearest beat; drop those without one.
    static std::vector<float> snapToBeats(const std::vector<float>& downbeats,
                                          const std::vector<float>& beats);
};
