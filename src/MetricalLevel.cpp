#include "MetricalLevel.h"
#include "ChunkLayout.h"
#include "IntervalStats.h"

#include <limits>
#include <numeric>

namespace
{
bool isNear(double value, double target, double tolerance)
{
    return std::abs(value - target) <= tolerance * target;
}

double logitAt(const std::vector<float>& logits, float time, float fps)
{
    if (logits.empty())
        return 0.0;
    const auto frame = static_cast<size_t>(std::max(0.0f, std::round(time * fps)));
    return logits[std::min(frame, logits.size() - 1)];
}

// The interval that covers most of the piece, every second weighted with how
// sure the network was of the beats around it.
float dominantInterval(const std::vector<float>& beats, const std::vector<double>& strength)
{
    struct Gap { float length; double weight; };
    std::vector<Gap> gaps;
    for (size_t i = 0; i + 1 < beats.size(); ++i)
    {
        const float length = beats[i + 1] - beats[i];
        if (length > 0.15f && length < 2.5f)
            gaps.push_back({length, length * std::min(strength[i], strength[i + 1])});
    }
    if (gaps.empty())
        return 0.0f;
    std::sort(gaps.begin(), gaps.end(), [](const Gap& a, const Gap& b) { return a.length < b.length; });

    std::vector<double> sum(1, 0.0);
    for (const auto& gap : gaps)
        sum.push_back(sum.back() + gap.weight);

    // Gaps within 8% of an interval: [first, last)
    auto around = [&](double interval)
    {
        const auto shorter = [](const Gap& gap, double length) { return gap.length < length; };
        const auto first = std::lower_bound(gaps.begin(), gaps.end(), interval * 0.92, shorter);
        const auto last = std::lower_bound(first, gaps.end(), interval * 1.08, shorter);
        return std::pair{static_cast<size_t>(first - gaps.begin()), static_cast<size_t>(last - gaps.begin())};
    };
    auto weight = [&](double interval)
    {
        const auto [first, last] = around(interval);
        return sum[last] - sum[first];
    };

    double best = gaps.front().length;
    for (const auto& gap : gaps)
        if (weight(gap.length) > weight(best))
            best = gap.length;

    // A close call between two octaves goes to the one that is a usual tempo
    auto usualTempo = [](double interval) { return interval >= 60.0 / 185.0 && interval <= 60.0 / 78.0; };
    if (!usualTempo(best))
        for (double other : {best * 0.5, best * 2.0})
            if (usualTempo(other) && weight(other) > 0.9 * weight(best))
            {
                best = other;
                break;
            }

    const auto [first, last] = around(best);
    return gaps[(first + last) / 2].length;
}

// Beats first..last (indices) that best follow a pulse of the given interval.
// An open end is the start or the end of the piece: the pulse may begin or end
// up to `reach` beats inside. Otherwise first and last are fixed.
// Returns an empty list when the beats do not follow the pulse: more than maxBreaks
// breaks (and one more for every 16 beats, unless maxBreaks is 0).
std::vector<size_t> followPulse(const std::vector<float>& beats, const std::vector<double>& strength,
                                const std::vector<bool>& isDownbeat, size_t first, size_t last,
                                bool openStart, bool openEnd, double reach, double interval,
                                size_t maxBreaks)
{
    constexpr double kOffPulse = 0.25;  // of a beat
    constexpr double kBreakCost = 8.0;
    constexpr double kFarthest = 4.5;   // beats
    constexpr double kNone = std::numeric_limits<double>::infinity();

    auto beatsBetween = [&](size_t i, size_t j) { return (beats[j] - beats[i]) / interval; };
    auto isBreak = [](double steps)
    {
        return std::abs(steps - std::max(1.0, std::round(steps))) > kOffPulse;
    };
    auto stepCost = [&](double steps)
    {
        // Breaks cost the same wherever they are. A gap of 1.5 beats is
        // preferred to one of 0.5: it is no extra beat.
        if (isBreak(steps))
            return kBreakCost + std::abs(steps - 1.5);
        const double whole = std::max(1.0, std::round(steps));
        const double off = (steps - whole) / 0.12;
        return off * off + (whole - 1.0);
    };
    // Decides where a break goes. Outweighs a break only when the network heard the
    // other beats much better for a long time (some 20 beats)
    auto bonus = [&](size_t i) { return 0.08 * std::min(strength[i], 10.0) + (isDownbeat[i] ? 0.1 : 0.0); };

    const size_t count = last - first + 1;
    std::vector<double> cost(count, kNone);
    std::vector<size_t> previous(count, 0);
    for (size_t j = 0; j < count; ++j)
    {
        previous[j] = j;
        const double fromStart = beatsBetween(first, first + j);
        if (j == 0 || (openStart && fromStart < reach))
            cost[j] = std::floor(fromStart) - bonus(first + j);
        for (size_t i = j; i-- > 0;)
        {
            const double steps = beatsBetween(first + i, first + j);
            if (steps > kFarthest && i + 1 < j)
                break;
            const double total = cost[i] + stepCost(steps) - bonus(first + j);
            if (total < cost[j])
            {
                cost[j] = total;
                previous[j] = i;
            }
        }
    }

    size_t end = count - 1;
    if (openEnd)
        for (size_t j = count; j-- > 0 && beatsBetween(first + j, last) < reach;)
            if (cost[j] + std::floor(beatsBetween(first + j, last)) < cost[end] + std::floor(beatsBetween(first + end, last)))
                end = j;

    std::vector<size_t> kept(1, first + end);
    size_t breaks = 0;
    for (size_t j = end; previous[j] != j; j = previous[j])
    {
        breaks += isBreak(beatsBetween(first + previous[j], first + j)) ? 1 : 0;
        kept.push_back(first + previous[j]);
    }
    std::reverse(kept.begin(), kept.end());

    if (breaks > maxBreaks + (maxBreaks > 0 ? kept.size() / 16 : 0))
        return {};
    return kept;
}

// Beats first..last where every single beat of the pulse is there, with others in
// between. Counted from beats[first], or back from beats[last] at the start of the
// piece; the fixed end has to be reached, unless that is the end of the piece.
// Returns an empty list when a beat is missing.
std::vector<size_t> completePulse(const std::vector<float>& beats, size_t first, size_t last,
                                  bool openStart, bool openEnd, double interval)
{
    constexpr double kOffPulse = 0.2;  // of a beat
    if (openStart && openEnd)
        return {};

    const auto from = openStart ? last : first, to = openStart ? first : last;
    std::vector<size_t> kept(1, from);
    while (kept.back() != to)
    {
        const size_t at = kept.back();
        size_t best = at;
        double bestOff = kOffPulse;
        for (size_t i = at; i != to;)
        {
            i = openStart ? i - 1 : i + 1;
            const double off = std::abs(std::abs(beats[i] - beats[at]) / interval - 1.0);
            if (off < bestOff)
            {
                best = i;
                bestOff = off;
            }
        }
        if (best == at)
        {
            if ((openStart || openEnd) && std::abs(beats[to] - beats[at]) < interval)
                break;
            return {};
        }
        kept.push_back(best);
    }
    if (openStart)
        std::reverse(kept.begin(), kept.end());
    return kept;
}
} // namespace

