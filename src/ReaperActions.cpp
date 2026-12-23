#include "ReaperActions.h"
#include "Meter.h"
#include "ReaperOptional.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

// ============================================================
//  Guards
// ============================================================

namespace
{

// PreventUIRefresh(-1) is always called, even on exception.
struct RefreshGuard
{
    RefreshGuard()  { PreventUIRefresh(1); }
    ~RefreshGuard() { PreventUIRefresh(-1); }
};

// Changing the tempo map makes REAPER move and time-stretch every item whose
// timebase is "beats", and slide the later tempo markers when the tempo
// envelope's timebase is "beats". A tempo map describes audio that already
// sits in the right place, so for the duration of the edit:
//  - all AUDIO items are switched to timebase "time" (MIDI follows the grid);
//  - tempo markers keep their time positions.
// Both settings are put back afterwards; that moves nothing (tested in REAPER
// 7.0 and 7.79 for item timebases -1/1/2 and both project settings).
class TimebaseGuard
{
public:
    TimebaseGuard()
    {
        const int n = CountMediaItems(nullptr);
        for (int i = 0; i < n; ++i)
        {
            auto* item = GetMediaItem(nullptr, i);
            auto* take = item ? GetActiveTake(item) : nullptr;
            if (!take || TakeIsMIDI(take))
                continue;
            const double mode = GetMediaItemInfo_Value(item, "C_BEATATTACHMODE");
            if (mode == 0.0)
                continue;
            saved_.push_back({item, mode});
            SetMediaItemInfo_Value(item, "C_BEATATTACHMODE", 0);
        }

        if (g_reaperOptional.projectconfig_var_getoffs && g_reaperOptional.projectconfig_var_addr)
        {
            int size = 0;
            const int offs = g_reaperOptional.projectconfig_var_getoffs("tempoenvtimelock", &size);
            if (offs && size == static_cast<int>(sizeof(int)))
                tempoEnvTimebase_ = static_cast<int*>(
                    g_reaperOptional.projectconfig_var_addr(nullptr, offs));
            if (tempoEnvTimebase_)
            {
                savedTempoEnvTimebase_ = *tempoEnvTimebase_;
                *tempoEnvTimebase_ = 0;
            }
        }
    }

    ~TimebaseGuard()
    {
        UpdateTimeline();
        for (const auto& s : saved_)
            SetMediaItemInfo_Value(s.item, "C_BEATATTACHMODE", s.mode);
        if (tempoEnvTimebase_)
            *tempoEnvTimebase_ = savedTempoEnvTimebase_;
        UpdateTimeline();
    }

