#pragma once

#if REABEAT_HAS_ONNX

#include "MelSpectrogram.h"
#include <vector>
#include <functional>
#include <onnxruntime_cxx_api.h>

// ONNX model inference with chunking for beat detection.
// Same chunk layout as upstream beat_this split_piece / aggregate_prediction:
// 1500-frame chunks, 6 border frames discarded per side, the last chunk moved
// left to end with the piece, overlaps resolved as overlap_mode="keep_first".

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

    // Chunk start positions (may be negative: zero padding before the piece)
    static std::vector<int> chunkStarts(int numFrames);

private:
    Ort::Session& session_;

    static constexpr int kChunkSize = 1500;   // 30 seconds at 50fps
    static constexpr int kBorderSize = 6;     // 120ms discarded per side

    std::pair<std::vector<float>, std::vector<float>>
    runInference(std::vector<float>& chunk, int numFrames);
};

#endif // REABEAT_HAS_ONNX