MetricalLevel::Result MetricalLevel::normalise(const std::vector<float>& beats,
                                               const std::vector<float>& downbeats,
                                               const std::vector<float>& beatLogits,
                                               float fps,
                                               const std::vector<Section>& settled)
{
    Result result;
    result.beats = beats;
    if (beats.size() < 2 * kAnchorGaps)
        return result;

    std::vector<double> strength;
    for (float beat : beats)
        strength.push_back(std::max(0.1, logitAt(beatLogits, beat, fps)));
    std::vector<bool> isDownbeat;
    for (float beat : beats)
        isDownbeat.push_back(std::binary_search(downbeats.begin(), downbeats.end(), beat));

    const auto gaps = intervalsOf(beats);
    const float usual = dominantInterval(beats, strength);
    if (usual <= 0.0f)
        return result;
    result.interval = usual;

    // Split the piece into anchors (several usual intervals in a row) and the
    // stretches between them, as ranges of gaps
    struct Range { size_t from, to; };
    std::vector<Range> anchors;
    for (size_t i = 0; i < gaps.size();)
    {
        size_t end = i;
        while (end < gaps.size() && isNear(gaps[end], usual, kOnLevel))
            ++end;
        if (end - i >= kAnchorGaps)
            anchors.push_back({i, end});
        i = std::max(end, i + 1);
    }
    if (anchors.empty())
        return result;

    std::vector<Range> stretches;
    size_t done = 0;
    for (const auto& anchor : anchors)
    {
        if (anchor.from > done)
            stretches.push_back({done, anchor.from});
        done = anchor.to;
    }
    if (done < gaps.size())
        stretches.push_back({done, gaps.size()});

    // The usual bar: downbeat intervals that lie in the anchors
    std::vector<float> bars;
    for (size_t i = 0; i + 1 < downbeats.size(); ++i)
        for (const auto& anchor : anchors)
            if (downbeats[i] >= beats[anchor.from] && downbeats[i + 1] <= beats[anchor.to])
                bars.push_back(downbeats[i + 1] - downbeats[i]);
    const float usualBar = medianOf(bars);

    std::vector<bool> keep(beats.size(), true);
    for (const auto& s : stretches)
    {
        if (std::any_of(settled.begin(), settled.end(), [&](const Section& known)
                { return beats[s.from] < known.to && beats[s.to] > known.from; }))
        {
            result.sections.push_back({beats[s.from], beats[s.to], Outcome::otherTempo});
            continue;
        }

        // The usual interval around here
        std::vector<float> around;
        for (size_t i = s.from - std::min(s.from, size_t{16}); i < std::min(gaps.size(), s.to + 16); ++i)
            if ((i < s.from || i >= s.to) && isNear(gaps[i], usual, kOnLevel))
                around.push_back(gaps[i]);
        const double interval = medianOf(around);

        // What the gaps are made of, in seconds. A gap of 1.5 beats fits both
        // double time (three eighths) and 3 beats in the time of 2.
        size_t fast = 0, triplet = 0;
        size_t tripletFrom = s.to, tripletTo = s.from;
        double fastTime = 0, tripletTime = 0, dottedTime = 0, offTime = 0;
        for (size_t i = s.from; i < s.to; ++i)
        {
            const double ratio = gaps[i] / interval;
            const bool isFast = isNear(ratio, 0.5, 0.15) || isNear(ratio, 0.25, 0.15);
            const bool isDotted = isNear(ratio, 1.5, 0.06);
            const bool isTriplet = isDotted || isNear(ratio, 2.0 / 3.0, 0.06);
            const bool isWhole = isNear(ratio, std::max(1.0, std::round(ratio)), 0.1);
            fast += isFast ? 1 : 0;
            triplet += isTriplet ? 1 : 0;
            fastTime += isFast ? gaps[i] : 0;
            dottedTime += isDotted ? gaps[i] : 0;
            tripletTime += isTriplet ? gaps[i] : 0;
            offTime += isWhole ? 0 : gaps[i];
            if (isTriplet)
            {
                tripletFrom = std::min(tripletFrom, i);
                tripletTo = i + 1;
            }
        }

        const float from = beats[s.from], to = beats[s.to];
        const bool doubleTime = fast >= kMinFastGaps && fastTime >= 0.4 * offTime
            && fastTime + dottedTime >= 0.75 * offTime;
        const bool threeToTwo = triplet >= kMinTripletGaps && tripletTime >= 0.6 * offTime;
        const auto use = [&](const std::vector<size_t>& kept)
        {
            for (size_t i = s.from; i <= s.to; ++i)
                keep[i] = false;
            for (size_t i : kept)
                keep[i] = true;
            result.sections.push_back({from, to, Outcome::normalised});
        };

        if (!doubleTime && !threeToTwo)
        {
            // The pulse goes on without a gap and there are more beats around it
            const auto complete = completePulse(beats, s.from, s.to, s.from == 0, s.to == gaps.size(), interval);
            if (complete.size() > kAnchorGaps)
            {
                use(complete);
                continue;
            }

            // The network is sure of the beats on the pulse and hardly heard the others
            const auto sure = followPulse(beats, strength, isDownbeat, s.from, s.to,
                                          s.from == 0, s.to == gaps.size(), 1.0, interval, 0);
            std::vector<double> on, off;  // both ends belong to the anchors
            for (size_t i = s.from + 1; i < s.to; ++i)
                (std::binary_search(sure.begin(), sure.end(), i) ? on : off).push_back(strength[i]);
            const auto mean = [](const std::vector<double>& v)
            {
                return std::accumulate(v.begin(), v.end(), 0.0) / static_cast<double>(v.size());
            };
            if (on.size() >= kAnchorGaps && !off.empty() && mean(off) < 0.5 * mean(on))
            {
                use(sure);
                continue;
            }
            if (offTime > 4.0 * interval)
                result.sections.push_back({from, to, Outcome::otherTempo});
            continue;
        }

        if (!doubleTime)
        {
            // 3 against 2 can be a real change of tempo. The network switches
            // where a new chunk begins, and the bars keep their length then; in
            // another tempo they do not.
            const float first = beats[tripletFrom], last = beats[tripletTo];
            const int frames = static_cast<int>(beatLogits.size());
            int seams = 0;
            for (float end : {first, last})
                seams += ChunkLayout::distanceToSeam(end * fps, frames) <= kSeamReach * fps ? 1 : 0;

            size_t barsHere = 0, usualBars = 0;
            for (size_t i = 0; i + 1 < downbeats.size() && usualBar > 0; ++i)
            {
                if (downbeats[i] < first || downbeats[i + 1] > last)
                    continue;
                const double ratio = (downbeats[i + 1] - downbeats[i]) / usualBar;
                ++barsHere;
                usualBars += isNear(ratio, 0.5, 0.06) || isNear(ratio, 1.0, 0.06) || isNear(ratio, 2.0, 0.06) ? 1 : 0;
            }
            if (seams == 0 || barsHere == 0 || usualBars * 3 < barsHere * (seams == 2 ? 1 : 2))
            {
                result.sections.push_back({from, to, Outcome::noSeam});
                continue;
            }
        }

        // The beats both levels share are 2 or 3 intervals apart with triplets
        const auto kept = followPulse(beats, strength, isDownbeat, s.from, s.to,
                                      s.from == 0, s.to == gaps.size(), doubleTime ? 1.0 : 3.0, interval, 1);
        if (kept.empty())
            result.sections.push_back({from, to, Outcome::brokenPulse});
        else
            use(kept);
    }

    result.beats.clear();
    for (size_t i = 0; i < beats.size(); ++i)
        if (keep[i])
            result.beats.push_back(beats[i]);
    return result;
}

