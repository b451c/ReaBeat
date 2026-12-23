#if REABEAT_HAS_ONNX

#include "InferenceProcessor.h"
#include <algorithm>
#include <stdexcept>

InferenceProcessor::InferenceProcessor(Ort::Session& session)
    : session_(session) {}

std::vector<int> InferenceProcessor::chunkStarts(int numFrames)
{
    std::vector<int> starts;
    constexpr int step = kChunkSize - 2 * kBorderSize;

    for (int start = -kBorderSize; start < numFrames - kBorderSize; start += step)
        starts.push_back(start);

    // Avoid a short last chunk: move it left to end with the piece
    if (numFrames > step && !starts.empty())
        starts.back() = numFrames - (kChunkSize - kBorderSize);

    return starts;
}

std::pair<std::vector<float>, std::vector<float>>
InferenceProcessor::runInference(std::vector<float>& chunk, int numFrames)
{
    std::vector<int64_t> inputShape = {1, static_cast<int64_t>(numFrames),
                                       static_cast<int64_t>(MelFrames::kBands)};

    auto memInfo = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    auto inputTensor = Ort::Value::CreateTensor<float>(
        memInfo, chunk.data(), chunk.size(), inputShape.data(), inputShape.size());

    const char* inputNames[] = {"input_spectrogram"};
    const char* outputNames[] = {"beat", "downbeat"};

    auto outputs = session_.Run(Ort::RunOptions{nullptr},
                                inputNames, &inputTensor, 1,
                                outputNames, 2);

    const float* beatData = outputs[0].GetTensorData<float>();
    const float* downbeatData = outputs[1].GetTensorData<float>();

    // Validate each output's own shape - sizing the downbeat copy by the
    // beat tensor would read out of bounds if a mismatched/corrupt model
    // returns differently-shaped outputs
    auto beatShape = outputs[0].GetTensorTypeAndShapeInfo().GetShape();
    auto downShape = outputs[1].GetTensorTypeAndShapeInfo().GetShape();
    if (beatShape.size() < 2 || downShape.size() < 2
        || beatShape[0] != 1 || downShape[0] != 1
        || beatShape[1] != numFrames || downShape[1] != numFrames)
        throw std::runtime_error("Model output shape mismatch - the model file may be corrupt or incompatible");

    return {
        std::vector<float>(beatData, beatData + numFrames),
        std::vector<float>(downbeatData, downbeatData + numFrames)
    };
}

std::pair<std::vector<float>, std::vector<float>>
InferenceProcessor::process(const MelFrames& spectrogram,
                            const std::function<void(float)>& progressCb)
{
    const int total = spectrogram.frames;
    std::vector<float> beatResult(static_cast<size_t>(total), -1000.0f);
    std::vector<float> downbeatResult(static_cast<size_t>(total), -1000.0f);

    const auto starts = chunkStarts(total);
    std::vector<float> chunk;
    int filled = 0;  // frames [0, filled) already have their final value

    for (size_t c = 0; c < starts.size(); ++c)
    {
        // Real frames, plus zero rows standing in for the discarded border
        // before the start / after the end of the piece
        const int start = starts[c];
        const int first = std::max(0, start);
        const int last = std::min(start + kChunkSize, total);
        const int leftPad = std::max(0, -start);
        const int rightPad = std::max(0, std::min(kBorderSize, start + kChunkSize - total));
        const int rows = leftPad + (last - first) + rightPad;

        chunk.assign(static_cast<size_t>(rows) * MelFrames::kBands, 0.0f);
        std::copy(spectrogram.row(first), spectrogram.row(first)
                      + static_cast<size_t>(last - first) * MelFrames::kBands,
                  chunk.begin() + static_cast<std::ptrdiff_t>(leftPad) * MelFrames::kBands);

        const auto [beat, downbeat] = runInference(chunk, rows);

        // Drop the border predictions; frames an earlier chunk already
        // covered keep their value ("keep_first")
        const int coverEnd = std::min(total, start + rows - kBorderSize);
        for (int t = std::max(filled, start + kBorderSize); t < coverEnd; ++t)
        {
            beatResult[static_cast<size_t>(t)] = beat[static_cast<size_t>(t - start)];
            downbeatResult[static_cast<size_t>(t)] = downbeat[static_cast<size_t>(t - start)];
        }
        filled = std::max(filled, coverEnd);

        if (progressCb)
            progressCb(static_cast<float>(c + 1) / static_cast<float>(starts.size()));
    }

    return {std::move(beatResult), std::move(downbeatResult)};
}

#endif // REABEAT_HAS_ONNX