    TimebaseGuard(const TimebaseGuard&) = delete;
    TimebaseGuard& operator=(const TimebaseGuard&) = delete;

private:
    struct Saved { MediaItem* item; double mode; };
    std::vector<Saved> saved_;
    int* tempoEnvTimebase_ = nullptr;
    int savedTempoEnvTimebase_ = 0;
};

// ============================================================
//  Project grid helpers
// ============================================================

// Two beats closer than this are one event.
constexpr double kMinBeatGap = 0.05;
// REAPER's tempo range.
constexpr double kMinBpm = 1.0;
constexpr double kMaxBpm = 960.0;

double barLineTime(int measure)
{
    return TimeMap2_beatsToTime(nullptr, 0, &measure);
}

double nearestBarLine(double pos)
{
    int m = 0;
    TimeMap2_timeToBeats(nullptr, pos, &m, nullptr, nullptr, nullptr);
    const double a = barLineTime(m), b = barLineTime(m + 1);
    return std::abs(pos - a) <= std::abs(pos - b) ? a : b;
}

// Length of the project grid beat (dotted quarter in compound meters) at a time.
double gridBeatLength(double timeline)
{
    int num = 4, denom = 4;
    double bpm = 0;
    TimeMap_GetTimeSigAtTime(nullptr, timeline, &num, &denom, &bpm);
    if (bpm <= 0)
        return 0;
    return ((denom == 8 && num % 3 == 0) ? 1.5 : 1.0) * 60.0 / bpm;
}

// Snap a project time to the nearest beat line of the REAPER grid. The lines
// come from REAPER's tempo map: inside a bar they are NOT evenly spaced once
// the bar contains tempo markers. beatLen is the spacing of the material: when
// the project runs an octave slower, half or quarter beats are grid lines too.
double snapToGrid(double timeline, double beatLen)
{
    int measure = 0, num = 4, denom = 4;
    const double beat = TimeMap2_timeToBeats(nullptr, timeline, &measure, &num, nullptr, &denom);

    // In compound meters the grid lines worth snapping to are the dotted quarters
    double step = (denom == 8 && num % 3 == 0) ? 3.0 : 1.0;
    double gridLen = gridBeatLength(timeline);
    for (int i = 0; i < 2 && beatLen > 0 && gridLen > beatLen * 1.5; ++i)
    {
        step *= 0.5;
        gridLen *= 0.5;
    }
    const double nextBar = barLineTime(measure + 1);
    const double lower = std::floor(beat / step) * step;

    const double a = TimeMap2_beatsToTime(nullptr, lower, &measure);
    // A partial measure ends before its nominal length: never go past the bar line
    const double b = (lower + step >= num)
        ? nextBar
        : std::min(nextBar, TimeMap2_beatsToTime(nullptr, lower + step, &measure));
    return std::abs(timeline - a) <= std::abs(timeline - b) ? a : b;
}

// Delete tempo markers with from <= time < to (1 ms tolerance). A marker exactly
// at the end belongs to whatever follows.
void clearTempoMarkers(double from, double to)
{
    for (int i = CountTempoTimeSigMarkers(nullptr) - 1; i >= 0; --i)
    {
        double t = 0;
        if (GetTempoTimeSigMarker(nullptr, i, &t, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr)
            && t >= from - 0.001 && t < to - 0.001)
            DeleteTempoTimeSigMarker(nullptr, i);
    }
}

void addTempoMarker(double t, double bpm, int num = 0, int denom = 0)
{
    SetTempoTimeSigMarker(nullptr, -1, t, -1, -1, std::clamp(bpm, kMinBpm, kMaxBpm),
                          num, denom, false);
}

int findTempoMarkerAt(double t)
{
    for (int i = CountTempoTimeSigMarkers(nullptr) - 1; i >= 0; --i)
    {
        double mt = 0;
        if (GetTempoTimeSigMarker(nullptr, i, &mt, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr)
            && std::abs(mt - t) < 1e-6)
            return i;
    }
    return -1;
}

// REAPER moves a marker that carries a time signature to the nearest bar line.
// When the wanted position is almost on one, use the bar line and let the first
// interval absorb the difference - the alternative is a bar of a few ms.
// REAPER < 7.19 needs a lead-in bar (see placeSignatureMarker), which cannot be
// shorter than one beat at the maximum tempo.
double snapAnchorToBar(double t)
{
    const double bar = nearestBarLine(t);
    double tol = 0.020;
    if (!g_reaperOptional.GetSetTempoTimeSigMarkerFlag && bar <= 0.0)
        tol = 60.0 / kMaxBpm + 0.001;
    return std::abs(bar - t) <= tol ? bar : t;
}

// Insert a tempo + time signature marker EXACTLY at t (which starts a new bar).
void placeSignatureMarker(double t, double bpm, int num, int denom)
{
    if (std::abs(nearestBarLine(t) - t) < 1e-5)
    {
        // The bar line may lie just before the range that was cleared
        SetTempoTimeSigMarker(nullptr, findTempoMarkerAt(t), t, -1, -1,
                              std::clamp(bpm, kMinBpm, kMaxBpm), num, denom, false);
        return;
    }

    if (auto* flagFn = g_reaperOptional.GetSetTempoTimeSigMarkerFlag)
    {
        // Without a signature the marker stays where it is put. Then allow a
        // partial measure before it (&4) and add the signature.
        addTempoMarker(t, bpm);
        const int idx = findTempoMarkerAt(t);
        if (idx >= 0)
        {
            flagFn(nullptr, idx, 1 | 4, true);
            SetTempoTimeSigMarker(nullptr, idx, t, -1, -1, std::clamp(bpm, kMinBpm, kMaxBpm),
                                  num, denom, false);
            return;
        }
    }

    // REAPER < 7.19: make a bar line fall on t by adjusting the bar before it
    int measure = 0;
    TimeMap2_timeToBeats(nullptr, t, &measure, nullptr, nullptr, nullptr);
    double start = barLineTime(measure);
    if (t - start < 60.0 / kMaxBpm && measure > 0)
        start = barLineTime(measure - 1);

    // A tempo marker between the bar line and t: only re-time the rest of the bar
    int last = -1;
    double lastTime = 0;
    for (int i = 0; i < CountTempoTimeSigMarkers(nullptr); ++i)
    {
        double mt = 0;
        if (GetTempoTimeSigMarker(nullptr, i, &mt, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr)
            && mt > start + 1e-6 && mt < t - 1e-6)
        {
            last = i;
            lastTime = mt;
        }
    }
    if (last >= 0)
    {
        const double restQn = TimeMap2_timeToQN(nullptr, barLineTime(measure + 1))
                            - TimeMap2_timeToQN(nullptr, lastTime);
        SetTempoTimeSigMarker(nullptr, last, lastTime, -1, -1,
            std::clamp(60.0 * restQn / (t - lastTime), kMinBpm, kMaxBpm), 0, 0, false);
    }
    else
    {
        // As many quarters as fit at the tempo already in force there
        int n = 0, d = 0;
        double oldBpm = 0;
        TimeMap_GetTimeSigAtTime(nullptr, start, &n, &d, &oldBpm);
        const int quarters = std::clamp(
            static_cast<int>(std::lround((t - start) * (oldBpm > 0 ? oldBpm : bpm) / 60.0)), 1, 32);
        SetTempoTimeSigMarker(nullptr, findTempoMarkerAt(start), start, -1, -1,
            std::clamp(60.0 * quarters / (t - start), kMinBpm, kMaxBpm), quarters, 4, false);
    }
    addTempoMarker(t, bpm, num, denom);
}

// ============================================================
//  Beat list helpers
// ============================================================

struct Beat
{
    double src;       // source time
    double time;      // project time
    bool downbeat;
};

// Sorted, duplicates merged (a downbeat wins over a plain beat).
// Every downbeat marks the beat it belongs to. They do not have to coincide:
// DownbeatCleaner fills gaps with evenly spaced positions.
std::vector<Beat> collectBeats(const BeatData& data, const SourceMap& map, double minGap)
{
    std::vector<Beat> out;
    out.reserve(data.beats.size());

    std::vector<float> sorted = data.beats;
    std::sort(sorted.begin(), sorted.end());
    std::vector<bool> isDownbeat(sorted.size(), false);
    const double tol = std::max(0.03, 0.4 * Meter::medianInterval(sorted));
    for (float d : data.downbeats)
    {
        size_t i = static_cast<size_t>(
            std::lower_bound(sorted.begin(), sorted.end(), d) - sorted.begin());
        if (i == sorted.size() || (i > 0 && d - sorted[i - 1] < sorted[i] - d))
            --i;  // beats are never empty here: callers check
        if (std::abs(sorted[i] - d) <= tol)
            isDownbeat[i] = true;
    }

    for (size_t i = 0; i < sorted.size(); ++i)
    {
        const bool db = isDownbeat[i];
        Beat beat{sorted[i], map.toTimeline(sorted[i]), db};
        if (!out.empty() && beat.src - out.back().src < minGap)
        {
            if (db && !out.back().downbeat)
                out.back() = beat;
            continue;
        }
        out.push_back(beat);
    }
    return out;
}

std::vector<Beat> audibleBeats(const BeatData& data, const SourceMap& map)
{
    auto beats = collectBeats(data, map, 0.0);
    std::vector<Beat> out;
    for (const auto& b : beats)
    {
        if (b.time < map.itemStart() - 0.001 || b.time > map.itemEnd() + 0.001)
            continue;
        if (!out.empty() && b.time - out.back().time < kMinBeatGap)
        {
            if (b.downbeat && !out.back().downbeat)
                out.back() = b;
            continue;
        }
        out.push_back(b);
    }
    return out;
}

// First downbeat at or after the item start; else first audible beat.
const Beat* firstDownbeat(const std::vector<Beat>& beats)
{
    for (const auto& b : beats)
        if (b.downbeat)
            return &b;
    return beats.empty() ? nullptr : &beats.front();
}

// How many beats lie between two entries of a beat list, counting beats that
// are missing from it: each gap is compared with the typical gap around it.
// steps[k] = beats between from+k and from+k+1.
int countSteps(const std::vector<Beat>& beats, size_t from, size_t to, std::vector<int>* steps = nullptr)
{
    std::vector<double> gaps;
    const size_t lo = from > 4 ? from - 4 : 0;
    const size_t hi = std::min(beats.size() - 1, to + 4);
    for (size_t i = lo; i < hi; ++i)
        gaps.push_back(beats[i + 1].src - beats[i].src);
    if (gaps.empty())
        return 1;
    std::nth_element(gaps.begin(), gaps.begin() + static_cast<long>(gaps.size() / 2), gaps.end());
    const double typical = gaps[gaps.size() / 2];

    int total = 0;
    for (size_t i = from; i < to; ++i)
    {
        const int s = std::max(1, static_cast<int>(
            std::lround((beats[i + 1].src - beats[i].src) / typical)));
        if (steps)
            steps->push_back(s);
        total += s;
    }
    return std::max(1, total);
}

} // namespace

