#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

// How the spectrogram is cut into the pieces the network analyses. Same layout
// as upstream beat_this split_piece / aggregate_prediction: 1500-frame chunks,
// 6 border frames discarded per side, the last chunk moved left to end with the
// piece, overlaps resolved as overlap_mode="keep_first".

namespace ChunkLayout
{
inline constexpr int kChunkSize = 1500;   // 30 seconds at 50 fps
inline constexpr int kBorderSize = 6;     // 120 ms discarded per side
inline constexpr int kStep = kChunkSize - 2 * kBorderSize;

// Chunk start positions (may be negative: zero padding before the piece)
inline std::vector<int> starts(int numFrames)
{
    std::vector<int> starts;
    for (int start = -kBorderSize; start < numFrames - kBorderSize; start += kStep)
        starts.push_back(start);

    // Avoid a short last chunk: move it left to end with the piece
    if (numFrames > kStep && !starts.empty())
        starts.back() = numFrames - (kChunkSize - kBorderSize);

    return starts;
}

// Distance in frames from `frame` to the nearest place where the output of one
// chunk gives way to the next. The start and the end of the piece count too.
inline double distanceToSeam(double frame, int numFrames)
{
    double nearest = std::min(std::abs(frame), std::abs(frame - numFrames));
    for (int seam = kStep; seam < numFrames - kBorderSize; seam += kStep)
        nearest = std::min(nearest, std::abs(frame - seam));
    return nearest;
}
}
