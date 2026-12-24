#pragma once
#include <vector>

// Convert neural network logits to beat/downbeat timestamps.
// Upstream beat_this "minimal" postprocessing (max-pool 7, logit > 0, merge
// adjacent peaks, snap downbeats to beats), with beat and downbeat logits
// pooled separately, plus sub-frame peak positions: a parabola through the
// peak logit and its neighbours places the beat between the 20 ms frames.
// Unlike upstream, beats closer than 0.11 s are reduced to the stronger one.

struct PostprocessResult
{
    std::vector<float> beatTimes;
    std::vector<float> downbeatTimes;  // each one is exactly equal to some beatTimes entry
    std::vector<float> beatLogits;     // raw logits for gap-filling
};

class Postprocessor
{
public:
    explicit Postprocessor(float fps = 50.0f);

    PostprocessResult process(std::vector<float> beatLogits,
                              const std::vector<float>& downbeatLogits) const;

    // Position (in frames) of the maximum of the parabola through
    // logits[k-1..k+1]. Always within half a frame of k.
    static double subFramePeak(const std::vector<float>& logits, int k);

private:
    float fps_;

    // Local maxima within the max-pool window with logit > 0, as fractional
    // frame positions. Peaks on adjacent frames (equal logits) are merged
    // into their mean position.
    std::vector<double> findPeaks(const std::vector<float>& logits) const;

    static constexpr int kMaxPoolKernel = 7;
    static constexpr int kDedupWidth = 1;
    static constexpr double kClosestBeats = 0.11;  // seconds (550 BPM)
};