// ============================================================
//  SourceMap
// ============================================================

SourceMap::SourceMap(MediaItem_Take* take, MediaItem* item, bool ignoreMarkers)
{
    itemPos_ = GetMediaItemInfo_Value(item, "D_POSITION");
    itemLen_ = GetMediaItemInfo_Value(item, "D_LENGTH");
    offset_ = GetMediaItemTakeInfo_Value(take, "D_STARTOFFS");
    rate_ = GetMediaItemTakeInfo_Value(take, "D_PLAYRATE");
    if (rate_ <= 0)
        rate_ = 1.0;
    if (ignoreMarkers)
        return;
    const int n = GetTakeNumStretchMarkers(take);
    pairs_.reserve(static_cast<size_t>(std::max(0, n)));
    for (int i = 0; i < n; ++i)
    {
        double pos = 0, src = 0;
        if (GetTakeStretchMarker(take, i, &pos, &src) >= 0)
            pairs_.push_back({src, pos});
    }
}

double SourceMap::toTimeline(double src) const
{
    // Outside the markers the audio runs unstretched. Marker slopes are ignored:
    // ReaBeat never sets them.
    double pos = src - offset_;
    if (!pairs_.empty())
    {
        auto it = std::lower_bound(pairs_.begin(), pairs_.end(), src,
            [](const Pair& p, double s) { return p.src < s; });
        if (it == pairs_.begin())
            pos = it->pos - (it->src - src);
        else if (it == pairs_.end())
            pos = pairs_.back().pos + (src - pairs_.back().src);
        else
        {
            const auto& a = *(it - 1);
            const double span = it->src - a.src;
            pos = span > 0 ? a.pos + (src - a.src) / span * (it->pos - a.pos) : it->pos;
        }
    }
    return itemPos_ + pos / rate_;
}

// ============================================================
//  Insert Stretch Markers
// ============================================================

