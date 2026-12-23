#pragma once
#include <cstddef>
#include <functional>
#include <vector>

// Log-mel spectrogram matching Python beat-this / torchaudio
// (22050 Hz, n_fft 1024, hop 441, 128 Slaney-scale bands, magnitude,
// normalized="frame_length", log1p(1000 * x)).

struct MelFrames
{
    static constexpr int kBands = 128;

    int frames = 0;
    std::vector<float> data;  // [frames][kBands], row-major

    bool empty() const { return frames == 0; }
    const float* row(int frame) const { return data.data() + static_cast<size_t>(frame) * kBands; }
};

class MelSpectrogram
{
public:
    MelSpectrogram();

    // Compute the spectrogram of mono audio at 22050 Hz.
    // shouldCancel is polled every kCancelPollFrames frames; when it returns
    // true the result is empty (the caller re-checks its own cancel flag).
    MelFrames compute(const std::vector<float>& audio,
                      const std::function<bool()>& shouldCancel = nullptr) const;

    // Frame count for a given audio length
    static size_t getFrameCount(size_t audioLength) { return audioLength / kHopLength + 1; }

private:
    static constexpr int kSampleRate = 22050;
    static constexpr int kNfft = 1024;
    static constexpr int kHopLength = 441;
    static constexpr int kNmels = MelFrames::kBands;
    static constexpr int kFmin = 30;
    static constexpr int kFmax = 11000;
    static constexpr float kLogMultiplier = 1000.0f;
    static constexpr double kAmin = 1e-10;
    static constexpr int kCancelPollFrames = 1000;

    // Mel filterbank [n_fft/2+1][n_mels] and, per band, the range of FFT bins
    // with non-zero weight (the triangles cover a small part of the spectrum)
    std::vector<std::vector<double>> filterbank_;
    std::vector<int> firstBin_, endBin_;
    std::vector<float> window_;

    void createFilterbank();
    void createWindow();
    static float hzToMel(float hz);
    static float melToHz(float mel);
};
