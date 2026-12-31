#pragma once
#include <vector>

// BPM estimation from beat positions with octave correction.

class TempoEstimator
{
public:
    // Compute BPM from beat positions (seconds).
    // Returns BPM in 78-185 range (octave-corrected), unless levelIsDecided: LevelPath
    // chose the beat level of this piece, so the BPM is that of the beats, also at 200.
    static float compute(const std::vector<float>& beats, bool levelIsDecided = false);

    // Octave-correct a BPM value into 78-185 range.
    static float octaveCorrect(float bpm);

private:
    static constexpr float kMinBpm = 78.0f;
    static constexpr float kMaxBpm = 185.0f;
    static constexpr float kFallbackBpm = 120.0f;
    static constexpr double kEdgeTrimFraction = 0.15;
    static constexpr double kIntervalMinSec = 0.2;
    static constexpr double kIntervalMaxSec = 2.0;
    static constexpr double kMedianFilterTolerance = 0.15;

    // A fitted beat interval further than this from the typical one means
    // the piece has no single tempo; the typical interval is reported then.
    static constexpr double kMaxFitDeviation = 0.02;

    // Least-squares beat interval, or 0 when it cannot be fitted.
    static double fitInterval(const std::vector<double>& beats, double interval);

    // The interval within 1 % of `interval` whose even grid most beats of the piece are
    // on, if that is a clear majority and many more than on the given one; else `interval`.
    static double commonGrid(const std::vector<double>& beats, double interval);
    static constexpr size_t kMaxGridBeats = 3000;  // the search is quadratic: not for hours of audio
};
