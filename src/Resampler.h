#pragma once
#include <cstddef>
#include <vector>

// Band-limited, streaming resampler from any source rate to 22050 Hz.
//
// Windowed-sinc FIR (Kaiser, ~80 dB) evaluated only at the output instants,
// with one precomputed kernel per fractional phase. The low-pass is the point:
// the model was trained on properly band-limited audio (upstream uses soxr),
// while a plain interpolator folds everything above 11 kHz back into the mel
// bands at full level (at 44.1 kHz it just keeps every second sample).
//
// Zero latency: output sample n is the signal at exactly n / 22050 seconds.
// Output length: ceil(inputLength * 22050 / sourceRate).
class Resampler
{
public:
    static constexpr int kTargetRate = 22050;

    explicit Resampler(int sourceRate);

    // Feed a block of input; appends every output sample that is ready.
    void push(const float* input, size_t count, std::vector<float>& output);

    // Flush the tail. Call once, after the last push().
    void finish(std::vector<float>& output);

    // Exact number of samples produced for a given input length.
    size_t outputLength(size_t inputLength) const;

private:
    void emit(size_t outputLimit, std::vector<float>& output);

    long long up_ = 1, down_ = 1;  // 22050 / sourceRate in lowest terms
    int half_ = 0;                 // kernel reach in input samples per side
    int taps_ = 0;                 // 2 * half_ + 1
    int phases_ = 1;
    std::vector<float> kernels_;   // [phases_][taps_], each row sums to 1

    std::vector<float> history_;   // input samples [historyStart_, received_)
    long long historyStart_ = 0;
    size_t received_ = 0;
    size_t produced_ = 0;
};
