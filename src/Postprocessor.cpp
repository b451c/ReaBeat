#include "Postprocessor.h"
#include <algorithm>
#include <cmath>

Postprocessor::Postprocessor(float fps) : fps_(fps) {}

double Postprocessor::subFramePeak(const std::vector<float>& logits, int k)
{
    if (k <= 0 || k + 1 >= static_cast<int>(logits.size()))
        return k;

    const double left = logits[static_cast<size_t>(k) - 1];
    const double mid = logits[static_cast<size_t>(k)];
    const double right = logits[static_cast<size_t>(k) + 1];
    const double curvature = left - 2.0 * mid + right;
    if (!(curvature < 0.0))
        return k;

    return k + std::clamp(0.5 * (left - right) / curvature, -0.5, 0.5);
}

std::vector<double> Postprocessor::findPeaks(const std::vector<float>& logits) const
{
    const int size = static_cast<int>(logits.size());
    constexpr int half = kMaxPoolKernel / 2;

    std::vector<double> result;
    double mean = 0.0;   // running mean of the current group of adjacent peaks
    int count = 0;
    int single = 0;      // frame index while the group has one member

    auto flush = [&]()
    {
        if (count == 1)
            result.push_back(subFramePeak(logits, single));
        else if (count > 1)
            result.push_back(mean);
    };

    for (int i = 0; i < size; ++i)
    {
        const float v = logits[static_cast<size_t>(i)];
        if (!(v > 0.0f))
            continue;

        bool isMax = true;
        for (int j = std::max(0, i - half); j <= std::min(size - 1, i + half) && isMax; ++j)
            isMax = !(logits[static_cast<size_t>(j)] > v);
        if (!isMax)
            continue;

        if (count > 0 && i - mean <= kDedupWidth)
        {
            ++count;
            mean += (i - mean) / count;
        }
        else
        {
            flush();
            mean = i;
            single = i;
            count = 1;
        }
    }
    flush();

    return result;
}

PostprocessResult Postprocessor::process(std::vector<float> beatLogits,
                                         const std::vector<float>& downbeatLogits) const
{
    PostprocessResult result;

    // Two peaks closer than any beat are one attack seen twice: the stronger one stays
    std::vector<double> peaks;
    auto strength = [&](double frame) { return beatLogits[static_cast<size_t>(std::lround(frame))]; };
    for (double frame : findPeaks(beatLogits))
    {
        if (peaks.empty() || frame - peaks.back() > kClosestBeats * fps_)
            peaks.push_back(frame);
        else if (strength(frame) > strength(peaks.back()))
            peaks.back() = frame;
    }
    for (double frame : peaks)
        result.beatTimes.push_back(static_cast<float>(frame / fps_));

    // Move each downbeat to its nearest beat. The downbeat takes the beat's
    // value, so both lists stay exactly equal at shared positions.
    if (!result.beatTimes.empty())
    {
        const auto& beats = result.beatTimes;
        for (double frame : findPeaks(downbeatLogits))
        {
            const float t = static_cast<float>(frame / fps_);
            auto it = std::lower_bound(beats.begin(), beats.end(), t);
            if (it == beats.end() || (it != beats.begin() && t - *(it - 1) <= *it - t))
                --it;
            if (result.downbeatTimes.empty() || result.downbeatTimes.back() != *it)
                result.downbeatTimes.push_back(*it);
        }
    }

    result.beatLogits = std::move(beatLogits);
    return result;
}