int ReaperActions::insertStretchMarkers(MediaItem_Take* take, MediaItem* item,
                                        const BeatData& data, const StretchParams& params)
{
    if (!take || !item || data.beats.empty())
        return 0;

    // Coordinate conventions (verified in REAPER with rendered audio):
    // - detection beat times are SOURCE-ABSOLUTE (detection reads the source
    //   file from 0, independent of item trim) and so is a stretch marker's
    //   srcpos: srcpos = beat time DIRECTLY, with no D_STARTOFFS term.
    // - a stretch marker's pos is NOT: it counts from the ITEM start (in take
    //   time), so timeline = itemPos + pos / playrate and an unstretched
    //   marker has pos = srcpos - takeOffset.
    // All math below (Marker::dst) stays source-absolute, i.e. pos + takeOffset;
    // takeOffset is subtracted only when the marker is written to REAPER.
    const double takeOffset = GetMediaItemTakeInfo_Value(take, "D_STARTOFFS");
    const SourceMap map(take, item, true);  // existing markers are replaced
    const double itemPos = map.itemStart();
    const double playrate = map.playrate();

    const int quantize = params.bpm > 0 ? params.quantize : static_cast<int>(kOff);

    // Interval of the REAL beats. The BPM may be an octave away: the user pressed
    // /2 or x2, or the material is faster than the 185 BPM up to which
    // TempoEstimator reports. That never changes the beats (Critical Rule 4), so
    // the BPM is brought to the octave nearest to their spacing.
    double interval = params.bpm > 0 ? 60.0 / params.bpm : 0.0;
    const double median = Meter::medianInterval(data.beats);
    if (interval > 0 && median > 0)
    {
        while (interval > median * 1.5) interval *= 0.5;
        while (interval < median / 1.5) interval *= 2.0;
    }

    // False-positive filter (Critical Rule 8): beats closer than half a beat to
    // their predecessor are duplicates of it.
    const auto beats = collectBeats(data, map, quantize == kOff ? 0.001 : interval * 0.5);

    struct Marker { double src, dst; };
    std::vector<Marker> markers;
    markers.reserve(beats.size());

    std::vector<double> target(beats.size());
    std::vector<bool> outsideBars(beats.size(), false);
    std::vector<size_t> bars;
    for (size_t i = 0; i < beats.size(); ++i)
    {
        target[i] = beats[i].src;
        if (beats[i].downbeat)
            bars.push_back(i);
    }

    if ((quantize == kBars || quantize == kProjectGrid) && bars.size() >= 2)
    {
        // Downbeats are anchors, the beats between them are spaced evenly. The
        // number of beats comes from the bar itself - it need not match the
        // time signature (edited downbeats, irregular bars, compound meters).
        double firstInterval = 0, lastInterval = 0;
        for (size_t b = 0; b + 1 < bars.size(); ++b)
        {
            const size_t from = bars[b], to = bars[b + 1];
            std::vector<int> steps;
            const int n = countSteps(beats, from, to, &steps);
            const double perBeat = (beats[to].src - beats[from].src) / n;
            int k = 0;
            for (size_t i = from; i < to; ++i)
            {
                target[i] = beats[from].src + k * perBeat;
                k += steps.empty() ? 1 : steps[i - from];
            }
            if (b == 0) firstInterval = perBeat;
            lastInterval = perBeat;
        }
        // Pickup and the bar after the last downbeat continue their neighbour
        for (size_t i = bars.front(); i-- > 0;)
        {
            const double s = std::max(1.0, std::round((beats[i + 1].src - beats[i].src) / firstInterval));
            target[i] = target[i + 1] - s * firstInterval;
            outsideBars[i] = true;
        }
        for (size_t i = bars.back() + 1; i < beats.size(); ++i)
        {
            const double s = std::max(1.0, std::round((beats[i].src - beats[i - 1].src) / lastInterval));
            target[i] = target[i - 1] + s * lastInterval;
            outsideBars[i] = true;
        }
    }
    else if (quantize == kStraight || quantize == kBars)
    {
        // One continuous mathematical grid. Beats get their grid index by local
        // gap rounding (no drift). The anchor is the first AUDIBLE marker, so
        // the audible part of a trimmed item starts where it was.
        std::vector<double> index(beats.size(), 0.0);
        for (size_t i = 1; i < beats.size(); ++i)
            index[i] = index[i - 1]
                + std::max(1.0, std::round((beats[i].src - beats[i - 1].src) / interval));
        size_t anchor = beats.size();
        for (size_t i = 0; i < beats.size(); ++i)
        {
            if (params.downbeatsOnly && !beats[i].downbeat)
                continue;
            if (anchor == beats.size() || beats[anchor].src < takeOffset - 0.001)
                anchor = i;
        }
        if (anchor < beats.size())
            for (size_t i = 0; i < beats.size(); ++i)
                target[i] = beats[anchor].src + (index[i] - index[anchor]) * interval;
    }

    for (size_t i = 0; i < beats.size(); ++i)
    {
        if (params.downbeatsOnly && !beats[i].downbeat)
            continue;

        double dst = target[i];
        if (quantize == kProjectGrid)
        {
            const double timeline = itemPos + (dst - takeOffset) / playrate;
            if (timeline < params.gridFrom - 0.05)
                continue;
            if (outsideBars[i])
            {
                // Before the first / after the last downbeat the project grid may
                // still run at another tempo - snapping to it would be random
                // (an octave apart is fine)
                double ratio = gridBeatLength(timeline) * playrate / interval;
                while (ratio > 1.5) ratio *= 0.5;
                while (ratio > 0 && ratio < 0.75) ratio *= 2.0;
                if (std::abs(ratio - 1.0) > 0.2)
                    continue;
            }
            dst = (snapToGrid(timeline, interval / playrate) - itemPos) * playrate + takeOffset;
        }
        if (quantize != kOff)
            dst = beats[i].src + std::clamp(params.strength, 0.0, 1.0) * (dst - beats[i].src);

        // Two markers on one destination would create a 0.00x ratio (two beats
        // snapped to one grid line): keep the better match.
        if (!markers.empty() && dst - markers.back().dst < 0.005)
        {
            if (std::abs(dst - beats[i].src) < std::abs(markers.back().dst - markers.back().src)
                && (markers.size() < 2 || dst - markers[markers.size() - 2].dst >= 0.005))
                markers.back() = {beats[i].src, dst};
            continue;
        }
        markers.push_back({beats[i].src, dst});
    }

    if (markers.empty())
        return 0;

    Undo_BeginBlock2(nullptr);
    int count = 0;
    {
        RefreshGuard refreshGuard;

        // Always replace existing markers (one Ctrl+Z restores them)
        const int existing = GetTakeNumStretchMarkers(take);
        if (existing > 0)
            DeleteTakeStretchMarkers(take, 0, &existing);

        for (const auto& m : markers)
            if (SetTakeStretchMarker(take, -1, m.dst - takeOffset, &m.src) >= 0)
                ++count;

        if (params.stretchFlag > 0 && count > 0)
            SetMediaItemTakeInfo_Value(take, "I_STRETCHFLAGS", params.stretchFlag);

        UpdateItemInProject(item);
    }

    static const char* modeLabel[] = {"", "", " (straight)", " (bars)", " (project grid)"};
    char label[64];
    snprintf(label, sizeof(label), "ReaBeat: Insert %d stretch markers%s",
             count, (quantize >= kOff && quantize <= kProjectGrid) ? modeLabel[quantize] : "");
    Undo_EndBlock2(nullptr, label, -1);
    return count;
}

