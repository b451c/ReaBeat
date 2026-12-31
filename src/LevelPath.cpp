#include "LevelPath.h"
#include "IntervalStats.h"

namespace
{
// A pulse: every interval is close to the one before it. Gaps [from, to), beats from..to.
struct Run
{
    size_t from, to;
    double first, last;  // the interval at both ends
    int level = 0;       // against the first run of its path: 1 = intervals twice as long
};
} // namespace

LevelPath::Result LevelPath::follow(const std::vector<float>& beats) { return run(beats, kDrift, true); }
LevelPath::Result LevelPath::fillRest(const std::vector<float>& beats) { return run(beats, 1.0, false); }

LevelPath::Result LevelPath::run(const std::vector<float>& beats, double minDrift, bool mayRemove)
{
    Result result;
    result.beats = beats;
    const auto gaps = intervalsOf(beats);

    auto medianGap = [&](size_t from, size_t to)
    {
        return static_cast<double>(medianOf({gaps.begin() + static_cast<std::ptrdiff_t>(from),
                                             gaps.begin() + static_cast<std::ptrdiff_t>(to)}));
    };
    std::vector<Run> runs;
    for (size_t i = 0; i < gaps.size();)
    {
        size_t end = i + 1;
        while (end < gaps.size() && std::abs(gaps[end] - gaps[end - 1]) <= kSmooth * gaps[end - 1])
            ++end;
        if (end - i >= kSteadyGaps)
            runs.push_back({i, end, medianGap(i, i + kSteadyGaps), medianGap(end - kSteadyGaps, end)});
        i = end;
    }

    std::vector<int> change(gaps.size(), 0);  // of the gap's run: 1 = fill, -1 = thin out
    for (size_t begin = 0; begin < runs.size();)
    {
        // The path: runs that follow each other at the same or at twice the interval
        size_t end = begin + 1;
        bool steps = false;
        for (; end < runs.size(); ++end)
        {
            const auto& before = runs[end - 1];
            auto& here = runs[end];
            const double ratio = here.first / before.last;
            const auto isNear = [&](double target) { return std::abs(ratio - target) <= kStep * target; };
            const int step = isNear(1.0) ? 0 : isNear(2.0) ? 1 : isNear(0.5) ? -1 : 2;
            const double pause = beats[here.from] - beats[before.to];
            const double longestPause = step == 0 ? kLongestBreak : kLongestBreakAtStep;
            if (step == 2 || pause > longestPause * std::max(here.first, before.last))
                break;
            here.level = before.level + step;
            steps = steps || step != 0;
        }

        const auto path = [&](auto&& visit)
        {
            for (size_t r = begin; r < end; ++r)
                for (size_t i = runs[r].from; i < runs[r].to; ++i)
                    visit(static_cast<double>(gaps[i]), runs[r].level);
        };
        double shortest = 1e9, longest = 0.0;  // of kSteadyGaps intervals: one uneven beat is no drift
        for (size_t r = begin; r < end; ++r)
            for (size_t i = runs[r].from; i + kSteadyGaps <= runs[r].to; ++i)
            {
                const double interval = std::ldexp(medianGap(i, i + kSteadyGaps), -runs[r].level);
                shortest = std::min(shortest, interval);
                longest = std::max(longest, interval);
            }

        // Without a change of level it says something about the piece only when it is most of it
        const bool wholePiece = beats[runs[end - 1].to] - beats[runs[begin].from] > kWholePiece * (beats.back() - beats.front());
        if (!steps && mayRemove && wholePiece && longest > minDrift * shortest)
        {
            result.settled.push_back({beats[runs[begin].from], beats[runs[end - 1].to],
                                      MetricalLevel::Outcome::normalised});
            result.slowest = std::max(result.slowest, static_cast<float>(longest));
        }
        else if (steps && longest > minDrift * shortest)
        {
            // The level that keeps the tempo within what people tap along to, and then
            // the one that changes least
            int best = 0;
            double bestCost = 1e18;
            for (int level = -2; level <= 2; ++level)
            {
                double cost = 0.0;
                bool possible = true;
                path([&](double gap, int own)
                {
                    const double interval = std::ldexp(gap, level - own);
                    const bool outside = interval < kFastest || interval > kSlowest;
                    cost += (own != level ? gap : 0.0) + (outside ? 4.0 * gap : 0.0);
                    possible = possible && std::abs(own - level) <= 1;
                });
                if (possible && cost < bestCost)
                {
                    best = level;
                    bestCost = cost;
                }
            }
            const bool removes = std::any_of(runs.begin() + static_cast<std::ptrdiff_t>(begin),
                                             runs.begin() + static_cast<std::ptrdiff_t>(end),
                                             [&](const Run& run) { return run.level < best; });
            if (bestCost < 1e18 && (mayRemove || !removes))
            {
                for (size_t r = begin; r < end; ++r)
                    for (size_t i = runs[r].from; i < runs[r].to; ++i)
                        change[i] = runs[r].level - best;
                result.settled.push_back({beats[runs[begin].from], beats[runs[end - 1].to],
                                          MetricalLevel::Outcome::normalised});
                result.slowest = std::max(result.slowest, static_cast<float>(std::ldexp(longest, best)));
            }
        }
        begin = end;
    }
    if (result.settled.empty())
        return result;

    // Of a thinned run every other beat stays: those that go on with the pulse around it
    std::vector<bool> keep(beats.size(), true);
    const auto isThinned = [&](size_t r) { return r < runs.size() && change[runs[r].from] < 0; };
    for (size_t r = 0; r < runs.size(); ++r)
    {
        if (!isThinned(r))
            continue;
        const size_t from = runs[r].from, to = runs[r].to;
        const double interval = 2.0 * medianGap(from, to);
        size_t before = from;
        while (before > 0 && !keep[--before]) {}
        const auto offPulse = [&](size_t a, size_t b)
        {
            const double steps = (beats[b] - beats[a]) / interval;
            return std::abs(steps - std::round(steps)) / (1.0 + steps);  // the farther away, the less it says
        };
        const auto cost = [&](size_t offset)
        {
            const size_t last = to - (to - from - offset) % 2;
            return (from > 0 ? offPulse(before, from + offset) : 0.0)
                 + (to + 1 < beats.size() && !isThinned(r + 1) ? offPulse(last, to + 1) : 0.0);
        };
        const size_t offset = cost(1) < cost(0) ? 1 : 0;
        for (size_t i = from; i <= to; ++i)
            keep[i] = (i - from) % 2 == offset;
        if (r + 1 < runs.size() && runs[r + 1].from == to && !keep[to])
        {
            keep[to] = true;  // the next run begins with it; rather a long gap than a short one
            keep[to - 1] = false;
        }
    }

    result.beats.clear();
    for (size_t i = 0; i < beats.size(); ++i)
    {
        if (keep[i])
            result.beats.push_back(beats[i]);
        if (i < gaps.size() && change[i] > 0)
            result.beats.push_back(beats[i] + 0.5f * gaps[i]);
    }
    for (size_t i = 0; i < gaps.size();)
    {
        size_t end = i + 1;
        while (end < gaps.size() && change[end] == change[i])
            ++end;
        if (change[i] != 0)
            result.sections.push_back({beats[i], beats[end], change[i] > 0 ? MetricalLevel::Outcome::halfTime
                                                                           : MetricalLevel::Outcome::normalised});
        i = end;
    }
    return result;
}
