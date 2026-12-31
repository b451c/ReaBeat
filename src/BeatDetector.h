#pragma once

#include <vector>
#include <string>
#include <functional>
#include <memory>

#include "SourceRange.h"

#if REABEAT_HAS_ONNX
#include <onnxruntime_cxx_api.h>
#endif

// High-level beat detection API.
// Wraps: Resampler -> MelSpectrogram -> InferenceProcessor -> Postprocessor
//        -> beat/downbeat clean-up -> tempo and meter

struct DetectionResult
{
    // In seconds from the start of the source file. Beats outside from..to are there only
    // if no downbeat is inside: up to the nearest one, which tells the place in the bar
    std::vector<float> beats;
    std::vector<float> downbeats;  // every downbeat is also in beats
    float tempo = 0.0f;
    int timeSigNum = 4;
    int timeSigDenom = 4;
    float confidence = 0.0f;
    float from = 0.0f, to = 0.0f;  // the part of the source this result is for
    float detectionTime = 0.0f;
    std::vector<float> peaks;  // RMS waveform envelope of from..to (100 values/sec, 0-1 range)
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
    // part: what the item plays. The result is for that part only.
    // Never throws: every failure is reported in DetectionResult::error.
    DetectionResult detect(const std::vector<float>& audioMono,
                           int sampleRate,
                           std::function<void(const std::string&, float)> progressCb = nullptr,
                           std::function<bool()> shouldCancel = nullptr,
                           SourceRange part = {});

    // Run detection on audio file path. Same contract as detect().
    DetectionResult detectFile(const std::string& filePath,
                               std::function<void(const std::string&, float)> progressCb = nullptr,
                               std::function<bool()> shouldCancel = nullptr,
                               SourceRange part = {});

    // What is read for a part of a file: the whole song, or of a long recording the part with
    // the music around it. The model needs to hear what comes before the first beat, and a
    // short piece alone has too few beats to tell the beat level, the bars and an exact BPM.
    static SourceRange withContext(SourceRange part, double length);

    // error string used when detection was cancelled via shouldCancel
    static constexpr const char* kCancelledError = "Cancelled";

    // The steps after inference: logits in, beats / downbeats / tempo /
    // meter / confidence out. Needs neither model nor REAPER.
    // part: as in detect(), in seconds from the first frame; empty = all of it.
    // Throws std::runtime_error when the logits yield no usable beats.
    static void analyseLogits(std::vector<float> beatLogits,
                              const std::vector<float>& downbeatLogits,
                              DetectionResult& result,
                              SourceRange part = {});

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

    DetectionResult run(AudioIntake& intake, SourceRange part, const Callbacks& callbacks);
    void readFile(const std::string& filePath, SourceRange& part, std::unique_ptr<AudioIntake>& intake,
                  std::string& warning, const Callbacks& callbacks);

    // Reduces a result to the beats of the part, with the BPM and the confidence of that part.
    // tapped: the beats the network really detected.
    static void keepPart(DetectionResult& result, const std::vector<float>& tapped,
                         SourceRange part, bool levelIsDecided);

    // Confidence = share of regular inter-beat intervals among the beats the
    // model really detected, scaled down by the share of interpolated beats
    static float computeConfidence(const std::vector<float>& neuralBeats, size_t finalCount);

#if REABEAT_HAS_ONNX
    std::unique_ptr<Ort::Env> env_;
    std::unique_ptr<Ort::Session> session_;
#endif
    bool modelLoaded_ = false;
};
