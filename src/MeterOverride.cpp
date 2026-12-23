#include "MeterOverride.h"
#include "IntervalStats.h"

std::vector<float> MeterOverride::downbeats(const std::vector<float>& beats,
                                            const std::vector<float>& autoDownbeats,
                                            TimeSignature autoMeter,
                                            TimeSignature chosen)
{
    if (chosen == autoMeter && !autoDownbeats.empty())
        return autoDownbeats;

    std::vector<float> result;
    const int perBar = chosen.beatsPerBar();
    if (beats.empty() || perBar < 1)
        return result;

    // Which beats the detection calls a downbeat
    std::vector<bool> isAuto(beats.size(), false);
    const float reach = 0.5f * medianOf(intervalsOf(beats));
    size_t anchor = beats.size();
    for (float d : autoDownbeats)
    {
        auto it = std::lower_bound(beats.begin(), beats.end(), d);
        if (it == beats.end() || (it != beats.begin() && d - *(it - 1) <= *it - d))
            --it;
        if (std::abs(*it - d) > reach && beats.size() > 1)
            continue;
        const auto i = static_cast<size_t>(it - beats.begin());
        isAuto[i] = true;
        anchor = std::min(anchor, i);
    }
    if (anchor == beats.size())
        anchor = 0;

    // Count bars of the chosen length from the first downbeat. A single
    // missing or extra beat would shift every later bar, so re-anchor at a
    // detected downbeat - but only where the detection itself agrees with the
    // chosen bar length: the next detected downbeat follows a whole number of
    // chosen bars later. (Detected 4/4 played as 3/4 never agrees at one bar,
    // so there the plain count from the anchor stands.)
    auto nextAuto = [&](size_t i)
    {
        for (++i; i < beats.size() && !isAuto[i]; ++i) {}
        return i;
    };
    const auto step = static_cast<size_t>(perBar);

    size_t next = anchor;
    size_t last = anchor;        // index of the last downbeat written
    for (size_t i = anchor; i < beats.size(); ++i)
    {
        const bool counted = i == next;
        bool detected = false;
        if (!counted && isAuto[i])
        {
            const size_t following = nextAuto(i);
            detected = following < beats.size() && (following - i) % step == 0;
        }
        if (!counted && !detected)
            continue;

        // One extra beat in the bar: the count came out one beat early.
        // Move that downbeat instead of leaving a one-beat bar.
        if (detected && !result.empty() && i - last == 1)
        {
            if (isAuto[last])
                continue;
            result.pop_back();
        }

        result.push_back(beats[i]);
        last = i;
        next = i + step;
    }
    return result;
}