// ============================================================
//  Insert Tempo Map
// ============================================================

namespace
{

struct TempoPoint
{
    double time;
    double quarters;        // to the next point
    int num = 0, denom = 0; // 0 = keep the signature
};

// Points of a variable tempo map, plus one final entry that only marks the end
// of the last interval. The tempo of a point is ALWAYS quarters / interval, so
// that the grid reaches the next point exactly there: dropping a point or
// folding its tempo by an octave would shift the grid for the rest of the map.
std::vector<TempoPoint> variableTempoPoints(const std::vector<Beat>& beats, const BeatData& data,
                                            bool perBar, double octave)
{
    const int num = data.timeSigNum, denom = data.timeSigDenom;
    const double perBeat = Meter::quartersPerBeat(denom) * octave;
    const double nominalBar = Meter::quartersPerBar(num, denom);

    std::vector<size_t> bars;
    for (size_t i = 0; i < beats.size(); ++i)
        if (beats[i].downbeat)
            bars.push_back(i);
    if (bars.empty() || bars.front() + 1 >= beats.size())
        perBar = false;

    std::vector<TempoPoint> points;
    int curNum = 0;

    // Signature for a bar of n detected beats. A pickup or an irregular bar gets
    // its own length, so that every downbeat starts a bar.
    auto signatureFor = [&](int n) -> int
    {
        const double q = n * perBeat;
        const double nominalBars = q / nominalBar;
        const bool wholeBars = nominalBars > 0.5
            && std::abs(nominalBars - std::round(nominalBars)) < 1e-6;
        const int own = static_cast<int>(std::lround(q * denom / 4.0));
        if (n <= 0 || wholeBars || octave < 1.0 || own < 1 || own > 64)
            return num;
        return own;
    };
    auto add = [&](double time, double quarters, int sigNum)
    {
        TempoPoint p{time, quarters};
        if (sigNum > 0 && sigNum != curNum)
        {
            p.num = curNum = sigNum;
            p.denom = denom;
        }
        points.push_back(p);
    };

    if (perBar)
    {
        for (size_t b = 0; b < bars.size(); ++b)
        {
            const bool lastBar = b + 1 == bars.size();
            const size_t from = bars[b];
            const size_t to = lastBar ? beats.size() - 1 : bars[b + 1];
            if (to == from)
                break;  // the last beat is a downbeat: it only ends the last bar
            const int n = countSteps(beats, from, to);
            add(beats[from].time, n * perBeat, signatureFor(lastBar ? 0 : n));
        }
        points.push_back({points.empty() ? 0.0 : beats.back().time, 0.0});
        // Without beats after the last downbeat, that downbeat is the end
        return points;
    }

    size_t nextBar = 0;
    for (size_t i = 0; i + 1 < beats.size(); ++i)
    {
        while (nextBar < bars.size() && bars[nextBar] <= i)
            ++nextBar;
        int sigNum = 0;
        if (i == 0 || beats[i].downbeat)
            sigNum = signatureFor(nextBar < bars.size() ? static_cast<int>(bars[nextBar] - i) : 0);
        add(beats[i].time, perBeat, sigNum);
    }
    points.push_back({beats.back().time, 0.0});
    return points;
}

} // namespace

int ReaperActions::insertTempoMap(MediaItem_Take* take, MediaItem* item,
                                  const BeatData& data, TempoMapMode mode, double bpm)
{
    if (!take || !item || data.beats.empty() || bpm <= 0)
        return 0;

    const SourceMap map(take, item);
    const auto beats = audibleBeats(data, map);
    if (beats.empty())
        return 0;

    // Everything is computed BEFORE the project is touched
    std::vector<TempoPoint> points;
    if (mode != kConstant && beats.size() >= 2)
        points = variableTempoPoints(beats, data, mode == kVariableBars,
                                     Meter::octaveFactor(bpm, data.beats));
    const bool constant = points.size() < 2;
    if (constant)
    {
        const double quarterBpm = Meter::toQuarterBpm(bpm, data.timeSigDenom) * map.playrate();
        const double start = firstDownbeat(beats)->time;
        points = {{start, 1.0, data.timeSigNum, data.timeSigDenom},
                  {start + 60.0 / quarterBpm, 0.0}};
    }

    Undo_BeginBlock2(nullptr);
    int count = 0;
    {
        RefreshGuard refreshGuard;

        // The analysed item stays locked to time for good: its audio defines
        // the grid, so later tempo edits must not stretch it.
        SetMediaItemInfo_Value(item, "C_BEATATTACHMODE", 0);
        TimebaseGuard timebaseGuard;

        // Only markers inside the item are replaced; the rest of the project
        // (other songs, manual tempo edits) is kept.
        clearTempoMarkers(map.itemStart(), map.itemEnd());

        const double wanted = points[0].time;
        points[0].time = snapAnchorToBar(wanted);

        for (size_t i = 0; i + 1 < points.size(); ++i)
        {
            const auto& p = points[i];
            const double localBpm = 60.0 * p.quarters / (points[i + 1].time - p.time);
            if (p.num > 0)
                placeSignatureMarker(p.time, localBpm, p.num, p.denom);
            else
                addTempoMarker(p.time, localBpm);
            ++count;
        }

        // Constant tempo whose start was moved to a bar line: the first beat
        // absorbed the difference, the real tempo starts at the second one.
        if (constant && std::abs(points[0].time - wanted) > 1e-7)
        {
            addTempoMarker(points[1].time, 60.0 / (points[1].time - wanted));
            ++count;
        }
    }

    char label[64];
    snprintf(label, sizeof(label), "ReaBeat: Insert %d tempo marker(s)", count);
    Undo_EndBlock2(nullptr, label, -1);
    return count;
}

