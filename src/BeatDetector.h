#pragma once

#include <vector>
#include <string>
#include <functional>
#include <memory>

#if REABEAT_HAS_ONNX
#include <onnxruntime_cxx_api.h>
#endif

// High-level beat detection API.
// Wraps: Resampler -> MelSpectrogram -> InferenceProcessor -> Postprocessor
//        -> beat/downbeat clean-up -> tempo and meter

struct DetectionResult
{
    std::vector<float> beats;
    std::vector<float> downbeats;  // every downbeat is also in beats
    float tempo = 0.0f;
    int timeSigNum = 4;
    int timeSigDenom = 4;
    float confidence = 0.0f;
    float duration = 0.0f;
    float detectionTime = 0.0f;
    std::vector<float> peaks;  // RMS waveform envelope (100 values/sec, 0-1 range)
    std::string warning;  // non-empty when the result is usable but incomplete
    std::string error;  // non-empty on failure
};

class BeatDetector
{
public:
    BeatDetector();
    ~BeatDetector();

    // Load ONNX model. Returns false on failure.
    bool loadModel(const std::string& modelPath);

    // Is model loaded and ready?
    bool isReady() const;

    // Run detection on mono audio at given sample rate.
    // progressCb: (message, fraction 0-1)
    // shouldCancel: polled throughout; when it returns true, detection
    // stops early and the result carries error == kCancelledError.
    // Never throws: every failure is reported in DetectionResult::error.
    DetectionResult detect(const std::vector<float>& audioMono,
                           int sampleRate,
                           std::function<void(const std::string&, float)> progressCb = nullptr,
                           std::function<bool()> shouldCancel = nullptr);

    // Run detection on audio file path. Same contract as detect().
    DetectionResult detectFile(const std::string& filePath,
                               std::function<void(const std::string&, float)> progressCb = nullptr,
                               std::function<bool()> shouldCancel = nullptr);

    // error string used when detection was cancelled via shouldCancel
    static constexpr const char* kCancelledError = "Cancelled";

    // The steps after inference: logits in, beats / downbeats / tempo /
    // meter / confidence out. Needs neither model nor REAPER.
    // Throws std::runtime_error when the logits yield no usable beats.
    static void analyseLogits(std::vector<float> beatLogits,
                              const std::vector<float>& downbeatLogits,
                              DetectionResult& result);

private:
    struct Callbacks
    {
        std::function<void(const std::string&, float)> progress;
        std::function<bool()> shouldCancel;

        void report(const char* message, float fraction) const
        {
            if (progress) progress(message, fraction);
        }
        void throwIfCancelled() const;
    };

    // Source audio reduced to what detection needs, block by block, so the
    // full-rate signal never has to be in memory as a whole.
    class AudioIntake;

    DetectionResult run(AudioIntake& intake, const Callbacks& callbacks);
    void readFile(const std::string& filePath, std::unique_ptr<AudioIntake>& intake,
                  std::string& warning, const Callbacks& callbacks);

    // Confidence = share of regular inter-beat intervals among the beats the
    // model really detected, scaled down by the share of interpolated beats
    static float computeConfidence(const std::vector<float>& neuralBeats, size_t finalCount);

#if REABEAT_HAS_ONNX
    std::unique_ptr<Ort::Env> env_;
    std::unique_ptr<Ort::Session> session_;
#endif
    bool modelLoaded_ = false;
};
