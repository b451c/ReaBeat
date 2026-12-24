#include "BeatInterpolator.h"
#include "IntervalStats.h"
#include "Postprocessor.h"

// Beat interval to expect at intervals[i]: the one that explains the gaps around it
// best, as single beats or as beats with some missing between them. A slower section
// is not "filled" with beats that were never there, but a passage where the model
// marked only some of the beats is measured against the beat itself. (A plain local
// median is neither when marked and missing beats alternate.)
static float expectedInterval(const std::vector<float>& intervals, size_t i, float usual)
{
    const size_t from = i > kLocalReach ? i - kLocalReach : 0;
    const size_t to = std::min(intervals.size(), i + kLocalReach + 1);

    auto misfit = [&](float candidate)
    {
        float sum = 0.0f;
        for (size_t k = from; k < to; ++k)
        {
            const float beats = intervals[k] / candidate;
            const float whole = std::max(1.0f, std::round(beats));
            const float off = (beats - whole) / 0.15f;
            sum += std::min(1.0f, off * off + 0.15f * (whole - 1.0f));
        }
        return sum;
    };

    float best = usual;
    float bestMisfit = misfit(usual) - 0.5f;  // the usual one, unless another is clearly better
    for (size_t k = from; k < to; ++k)
        if (intervals[k] > 0.0f && misfit(intervals[k]) < bestMisfit)
        {
            best = intervals[k];
            bestMisfit = misfit(best);
        }

    // A whole multiple of the usual interval is no tempo of its own: the model
    // marked only every 2nd or 3rd beat all through the passage
    const float multiple = best / usual;
    const float nearest = std::round(multiple);
    return nearest >= 2.0f && std::abs(multiple - nearest) < 0.1f * nearest ? usual : best;
}

std::vector<float> BeatInterpolator::interpolate(
    const std::vector<float>& beats,
    const std::vector<float>& beatLogits,
    float fps,
    float usualInterval)
{
    if (beats.size() < 3)
        return beats;

    const auto intervals = intervalsOf(beats);
    const float globalMedian = usualInterval > 0.0f ? usualInterval : medianOf(intervals);
    if (globalMedian <= 0.0f)
        return beats;

    std::vector<float> result;
    result.reserve(beats.size() * 2);  // generous reserve
    result.push_back(beats[0]);

    for (size_t i = 1; i < beats.size(); ++i)
    {
        const float gap = intervals[i - 1];
        const float ratio = gap / expectedInterval(intervals, i - 1, globalMedian);

        if (ratio <= kGapThreshold)
        {
            // Normal gap - keep beat as-is
            result.push_back(beats[i]);
            continue;
        }

        // Gap is too large - try to fill missing beats
        int nExpected = static_cast<int>(std::round(ratio));
        bool usedLogits = false;

        // Try sub-threshold logit hints if available
        if (!beatLogits.empty() && nExpected > 1)
        {
            // Find sub-threshold peaks in the gap region
            int frameStart = static_cast<int>(beats[i - 1] * fps) + 1;
            int frameEnd = std::min(static_cast<int>(beats[i] * fps),
                                    static_cast<int>(beatLogits.size()) - 1);

            std::vector<float> hints;
            for (int f = frameStart; f <= frameEnd; ++f)
            {
                if (f >= 0 && f < static_cast<int>(beatLogits.size()))
                {
                    float logit = beatLogits[f];
                    if (logit > kSubThresholdMin && logit < kSubThresholdMax)
                    {
                        // Check if this is a local max (simple peak picking)
                        bool isPeak = true;
                        for (int k = 1; k <= 3; ++k)
                        {
                            if (f - k >= 0 && beatLogits[f - k] > logit) isPeak = false;
                            if (f + k < static_cast<int>(beatLogits.size()) && beatLogits[f + k] > logit) isPeak = false;
                        }
                        if (isPeak)
                            hints.push_back(static_cast<float>(
                                Postprocessor::subFramePeak(beatLogits, f) / fps));
                    }
                }
            }

            // Check if hints fall at approximately expected positions.
            // Each expected slot gets its NEAREST unused hint, and acceptance
            // counts DISTINCT slots - the earlier logic counted two hints
            // near one slot twice, accepted the gap, then emitted fewer
            // beats than expected, leaving an under-filled gap flagged as
            // handled (the exact 0.51x-ratio symptom this module fixes).
            if (static_cast<int>(hints.size()) >= nExpected - 1)
            {
                std::vector<int> slotHint(static_cast<size_t>(nExpected), -1);
                std::vector<bool> hintUsed(hints.size(), false);
                int hinted = 0;

                for (int e = 1; e < nExpected; ++e)
                {
                    float expectedRel = static_cast<float>(e) / static_cast<float>(nExpected);
                    int best = -1;
                    // relPos is a fraction of the whole GAP, so the tolerance
                    // (a fraction of one beat) scales with the beat count
                    float bestDist = kPositionTolerance / static_cast<float>(nExpected);
                    for (size_t h = 0; h < hints.size(); ++h)
                    {
                        if (hintUsed[h]) continue;
                        float relPos = (hints[h] - beats[i - 1]) / gap;
                        float d = std::abs(relPos - expectedRel);
                        if (d < bestDist) { bestDist = d; best = static_cast<int>(h); }
                    }
                    if (best >= 0)
                    {
                        slotHint[static_cast<size_t>(e)] = best;
                        hintUsed[static_cast<size_t>(best)] = true;
                        ++hinted;
                    }
                }

                if (hinted >= nExpected - 1)
                {
                    // Every slot has a hint - use them
                    for (int e = 1; e < nExpected; ++e)
                        result.push_back(hints[static_cast<size_t>(slotHint[static_cast<size_t>(e)])]);
                    usedLogits = true;
                }
            }
        }

        // Fallback: interpolate evenly
        if (!usedLogits && nExpected > 1)
        {
            float spacing = gap / static_cast<float>(nExpected);
            for (int j = 1; j < nExpected; ++j)
                result.push_back(beats[i - 1] + spacing * static_cast<float>(j));
        }

        result.push_back(beats[i]);
    }

    std::sort(result.begin(), result.end());
    return result;
}