// ============================================================
//  Match Tempo
// ============================================================

bool ReaperActions::matchTempo(MediaItem_Take* take, MediaItem* item, const BeatData& data,
                               double bpm, double targetQuarterBpm, bool alignDownbeat)
{
    if (!take || !item || bpm <= 0 || targetQuarterBpm <= 0)
        return false;

    const double sourceBpm = Meter::toQuarterBpm(bpm, data.timeSigDenom);
    const double rate = targetQuarterBpm / sourceBpm;

    // Extreme ratios are rejected without a dialog - a blocking
    // ShowMessageBox opens BEHIND the always-on-top plugin window and
    // REAPER appears frozen (Critical Rule 3). Callers pre-check the
    // ratio and report via the status label.
    if (rate < 0.25 || rate > 4.0)
        return false;

    Undo_BeginBlock2(nullptr);
    {
        RefreshGuard refreshGuard;

        const double oldRate = GetMediaItemTakeInfo_Value(take, "D_PLAYRATE");
        const double oldLen = GetMediaItemInfo_Value(item, "D_LENGTH");

        SetMediaItemTakeInfo_Value(take, "D_PLAYRATE", rate);
        SetMediaItemTakeInfo_Value(take, "B_PPITCH", 1.0);

        // Adjust item length so it keeps covering the SAME source content.
        // (Deriving length from the full source would silently extend a
        // trimmed item, revealing trimmed-away audio.)
        if (oldRate > 0)
            SetMediaItemInfo_Value(item, "D_LENGTH", oldLen * oldRate / rate);

        if (alignDownbeat && !data.downbeats.empty())
        {
            const SourceMap map(take, item);  // with the new rate
            const auto beats = audibleBeats(data, map);
            if (const Beat* db = firstDownbeat(beats))
            {
                double bar = nearestBarLine(db->time);
                // REAPER clamps negative item positions to 0, which would lose
                // the alignment: use a later bar line instead
                int measure = 0;
                TimeMap2_timeToBeats(nullptr, bar + 0.0001, &measure, nullptr, nullptr, nullptr);
                for (int i = 0; i < 64 && map.itemStart() + (bar - db->time) < 0; ++i)
                    bar = barLineTime(++measure);
                SetMediaItemInfo_Value(item, "D_POSITION", map.itemStart() + (bar - db->time));
            }
        }
        UpdateItemInProject(item);
    }

    char label[64];
    snprintf(label, sizeof(label), "ReaBeat: Match tempo %.1f -> %.1f BPM", sourceBpm, targetQuarterBpm);
    Undo_EndBlock2(nullptr, label, -1);
    return true;
}

// ============================================================
//  Multi-track sync
// ============================================================

int ReaperActions::syncToReference(MediaItem_Take* refTake, MediaItem* refItem, const BeatData& ref,
                                   MediaItem_Take* take, MediaItem* item, const BeatData& data,
                                   double bpm)
{
    if (!refTake || !refItem || !take || !item || bpm <= 0 || ref.tempo <= 0)
        return 0;

    // Both items get new stretch markers below, so existing ones are ignored
    const SourceMap refMap(refTake, refItem, true);
    const auto refBeats = audibleBeats(ref, refMap);
    const Beat* refDown = firstDownbeat(refBeats);

    // The grid gets the reference's EFFECTIVE tempo (detected tempo scaled by
    // its playrate) and the slave must be played at that same tempo
    const double effectiveBpm = ref.tempo * refMap.playrate();
    const double rate = effectiveBpm / bpm;
    if (!refDown || rate < 0.25 || rate > 4.0)
        return 0;

    const auto slaveBeats = audibleBeats(data, SourceMap(take, item, true));
    const Beat* slaveDown = firstDownbeat(slaveBeats);
    if (!slaveDown)
        return 0;

    const double gridBpm = Meter::toQuarterBpm(effectiveBpm, ref.timeSigDenom);
    const double barLen = Meter::quartersPerBar(ref.timeSigNum, ref.timeSigDenom) * 60.0 / gridBpm;

    int count = 0;
    Undo_BeginBlock2(nullptr);
    {
        RefreshGuard refreshGuard;
        // Both items stay locked to time for good: they define the grid
        SetMediaItemInfo_Value(refItem, "C_BEATATTACHMODE", 0);
        SetMediaItemInfo_Value(item, "C_BEATATTACHMODE", 0);
        TimebaseGuard timebaseGuard;

        const double oldRate = GetMediaItemTakeInfo_Value(take, "D_PLAYRATE");
        const double oldLen = GetMediaItemInfo_Value(item, "D_LENGTH");
        const double slaveOffset = GetMediaItemTakeInfo_Value(take, "D_STARTOFFS");
        const double newLen = oldRate > 0 ? oldLen * oldRate / rate : oldLen;

        // Slave position that puts its first downbeat on the reference's
        const double lead = (slaveDown->src - slaveOffset) / rate;
        double slavePos = refDown->time - lead;
        while (slavePos < 0)
            slavePos += barLen;

        // Grid: replace tempo markers only where the two items are. It starts as
        // many whole bars before the reference downbeat as fit into that range.
        const double from = std::min(refMap.itemStart(), slavePos);
        const double to = std::max(refMap.itemEnd(), slavePos + newLen);
        clearTempoMarkers(from, to);
        double gridStart = refDown->time
            - std::max(0.0, std::floor((refDown->time - from + 0.001) / barLen)) * barLen;
        gridStart = std::max(0.0, gridStart);
        const double anchored = snapAnchorToBar(gridStart);
        slavePos = std::max(0.0, slavePos + (anchored - gridStart));
        placeSignatureMarker(anchored, gridBpm, ref.timeSigNum, ref.timeSigDenom);
        UpdateTimeline();

        StretchParams params;
        params.quantize = kProjectGrid;
        params.gridFrom = anchored;

        // Without markers on the reference its natural timing would drift
        // against the regular grid the slave is quantized to
        params.bpm = ref.tempo;
        insertStretchMarkers(refTake, refItem, ref, params);

        SetMediaItemTakeInfo_Value(take, "D_PLAYRATE", rate);
        SetMediaItemTakeInfo_Value(take, "B_PPITCH", 1.0);
        SetMediaItemInfo_Value(item, "D_LENGTH", newLen);
        SetMediaItemInfo_Value(item, "D_POSITION", slavePos);
        UpdateItemInProject(item);

        params.bpm = bpm;
        count = insertStretchMarkers(take, item, data, params);
    }

    char label[64];
    snprintf(label, sizeof(label), "ReaBeat: Sync to reference (%.1f BPM)", gridBpm);
    Undo_EndBlock2(nullptr, label, -1);
    return count;
}