static bool isCorrected(const MetricalLevel::Section& s)
{
    return s.outcome == MetricalLevel::Outcome::normalised || s.outcome == MetricalLevel::Outcome::halfTime;
}

std::vector<float> MetricalLevel::outside(const std::vector<Section>& sections, const std::vector<float>& times)
{
    std::vector<float> result;
    for (float time : times)
        if (std::none_of(sections.begin(), sections.end(), [time](const Section& s)
                { return isCorrected(s) && time > s.from && time < s.to; }))
            result.push_back(time);
    return result;
}

std::vector<float> MetricalLevel::continueBars(const std::vector<Section>& sections,
                                               const std::vector<float>& downbeats,
                                               const std::vector<float>& beats,
                                               int beatsPerBar)
{
    auto indexOf = [&](float time)
    {
        return std::lower_bound(beats.begin(), beats.end(), time) - beats.begin();
    };

    std::vector<float> result = downbeats;
    for (const auto& s : sections)
    {
        if (!isCorrected(s))
            continue;
        if (s.outcome == Outcome::halfTime && beatsPerBar > 0)
        {
            // The place in the bar that most of the eight bars before the section agree on; at
            // the start of the piece the bars after it. Where the network changes over it can
            // mark every beat, so of the two bars next to the section only that place counts.
            const auto first = indexOf(s.from), last = indexOf(s.to);
            const auto placeOf = [&](std::ptrdiff_t beat) { return beat % beatsPerBar; };
            const auto countVotes = [&](std::ptrdiff_t from, std::ptrdiff_t to)
            {
                std::vector<int> votes(static_cast<size_t>(beatsPerBar), 0);
                for (float d : result)
                    if (indexOf(d) >= from && indexOf(d) < to)
                        ++votes[static_cast<size_t>(placeOf(indexOf(d)))];
                return votes;
            };
            auto votes = countVotes(first - 8 * beatsPerBar, first + 1);
            const bool forward = *std::max_element(votes.begin(), votes.end()) > 0;
            if (!forward)
                votes = countVotes(last, last + 8 * beatsPerBar);
            const auto most = std::max_element(votes.begin(), votes.end());
            if (*most == 0)
                continue;
            const std::ptrdiff_t place = most - votes.begin();

            const auto reach = 2 * beatsPerBar;
            const auto from = forward ? first - reach : first, to = forward ? last : last + reach;
            std::vector<float> counted;
            for (float d : result)
                if (indexOf(d) < from || (indexOf(d) < first && placeOf(indexOf(d)) == place))
                    counted.push_back(d);
            for (auto k = first + (place - placeOf(first) + beatsPerBar) % beatsPerBar; k < last; k += beatsPerBar)
                counted.push_back(beats[static_cast<size_t>(k)]);
            for (float d : result)
                if (indexOf(d) >= to || (indexOf(d) >= last && placeOf(indexOf(d)) == place))
                    counted.push_back(d);
            result = std::move(counted);
            continue;
        }

        // The bars that touch the section, from the last downbeat before it to
        // the first one after it
        auto first = std::upper_bound(result.begin(), result.end(), s.from);
        auto last = std::lower_bound(first, result.end(), s.to);
        const bool hasBefore = first != result.begin(), hasAfter = last != result.end();
        if (!hasBefore && !hasAfter)
            continue;
        const auto barsFrom = hasBefore ? first - 1 : first;
        const auto barsTo = hasAfter ? last : last - 1;
        std::ptrdiff_t good = 0;
        for (auto d = barsFrom; d < barsTo; ++d)
            good += indexOf(*(d + 1)) - indexOf(*d) == beatsPerBar ? 1 : 0;
        if (2 * good >= barsTo - barsFrom && barsTo > barsFrom)
            continue;

        std::vector<float> counted;
        if (hasBefore)
        {
            const auto end = hasAfter ? indexOf(*last) : static_cast<std::ptrdiff_t>(beats.size());
            for (auto i = indexOf(*(first - 1)) + beatsPerBar; i < end; i += beatsPerBar)
                counted.push_back(beats[static_cast<size_t>(i)]);
        }
        else
        {
            for (auto i = indexOf(*last) - beatsPerBar; i >= 0; i -= beatsPerBar)
                counted.insert(counted.begin(), beats[static_cast<size_t>(i)]);
        }
        const auto at = result.erase(first, last);
        result.insert(at, counted.begin(), counted.end());
    }
    return result;
}
