#pragma once

#if REABEAT_HAS_ONNX

#include "MelSpectrogram.h"
#include <vector>
#include <functional>
#include <onnxruntime_cxx_api.h>

// ONNX model inference with chunking for beat detection (see ChunkLayout.h).

class InferenceProcessor
{
public:
    explicit InferenceProcessor(Ort::Session& session);

    // Process the full spectrogram, return {beat_logits, downbeat_logits}.
    // progressCb is called after every chunk; an exception thrown from it
    // propagates (used for cancellation).
    std::pair<std::vector<float>, std::vector<float>>
    process(const MelFrames& spectrogram,
            const std::function<void(float)>& progressCb = nullptr);

private:
    Ort::Session& session_;

    std::pair<std::vector<float>, std::vector<float>>
    runInference(std::vector<float>& chunk, int numFrames);
};

#endif // REABEAT_HAS_ONNX