// ============================================================
//  MIDI click track
// ============================================================

int ReaperActions::insertClickTrack(MediaItem_Take* take, MediaItem* item, const BeatData& data)
{
    if (!take || !item || data.beats.empty())
        return 0;

    const SourceMap map(take, item);
    auto beats = audibleBeats(data, map);
    while (!beats.empty() && beats.back().time > map.itemEnd() - 0.005)
        beats.pop_back();
    if (beats.empty())
        return 0;

    auto* itemTrack = GetMediaItem_Track(item);
    if (!itemTrack)
        return 0;

    int count = 0;
    Undo_BeginBlock2(nullptr);
    {
        RefreshGuard refreshGuard;

        // IP_TRACKNUMBER is 1-based = the 0-based index directly below
        const int index = static_cast<int>(GetMediaTrackInfo_Value(itemTrack, "IP_TRACKNUMBER"));
        InsertTrackAtIndex(index, false);
        auto* track = GetTrack(nullptr, index);
        const double start = map.itemStart(), end = map.itemEnd();
        auto* midiItem = track ? CreateNewMIDIItemInProj(track, start, end, nullptr) : nullptr;
        if (midiItem)
        {
            char name[] = "ReaBeat click";
            GetSetMediaTrackInfo_String(track, "P_NAME", name, true);
            SetMediaItemInfo_Value(midiItem, "C_BEATATTACHMODE", 0);
            SetMediaItemInfo_Value(midiItem, "B_LOOPSRC", 0);

            // MIDI positions are stored in quarters, so any later tempo change
            // would pull the clicks off the audio. "Ignore project tempo" pins
            // them; the average project tempo keeps the source as long as the item.
            const double avgBpm = 60.0
                * (TimeMap2_timeToQN(nullptr, end) - TimeMap2_timeToQN(nullptr, start)) / (end - start);
            std::vector<char> buf(1 << 16);
            if (avgBpm > 0 && GetItemStateChunk(midiItem, buf.data(), static_cast<int>(buf.size()), false))
            {
                std::string chunk(buf.data());
                const size_t p = chunk.find("IGNTEMPO ");
                if (p != std::string::npos)
                {
                    char line[64];
                    snprintf(line, sizeof(line), "IGNTEMPO 1 %.10f 4 4", avgBpm);
                    chunk.replace(p, chunk.find_first_of("\r\n", p) - p, line);
                    SetItemStateChunk(midiItem, chunk.c_str(), false);
                }
            }

            if (auto* midiTake = GetActiveTake(midiItem))
            {
                const bool noSort = true;
                for (size_t i = 0; i < beats.size(); ++i)
                {
                    const double t = std::max(start, beats[i].time);
                    const double next = i + 1 < beats.size() ? beats[i + 1].time : end;
                    const double len = std::min(0.05, (next - t) * 0.5);
                    // GM high / low wood block
                    if (MIDI_InsertNote(midiTake, false, false,
                            MIDI_GetPPQPosFromProjTime(midiTake, t),
                            MIDI_GetPPQPosFromProjTime(midiTake, t + len),
                            0, beats[i].downbeat ? 76 : 77, beats[i].downbeat ? 127 : 90, &noSort))
                        ++count;
                }
                MIDI_Sort(midiTake);
            }
            // The analysed audio item must stay THE selected item
            SetMediaItemSelected(midiItem, false);
            UpdateItemInProject(midiItem);
        }
        TrackList_AdjustWindows(false);
    }

    char label[64];
    snprintf(label, sizeof(label), "ReaBeat: MIDI click track (%d notes)", count);
    Undo_EndBlock2(nullptr, label, -1);
    return count;
}

// ============================================================
//  Project tempo
// ============================================================

