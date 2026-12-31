#include "DownbeatCleaner.h"
#include "IntervalStats.h"

static size_t nearestIndex(const std::vector<float>& sorted, float t)
{
    auto it = std::lower_bound(sorted.begin(), sorted.end(), t);
    if (it == sorted.end() || (it != sorted.begin() && t - *(it - 1) <= *it - t))
        --it;
    return static_cast<size_t>(it - sorted.begin());
}

bool DownbeatCleaner::showBars(const std::vector<float>& downbeats, const std::vector<float>& beats)
{
    if (downbeats.size() < 2 || beats.empty())
        return false;
    size_t single = 0;
    for (size_t i = 1; i < downbeats.size(); ++i)
        single += nearestIndex(beats, downbeats[i]) <= nearestIndex(beats, downbeats[i - 1]) + 1 ? 1 : 0;
    return 2 * single <= downbeats.size() - 1;
}

size_t DownbeatCleaner::spuriousLeadingCount(const std::vector<float>& downbeats,
                                             const std::vector<float>& beats,
                                             int timeSigNum)
{
    // The first downbeat anchors item alignment and the tempo map, so a wrong
    // one is worth more care than any other. Only act on a clear picture: at
    // most the first two are off, and at least 6 of the first 8 agree.
    constexpr size_t kLook = 8;
    constexpr int kAgree = 6;
    if (downbeats.size() < kLook || beats.empty() || timeSigNum < 2)
        return 0;

    std::vector<int> phase(kLook);
    std::vector<int> votes(static_cast<size_t>(timeSigNum), 0);
    for (size_t i = 0; i < kLook; ++i)
    {
        phase[i] = static_cast<int>(nearestIndex(beats, downbeats[i]) % static_cast<size_t>(timeSigNum));
        ++votes[static_cast<size_t>(phase[i])];
    }

    const auto best = std::max_element(votes.begin(), votes.end());
    if (*best < kAgree)
        return 0;

    size_t leading = 0;
    while (phase[leading] != static_cast<int>(best - votes.begin()))
        ++leading;
    return leading;
}

std::vector<float> DownbeatCleaner::snapToBeats(const std::vector<float>& downbeats,
                                                const std::vector<float>& beats)
{
    std::vector<float> result;
    result.reserve(downbeats.size());
    const auto intervals = intervalsOf(beats);

    for (float d : downbeats)
    {
        const size_t i = nearestIndex(beats, d);
        const float reach = 0.5f * localMedian(intervals, i);
        if (std::abs(beats[i] - d) > reach)
            continue;  // no beat here (e.g. it was removed as a false positive)
        if (result.empty() || beats[i] > result.back())
            result.push_back(beats[i]);
    }
    return result;
}

std::vector<float> DownbeatCleaner::countBars(const std::vector<float>& downbeats,
                                              const std::vector<float>& beats,
                                              int timeSigNum)
{
    if (downbeats.empty())
        return {};
    const auto perBar = static_cast<size_t>(timeSigNum);
    const size_t last = perBar - 1, shortest = std::max<size_t>(2, (perBar + 1) / 2);
    const size_t firstMark = nearestIndex(beats, downbeats.front()), lastMark = nearestIndex(beats, downbeats.back());

    // Best way to give every beat its place in a bar (0 = downbeat): one point for a downbeat
    // of the network on place 0, one off for one elsewhere, kIrregular off for a bar that
    // begins too early or goes on for a beat too long
    std::vector<int> points(perBar, 0);
    std::vector<std::vector<size_t>> before(lastMark + 1, std::vector<size_t>(perBar, 0));
    size_t mark = 0;
    for (size_t i = firstMark; i <= lastMark; ++i)
    {
        if (i > firstMark)
        {
            std::vector<int> next(perBar);
            for (size_t place = 0; place < perBar; ++place)
            {
                size_t from = place == 0 ? last : place - 1;
                int best = points[from];
                const auto consider = [&](size_t other)
                {
                    if (points[other] - kIrregular > best)
                    {
                        best = points[other] - kIrregular;
                        from = other;
                    }
                };
                if (place == 0)
                    for (size_t early = shortest - 1; early < last; ++early)
                        consider(early);
                if (place == last)
                    consider(last);
                next[place] = best;
                before[i][place] = from;
            }
            points = next;
        }
        if (mark < downbeats.size() && beats[i] == downbeats[mark])
        {
            for (size_t place = 0; place < perBar; ++place)
                points[place] += place == 0 ? 1 : -1;
            ++mark;
        }
    }

    std::vector<float> result;
    auto place = static_cast<size_t>(std::max_element(points.begin(), points.end()) - points.begin());
    for (size_t i = lastMark + 1; i-- > firstMark; place = before[i][place])
        if (place == 0)
            result.push_back(beats[i]);
    std::reverse(result.begin(), result.end());
    return result;
}

std::vector<float> DownbeatCleaner::clean(const std::vector<float>& rawDownbeats,
                                          const std::vector<float>& beats,
                                          float tempo,
                                          int timeSigNum,
                                          bool drifting)
{
    if (rawDownbeats.size() < 2 || beats.size() < 2)
        return rawDownbeats;

    if (drifting && timeSigNum > 1)
        return countBars(snapToBeats(rawDownbeats, beats), beats, timeSigNum);

    // Expected bar duration: e.g. 4/4 at 120 BPM = 60*4/120 = 2.0s
    const float expectedBar = tempo > 0.0f ? 60.0f * static_cast<float>(timeSigNum) / tempo : 0.0f;
    const float medianInterval = medianOf(intervalsOf(rawDownbeats));

    // Reference interval: the expected bar when the measured median is close
    // to it, the measured median otherwise
    float refInterval = medianInterval;
    if (expectedBar > 0.0f
        && std::abs(medianInterval - expectedBar) / expectedBar < kRefTolerance)
        refInterval = expectedBar;

    // Degenerate input (duplicate downbeats -> zero median)
    if (refInterval <= 0.0f || !std::isfinite(refInterval))
        return snapToBeats(rawDownbeats, beats);

    // Filter extras and fill gaps
    const size_t first = spuriousLeadingCount(rawDownbeats, beats, timeSigNum);
    std::vector<float> cleaned;
    if (first > 0)
    {
        // Count bars back from the first good downbeat over the stretch the
        // spurious ones covered
        const auto step = static_cast<size_t>(timeSigNum);
        size_t i = nearestIndex(beats, rawDownbeats[first]);
        while (i >= step && beats[i - step] >= rawDownbeats[0])
        {
            i -= step;
            cleaned.insert(cleaned.begin(), beats[i]);
        }
    }
    cleaned.push_back(rawDownbeats[first]);

    for (size_t i = first + 1; i < rawDownbeats.size(); ++i)
    {
        const float last = cleaned.back();
        const float ratio = (rawDownbeats[i] - last) / refInterval;

        if (ratio < kTooCloseRatio)
            continue;  // too close - erroneous extra

        if (ratio > kTooFarRatio)
        {
            // Too far - fill in missing downbeats
            const int nMissing = static_cast<int>(std::round(ratio)) - 1;
            for (int j = 1; j <= nMissing; ++j)
                cleaned.push_back(last + refInterval * static_cast<float>(j));
        }
        cleaned.push_back(rawDownbeats[i]);
    }

    return snapToBeats(cleaned, beats);
}