bool ReaperActions::setSessionTempo(double quarterBpm)
{
    if (quarterBpm < kMinBpm || quarterBpm > kMaxBpm)
        return false;

    Undo_BeginBlock2(nullptr);
    {
        RefreshGuard refreshGuard;
        TimebaseGuard timebaseGuard;
        SetCurrentBPM(nullptr, quarterBpm, true);
    }
    Undo_EndBlock2(nullptr, "ReaBeat: Set session tempo", -1);
    return true;
}

double ReaperActions::getProjectBpm()
{
    double bpm = 0;
    double bpi = 0;
    GetProjectTimeSignature2(nullptr, &bpm, &bpi);
    return bpm;
}

// ============================================================
//  Single stretch marker operations (marker edit mode)
// ============================================================

static constexpr double kSrcPosTolerance = 0.005; // 5ms

double ReaperActions::interpolateDst(MediaItem_Take* take, double newSrc)
{
    // With exactly one marker the edge-extrapolation path below preserves
    // its stretch offset - returning newSrc directly would create a ratio
    // discontinuity on a stretched take.
    int n = GetTakeNumStretchMarkers(take);
    if (n < 1)
        return newSrc - GetMediaItemTakeInfo_Value(take, "D_STARTOFFS");

    double prevSrc = -1e9, prevDst = -1e9;
    double nextSrc = 1e9, nextDst = 1e9;

    for (int i = 0; i < n; ++i)
    {
        double pos, srcpos;
        GetTakeStretchMarker(take, i, &pos, &srcpos);
        if (srcpos <= newSrc) { prevSrc = srcpos; prevDst = pos; }
        if (srcpos > newSrc && nextSrc > 1e8) { nextSrc = srcpos; nextDst = pos; break; }
    }

    if (prevSrc > -1e8 && nextSrc < 1e8)
    {
        double span = nextSrc - prevSrc;
        if (span > 0.001)
        {
            double frac = (newSrc - prevSrc) / span;
            return prevDst + frac * (nextDst - prevDst);
        }
    }

    // Edge: before first or after last - extrapolate with same offset
    if (prevSrc > -1e8) return prevDst + (newSrc - prevSrc);
    if (nextSrc < 1e8) return nextDst - (nextSrc - newSrc);

    return newSrc;
}

int ReaperActions::addOneStretchMarker(MediaItem_Take* take, MediaItem* item,
                                        double src, double dst)
{
    if (!take || !item) return -1;

    // A marker already at this source position would make the insert a
    // no-op; bail before opening the undo block so no empty undo point
    // pollutes the history.
    int n = GetTakeNumStretchMarkers(take);
    for (int i = 0; i < n; ++i)
    {
        double pos, srcpos;
        GetTakeStretchMarker(take, i, &pos, &srcpos);
        if (std::abs(srcpos - src) < kSrcPosTolerance)
            return -1;
    }

    Undo_BeginBlock2(nullptr);
    RefreshGuard refreshGuard;

    int idx = SetTakeStretchMarker(take, -1, dst, &src);

    UpdateItemInProject(item);
    Undo_EndBlock2(nullptr, "ReaBeat: Add stretch marker", -1);

    return idx;
}

bool ReaperActions::moveOneStretchMarker(MediaItem_Take* take, MediaItem* item,
                                          double oldSrc, double newSrc)
{
    if (!take || !item) return false;

    // Find marker by source position
    int n = GetTakeNumStretchMarkers(take);
    int targetIdx = -1;
    double oldDst = 0;

    for (int i = 0; i < n; ++i)
    {
        double pos, srcpos;
        GetTakeStretchMarker(take, i, &pos, &srcpos);
        if (std::abs(srcpos - oldSrc) < kSrcPosTolerance)
        {
            targetIdx = i;
            oldDst = pos;
            break;
        }
    }

    if (targetIdx < 0) return false;

    // Shift dst by same amount as src (preserves stretch offset)
    double newDst = oldDst + (newSrc - oldSrc);

    Undo_BeginBlock2(nullptr);
    RefreshGuard refreshGuard;

    SetTakeStretchMarker(take, targetIdx, newDst, &newSrc);

    UpdateItemInProject(item);
    Undo_EndBlock2(nullptr, "ReaBeat: Move stretch marker", -1);

    return true;
}

bool ReaperActions::deleteOneStretchMarker(MediaItem_Take* take, MediaItem* item,
                                            double src)
{
    if (!take || !item) return false;

    int n = GetTakeNumStretchMarkers(take);
    int targetIdx = -1;

    for (int i = 0; i < n; ++i)
    {
        double pos, srcpos;
        GetTakeStretchMarker(take, i, &pos, &srcpos);
        if (std::abs(srcpos - src) < kSrcPosTolerance)
        {
            targetIdx = i;
            break;
        }
    }

    if (targetIdx < 0) return false;

    Undo_BeginBlock2(nullptr);
    RefreshGuard refreshGuard;

    int one = 1;
    DeleteTakeStretchMarkers(take, targetIdx, &one);

    UpdateItemInProject(item);
    Undo_EndBlock2(nullptr, "ReaBeat: Delete stretch marker", -1);

    return true;
}

// ============================================================
//  Item identity
// ============================================================

bool ReaperActions::isValid(MediaItem* item, MediaItem_Take* take)
{
    return item && take
        && ValidatePtr2(nullptr, item, "MediaItem*")
        && ValidatePtr2(nullptr, take, "MediaItem_Take*");
}

std::string ReaperActions::itemKey(MediaItem* item, MediaItem_Take* take)
{
    char itemGuid[64] = {}, takeGuid[64] = {};
    if (item)
        GetSetMediaItemInfo_String(item, "GUID", itemGuid, false);
    if (take)
        GetSetMediaItemTakeInfo_String(take, "GUID", takeGuid, false);
    return std::string(itemGuid) + takeGuid;
}
