#include "ReaperActions.h"
#include "Meter.h"
#include "ReaperOptional.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace
{

// ============================================================
//  Guards
// ============================================================

// PreventUIRefresh(-1) is always called, even on exception.
struct RefreshGuard
{
    RefreshGuard()  { PreventUIRefresh(1); }
    ~RefreshGuard() { PreventUIRefresh(-1); }
};

// Sets an integer project setting for the lifetime of the object.
class ProjectSettingGuard
{
public:
    ProjectSettingGuard(const char* name, int value)
    {
        if (!g_reaperOptional.projectconfig_var_getoffs || !g_reaperOptional.projectconfig_var_addr)
            return;
        int size = 0;
        const int offs = g_reaperOptional.projectconfig_var_getoffs(name, &size);
        if (offs && size == static_cast<int>(sizeof(int)))
            var_ = static_cast<int*>(g_reaperOptional.projectconfig_var_addr(nullptr, offs));
        if (var_)
        {
            original_ = *var_;
            *var_ = value;
        }
    }
    void restore()
    {
        if (var_)
            *var_ = original_;
        var_ = nullptr;
    }
    ~ProjectSettingGuard() { restore(); }
    int original() const { return original_; }

    ProjectSettingGuard(const ProjectSettingGuard&) = delete;
    ProjectSettingGuard& operator=(const ProjectSettingGuard&) = delete;

private:
    int* var_ = nullptr;
    int original_ = 0;
};

// Changing the tempo map makes REAPER move everything whose timebase is "beats":
// items (which are time-stretched too), automation, project markers, regions and
// later tempo markers. A tempo map describes audio that already sits in the right
// place, so for the duration of the edit everything is switched to timebase
// "time"; only MIDI items follow the grid. Putting the settings back moves nothing
// (tested in REAPER 7.0 and 7.79 for every combination of project, track and item
// timebase).
class TimebaseGuard
{
public:
    TimebaseGuard() : objects_("itemtimelock", 0), tempoEnvelope_("tempoenvtimelock", 0)
    {
        const int n = CountMediaItems(nullptr);
        for (int i = 0; i < n; ++i)
        {
            auto* item = GetMediaItem(nullptr, i);
            auto* take = item ? GetActiveTake(item) : nullptr;
            if (!take)
                continue;
            const double mode = GetMediaItemInfo_Value(item, "C_BEATATTACHMODE");
            double wanted = 0;
            if (TakeIsMIDI(take))
            {
                // Spell out what it inherits: the inherited settings change below
                wanted = mode;
                if (wanted < 0)
                    wanted = GetMediaTrackInfo_Value(GetMediaItem_Track(item), "C_BEATATTACHMODE");
                if (wanted < 0)
                    wanted = objects_.original();
            }
            if (mode == wanted)
                continue;
            items_.push_back({item, mode, GetMediaItemInfo_Value(item, "C_AUTOSTRETCH")});
            SetMediaItemInfo_Value(item, "C_BEATATTACHMODE", wanted);
        }

        for (int i = -1; i < CountTracks(nullptr); ++i)
        {
            auto* track = i < 0 ? GetMasterTrack(nullptr) : GetTrack(nullptr, i);
            const double mode = track ? GetMediaTrackInfo_Value(track, "C_BEATATTACHMODE") : 0;
            if (mode <= 0)
                continue;
            tracks_.push_back({track, mode});
            SetMediaTrackInfo_Value(track, "C_BEATATTACHMODE", 0);
        }

        if (auto* info = g_reaperOptional.GetSetProjectInfo)
        {
            const int lanes = static_cast<int>(info(nullptr, "RULER_LANE_COUNT", 0, false));
            for (int i = 0; i < lanes && i < 256; ++i)
            {
                const std::string key = "RULER_LANE_TIMEBASE:" + std::to_string(i);
                const double mode = info(nullptr, key.c_str(), 0, false);
                if (mode <= 0)
                    continue;
                lanes_.push_back({key, mode});
                info(nullptr, key.c_str(), 0, true);
            }
        }
    }

    ~TimebaseGuard()
    {
        UpdateTimeline();
        for (const auto& s : items_)
        {
            SetMediaItemInfo_Value(s.item, "C_BEATATTACHMODE", s.mode);
            if (s.autoStretch != 0)
                SetMediaItemInfo_Value(s.item, "C_AUTOSTRETCH", s.autoStretch);
        }
        for (const auto& s : tracks_)
            SetMediaTrackInfo_Value(s.track, "C_BEATATTACHMODE", s.mode);
        for (const auto& s : lanes_)
            g_reaperOptional.GetSetProjectInfo(nullptr, s.key.c_str(), s.mode, true);
        objects_.restore();
        tempoEnvelope_.restore();
        UpdateTimeline();
    }

    TimebaseGuard(const TimebaseGuard&) = delete;
    TimebaseGuard& operator=(const TimebaseGuard&) = delete;

private:
    struct SavedItem { MediaItem* item; double mode, autoStretch; };
    struct SavedTrack { MediaTrack* track; double mode; };
    struct SavedLane { std::string key; double mode; };
    std::vector<SavedItem> items_;
    std::vector<SavedTrack> tracks_;
    std::vector<SavedLane> lanes_;
    ProjectSettingGuard objects_;        // items, automation, markers, regions
    ProjectSettingGuard tempoEnvelope_;
};

// ============================================================
//  Beat list
// ============================================================

// Two audible beats closer than this are one event.
constexpr double kMinBeatGap = 0.05;
// Tolerance for "at the same position" on the timeline.
constexpr double kSameTime = 0.001;

struct Beat
{
    double src;             // source time
    double time;            // project time
    bool downbeat = false;
    int steps = 1;          // beats to the next entry (> 1: beats are missing between)
    int toDownbeat = 0;     // only on the first audible beat, if no downbeat is audible:
                            // beats until the next one (0 = none known)
};

double lowerMedian(std::vector<double> v)
{
    if (v.empty())
        return 0;
    const auto mid = v.begin() + static_cast<long>((v.size() - 1) / 2);
    std::nth_element(v.begin(), mid, v.end());
    return *mid;
}

// Fill in Beat::steps. A gap is compared with the typical gap before AND after it:
// a missing beat differs from both, a tempo change only from one side.
void countSteps(std::vector<Beat>& beats)
{
    const int n = static_cast<int>(beats.size()) - 1;
    auto gap = [&](int i) { return beats[static_cast<size_t>(i) + 1].src - beats[static_cast<size_t>(i)].src; };
    for (int i = 0; i < n; ++i)
    {
        std::vector<double> before, after;
        for (int k = std::max(0, i - 5); k < i; ++k) before.push_back(gap(k));
        for (int k = i + 1; k < std::min(n, i + 6); ++k) after.push_back(gap(k));
        double typical = std::max(lowerMedian(before), lowerMedian(after));
        if (before.size() < 2 && after.size() >= 2) typical = lowerMedian(after);
        if (after.size() < 2 && before.size() >= 2) typical = lowerMedian(before);
        beats[static_cast<size_t>(i)].steps = typical > 0
            ? std::max(1, static_cast<int>(std::lround(gap(i) / typical))) : 1;
    }
}

// Grid beats from every beat to the next one, for conforming to a grid. The network
// analyses 30 s at a time and may tap a stretch in double or half time. That is a
// change of the metrical level, not of the tempo: such beats are half or two grid
// beats apart. Any other change of the spacing is a tempo change: one beat, one step.
std::vector<double> gridSteps(const std::vector<Beat>& beats, double interval)
{
    std::vector<double> steps(beats.empty() ? 0 : beats.size() - 1);
    double beat = interval;         // length of a grid beat, follows the tempo
    size_t runStart = 0;
    double runSteps = 0;            // > 0: inside a run at another level
    auto endRun = [&](size_t end)
    {
        // Behind the run the beats are on whole grid beats again. A remainder is
        // spread over the run
        const double whole = std::max(1.0, std::round(runSteps));
        for (size_t i = runStart; i < end && runSteps > 0; ++i)
            steps[i] *= whole / runSteps;
        runSteps = 0;
    };
    for (size_t i = 0; i < steps.size(); ++i)
    {
        const double unit = (beats[i + 1].src - beats[i].src) / beats[i].steps;
        const double octaves = beat > 0 ? std::log2(unit / beat) : 0.0;
        const double level = std::round(octaves);
        const double factor = std::abs(octaves - level) < 0.2 ? std::exp2(level) : 1.0;
        steps[i] = beats[i].steps * factor;
        beat = unit / factor;
        if (factor == 1.0)
            endRun(i);
        else
        {
            if (runSteps == 0)
                runStart = i;
            runSteps += steps[i];
        }
    }
    endRun(steps.size());
    return steps;
}

int stepsBetween(const std::vector<Beat>& beats, size_t from, size_t to)
{
    int n = 0;
    for (size_t i = from; i < to; ++i)
        n += beats[i].steps;
    return n;
}

// Sorted beats with their downbeat flags. A beat closer than minGap to its
// predecessor is a duplicate of it; minGap < 0 = half the typical gap around it
// (Critical Rule 8). A downbeat wins over a plain beat.
// Every downbeat marks the beat it belongs to. They do not have to coincide:
// DownbeatCleaner fills gaps with evenly spaced positions.
std::vector<Beat> collectBeats(const BeatData& data, const SourceMap& map, double minGap)
{
    std::vector<float> sorted = data.beats;
    std::sort(sorted.begin(), sorted.end());
    std::vector<bool> isDownbeat(sorted.size(), false);
    const double tol = std::max(0.03, 0.4 * Meter::medianInterval(sorted));
    for (float d : data.downbeats)
    {
        if (sorted.empty())
            break;
        size_t i = static_cast<size_t>(
            std::lower_bound(sorted.begin(), sorted.end(), d) - sorted.begin());
        if (i == sorted.size() || (i > 0 && d - sorted[i - 1] < sorted[i] - d))
            --i;
        if (std::abs(sorted[i] - d) <= tol)
            isDownbeat[i] = true;
    }

    std::vector<Beat> out;
    out.reserve(sorted.size());
    for (size_t i = 0; i < sorted.size(); ++i)
    {
        double limit = minGap;
        if (minGap < 0)
        {
            std::vector<double> around;
            for (size_t k = i > 4 ? i - 4 : 0; k + 1 < sorted.size() && k < i + 4; ++k)
                around.push_back(static_cast<double>(sorted[k + 1]) - sorted[k]);
            limit = std::max(kMinBeatGap, 0.5 * lowerMedian(around));
        }
        const Beat beat{sorted[i], map.toTimeline(sorted[i]), isDownbeat[i]};
        if (!out.empty() && beat.src - out.back().src < limit)
        {
            if (beat.downbeat && !out.back().downbeat)
                out.back() = beat;
            continue;
        }
        out.push_back(beat);
    }
    countSteps(out);
    return out;
}

bool isAudible(const Beat& b, const SourceMap& map)
{
    return b.time >= map.itemStart() - kSameTime && b.time <= map.itemEnd() + kSameTime;
}

// The beats inside the item. If no downbeat is among them, the bar phase comes
// from the nearest known downbeat outside the item.
std::vector<Beat> audibleBeats(const BeatData& data, const SourceMap& map, double minGap = -1)
{
    auto all = collectBeats(data, map, minGap);
    size_t first = 0;
    while (first < all.size() && !isAudible(all[first], map)) ++first;
    size_t end = first;
    while (end < all.size() && isAudible(all[end], map)) ++end;

    if (std::none_of(all.begin() + static_cast<long>(first), all.begin() + static_cast<long>(end),
                     [](const Beat& b) { return b.downbeat; }))
    {
        const int perBar = data.timeSigDenom == 8 && data.timeSigNum % 3 == 0
            ? data.timeSigNum / 3 : data.timeSigNum;
        size_t before = first, after = end;
        while (before > 0 && !all[before - 1].downbeat) --before;       // downbeat at before - 1
        while (after < all.size() && !all[after].downbeat) ++after;
        for (size_t i = first; i < end && perBar > 0; ++i)
        {
            if (before > 0)
                all[i].downbeat = stepsBetween(all, before - 1, i) % perBar == 0;
            else if (after < all.size())
                all[i].downbeat = stepsBetween(all, i, after) % perBar == 0;
        }
        if (first < end && perBar > 0 && (before > 0 || after < all.size())
            && std::none_of(all.begin() + static_cast<long>(first), all.begin() + static_cast<long>(end),
                            [](const Beat& b) { return b.downbeat; }))
            all[first].toDownbeat = before > 0
                ? perBar - stepsBetween(all, before - 1, first) % perBar
                : stepsBetween(all, first, after) % perBar;
    }
    return {all.begin() + static_cast<long>(first), all.begin() + static_cast<long>(end)};
}

// Index of the first downbeat, or 0.
size_t firstDownbeat(const std::vector<Beat>& beats)
{
    for (size_t i = 0; i < beats.size(); ++i)
        if (beats[i].downbeat)
            return i;
    return 0;
}

// ============================================================
//  Project grid: reading
// ============================================================

double barLineTime(int measure)
{
    return TimeMap2_beatsToTime(nullptr, 0, &measure);
}

int measureAt(double t)
{
    int m = 0;
    TimeMap2_timeToBeats(nullptr, t, &m, nullptr, nullptr, nullptr);
    return m;
}

double nearestBarLine(double pos)
{
    const int m = measureAt(pos);
    const double a = barLineTime(m), b = barLineTime(m + 1);
    return std::abs(pos - a) <= std::abs(pos - b) ? a : b;
}

// The beat lines of the project grid, numbered from an anchor, with the spacing
// nearest to the material's own beat: half or quarter beats when the project runs
// an octave slower, every 2nd / 4th line when it runs faster. They come from
// REAPER's tempo map, so they follow every tempo change, also inside a bar.
class GridLines
{
public:
    GridLines(double anchor, double beatLen)
    {
        const int m = measureAt(anchor + 1e-6);
        int num = 4, denom = 4;
        double bpm = 120;
        TimeMap_GetTimeSigAtTime(nullptr, anchor + 1e-6, &num, &denom, &bpm);

        // In compound meters the beat is usually the dotted quarter
        double bestError = 1e9;
        for (int units : {denom == 8 && num % 3 == 0 ? 3 : 1, 1})
        {
            const double quarters = units * 4.0 / denom;
            const double octave = std::clamp(
                std::round(std::log2(beatLen / (quarters * 60.0 / bpm))), -2.0, 2.0);
            const double error = std::abs(
                std::log2(beatLen / (quarters * 60.0 / bpm)) - octave);
            if (error < bestError - 0.01)
            {
                bestError = error;
                lineQuarters_ = octave < 0 ? quarters * std::pow(2.0, octave) : quarters;
                stride_ = octave > 0 ? 1 << static_cast<int>(octave) : 1;
            }
        }

        firstMeasure_ = m;
        nextMeasure_ = m;
        appendMeasure();
        appendMeasure();    // the anchor may lie just before a bar line
        for (size_t i = 1; i < lines_.size(); ++i)
            if (std::abs(lines_[i] - anchor) < std::abs(lines_[anchor_] - anchor))
                anchor_ = i;
    }

    // Project time of beat n after (n < 0: before) the anchor; between two beats
    // for a subdivision
    double at(double n)
    {
        const double whole = std::floor(n + 1e-6);
        const double part = n - whole;
        const double t = line(static_cast<long>(whole));
        return part > 1e-6 ? t + part * (line(static_cast<long>(whole) + 1) - t) : t;
    }

private:
    double line(long n)
    {
        const long k = n * stride_;
        while (static_cast<long>(anchor_) + k < 0)
            prependMeasure();
        while (static_cast<long>(anchor_) + k >= static_cast<long>(lines_.size()))
            appendMeasure();
        return lines_[static_cast<size_t>(static_cast<long>(anchor_) + k)];
    }

    std::vector<double> measureLines(int measure) const
    {
        const double start = barLineTime(measure), end = barLineTime(measure + 1);
        int num = 4, denom = 4;
        double bpm = 120;
        TimeMap_GetTimeSigAtTime(nullptr, start + 1e-6, &num, &denom, &bpm);
        const double units = lineQuarters_ * denom / 4.0;
        std::vector<double> out{start};
        for (int i = 1; i * units < num - 1e-6; ++i)
        {
            const double t = TimeMap2_beatsToTime(nullptr, i * units, &measure);
            // A partial measure ends early; a stub before its end is not a beat
            if (t > end - 0.3 * (t - out.back()))
                break;
            out.push_back(t);
        }
        return out;
    }
    void appendMeasure()
    {
        const auto m = measureLines(nextMeasure_++);
        lines_.insert(lines_.end(), m.begin(), m.end());
    }
    void prependMeasure()
    {
        // Several at once: items rarely have long pickups, but inserting in front is slow
        std::vector<double> front;
        const int from = firstMeasure_ - 16;
        for (int m = from; m < firstMeasure_; ++m)
        {
            const auto l = measureLines(m);
            front.insert(front.end(), l.begin(), l.end());
        }
        firstMeasure_ = from;
        lines_.insert(lines_.begin(), front.begin(), front.end());
        anchor_ += front.size();
    }

    std::vector<double> lines_;
    size_t anchor_ = 0;
    int stride_ = 1;
    double lineQuarters_ = 1;
    int firstMeasure_ = 0, nextMeasure_ = 0;
};

// ============================================================
//  Project grid: writing
// ============================================================

struct TempoMarker
{
    double time = 0, bpm = 0;
    int num = 0, denom = 0;     // 0 = no time signature
    bool linear = false;        // ramps to the next marker
};

bool readTempoMarker(int index, TempoMarker& m)
{
    if (!GetTempoTimeSigMarker(nullptr, index, &m.time, nullptr, nullptr, &m.bpm, &m.num, &m.denom, &m.linear))
        return false;
    m.num = std::max(0, m.num);
    m.denom = std::max(0, m.denom);
    return true;
}

void writeTempoMarker(int index, const TempoMarker& m)
{
    SetTempoTimeSigMarker(nullptr, index, m.time, -1, -1, m.bpm, m.num, m.denom, m.linear);
}

int findTempoMarkerAt(double t, double tolerance)
{
    TempoMarker m;
    for (int i = CountTempoTimeSigMarkers(nullptr) - 1; i >= 0; --i)
        if (readTempoMarker(i, m) && std::abs(m.time - t) <= tolerance)
            return i;
    return -1;
}

// Puts a marker exactly at m.time, replacing one that is already there. hint is
// the expected index (markers are mostly added in time order).
// Returns the index of the marker.
int placeTempoMarker(const TempoMarker& m, int hint = -1)
{
    int index = hint < 0 ? findTempoMarkerAt(m.time, 1e-6) : -1;
    if (index < 0)
    {
        // REAPER moves a NEW marker with a signature to the nearest bar line. One
        // without stays where it is put, and may then be given a signature.
        TempoMarker plain = m;
        plain.num = plain.denom = 0;
        writeTempoMarker(-1, plain);
        TempoMarker check;
        index = hint;
        if (hint < 0 || !readTempoMarker(hint, check) || std::abs(check.time - m.time) > 1e-6)
            index = findTempoMarkerAt(m.time, 1e-6);
    }
    if (index >= 0 && m.num > 0)
    {
        // Allow the bar before it to be cut short (REAPER 7.19+; older versions
        // do it without being told)
        if (g_reaperOptional.GetSetTempoTimeSigMarkerFlag
            && std::abs(nearestBarLine(m.time) - m.time) > 1e-6)
            g_reaperOptional.GetSetTempoTimeSigMarkerFlag(nullptr, index, 1 | 4, true);
        writeTempoMarker(index, m);
    }
    return index;
}

struct TempoPoint
{
    double time;
    double quarters;        // to the next point
    int num = 0, denom = 0; // 0 = keep the signature
};

double pointBpm(const std::vector<TempoPoint>& points, size_t i)
{
    return 60.0 * points[i].quarters / (points[i + 1].time - points[i].time);
}

bool validPoints(const std::vector<TempoPoint>& points)
{
    if (points.size() < 2)
        return false;
    for (size_t i = 0; i + 1 < points.size(); ++i)
    {
        const double bpm = pointBpm(points, i);
        if (!(bpm >= ReaperActions::kMinBpm && bpm <= ReaperActions::kMaxBpm))
            return false;
    }
    return true;
}

// The marker that makes the project behind `rangeEnd` keep its old bar lines,
// tempo and meter. Must be called before anything is changed. false = nothing is
// there to protect (the new tempo simply continues), or the next marker with a
// signature starts its own bar right there.
bool oldGridBehind(double rangeEnd, const std::vector<MediaItem*>& own, TempoMarker& restore)
{
    const int markers = CountTempoTimeSigMarkers(nullptr);
    TempoMarker m, nextSignature;
    bool protect = false;
    for (int i = 0; i < markers && nextSignature.num == 0; ++i)
        if (readTempoMarker(i, m) && m.time >= rangeEnd - kSameTime)
        {
            protect = true;
            if (m.num > 0)
                nextSignature = m;
        }
    for (int i = 0; i < CountMediaItems(nullptr) && !protect; ++i)
    {
        auto* item = GetMediaItem(nullptr, i);
        protect = std::find(own.begin(), own.end(), item) == own.end()
            && GetMediaItemInfo_Value(item, "D_POSITION") + GetMediaItemInfo_Value(item, "D_LENGTH")
                   > rangeEnd + kSameTime;
    }
    if (!protect)
        return false;

    int measure = measureAt(rangeEnd);
    while (barLineTime(measure) < rangeEnd - 1e-4)
        ++measure;
    restore.time = barLineTime(measure);
    // A signature marker less than one of its own bars behind the range is already
    // the first bar of what follows (always so when a map is applied again)
    if (nextSignature.num > 0
        && nextSignature.time - rangeEnd < Meter::quartersPerBar(nextSignature.num, nextSignature.denom)
                                               * 60.0 / nextSignature.bpm + kSameTime)
        return false;

    TimeMap_GetTimeSigAtTime(nullptr, restore.time + 1e-6, &restore.num, &restore.denom, &restore.bpm);
    // Inside a ramp: resume it from its value there
    restore.linear = false;
    for (int i = 0; i + 1 < markers && readTempoMarker(i, m) && m.time <= restore.time + 1e-6; ++i)
        restore.linear = m.linear;
    return true;
}

// Writes points (the last one only marks the end) as tempo markers, replacing the
// markers from the first point to rangeEnd and leaving the grid before and behind
// that range as it was. own: the items the map is made from.
// The first point may be moved to a bar line that is almost there, points is
// updated. Returns the number of markers written.
int writeTempoMap(std::vector<TempoPoint>& points, double beatQuarters, double rangeEnd,
                  const std::vector<MediaItem*>& own)
{
    TempoMarker restore;
    const bool restoreBehind = oldGridBehind(rangeEnd, own, restore);

    // Almost on a bar line: use it, and let the first beat absorb the difference.
    // The alternative is a bar of a few milliseconds.
    const double start = points.front().time;
    const double bar = std::max(0.0, nearestBarLine(start));
    if (start < 0 || std::abs(bar - start) <= 0.020)
    {
        const double quarters = points[0].quarters;
        const double beat = beatQuarters * (points[1].time - start) / quarters;
        // A constant map has one interval: only its first beat may differ
        if (points.size() == 2 && std::abs(bar - start) > 1e-7 && quarters > beatQuarters + 1e-6)
        {
            points[0].quarters = beatQuarters;
            points.insert(points.begin() + 1, {start + beat, quarters - beatQuarters});
        }
        points[0].time = bar;
    }
    const double rangeStart = std::min(start, points.front().time);

    // A ramp that ends inside or behind the range would change its slope
    TempoMarker rampStop, m;
    bool ramp = false;
    for (int i = 0; i < CountTempoTimeSigMarkers(nullptr) && readTempoMarker(i, m)
                    && m.time < rangeStart - 2 * kSameTime; ++i)
        ramp = m.linear && i + 1 < CountTempoTimeSigMarkers(nullptr);
    if (ramp)
    {
        rampStop.time = rangeStart - kSameTime;
        TimeMap_GetTimeSigAtTime(nullptr, rampStop.time, nullptr, nullptr, &rampStop.bpm);
    }

    // REAPER < 7.19 keeps later signature markers on "their" bar: when the bars
    // before them change, they move, and pull items and regions along. Take the
    // signatures away while the map is written.
    std::vector<TempoMarker> stripped;
    if (!g_reaperOptional.GetSetTempoTimeSigMarkerFlag)
        for (int i = 0; i < CountTempoTimeSigMarkers(nullptr); ++i)
            if (readTempoMarker(i, m) && m.num > 0 && m.time >= rangeEnd - kSameTime)
            {
                stripped.push_back(m);
                m.num = m.denom = 0;
                writeTempoMarker(i, m);
            }

    for (int i = CountTempoTimeSigMarkers(nullptr) - 1; i >= 0; --i)
        if (readTempoMarker(i, m) && m.time >= rangeStart - kSameTime && m.time < rangeEnd - kSameTime)
            DeleteTempoTimeSigMarker(nullptr, i);
    if (ramp)
        placeTempoMarker(rampStop);

    int index = -1;
    for (size_t i = 0; i + 1 < points.size(); ++i)
    {
        TempoMarker marker{points[i].time,
            std::clamp(pointBpm(points, i), ReaperActions::kMinBpm, ReaperActions::kMaxBpm),
            points[i].num, points[i].denom};
        index = placeTempoMarker(marker, i == 0 ? -1 : index + 1);
    }

    if (restoreBehind)
    {
        // A marker that is already there keeps its tempo and shape
        const int there = findTempoMarkerAt(restore.time, 1e-4);
        if (there >= 0 && readTempoMarker(there, m))
        {
            restore.time = m.time;
            restore.bpm = m.bpm;
            restore.linear = m.linear;
        }
        placeTempoMarker(restore);
    }
    for (const auto& s : stripped)
        placeTempoMarker(s);

    UpdateTimeline();
    return static_cast<int>(points.size()) - 1;
}

// Signature of a bar that is `quarters` long: the normal one if it is a whole
// number of normal bars, else its own.
void setBarSignature(TempoPoint& p, double quarters, int num, int denom)
{
    const double bars = quarters * denom / 4.0 / num;
    p.num = num;
    p.denom = denom;
    if (quarters <= 0 || (bars > 0.5 && std::abs(bars - std::round(bars)) < 1e-6))
        return;
    for (int d : {denom, 8, 16, 32})
    {
        const double own = quarters * d / 4.0;
        if (own > 0.5 && own < 64.5 && std::abs(own - std::round(own)) < 1e-6)
        {
            p.num = static_cast<int>(std::lround(own));
            p.denom = d;
            return;
        }
    }
}

// Constant grid through a downbeat, extended back over `pickup` quarters so that
// the beats before the downbeat are on it too.
std::vector<TempoPoint> constantTempoPoints(double downbeat, double pickup, double beatQuarters,
                                            double quarterBpm, int num, int denom)
{
    const double barQuarters = Meter::quartersPerBar(num, denom);
    const double quarter = 60.0 / quarterBpm;
    // Nothing is before 0. Beat by beat: what is left still covers every audible beat
    while (pickup > 1e-6 && downbeat - pickup * quarter < -0.25 * beatQuarters * quarter)
        pickup = std::max(0.0, pickup - beatQuarters);

    std::vector<TempoPoint> points;
    const double wholeBars = std::floor(pickup / barQuarters + 1e-6) * barQuarters;
    const double rest = pickup - wholeBars;
    if (rest > 1e-6)
    {
        TempoPoint p{downbeat - pickup * quarter, rest};
        setBarSignature(p, rest, num, denom);
        points.push_back(p);
    }
    points.push_back({downbeat - wholeBars * quarter, barQuarters, num, denom});
    points.push_back({points.back().time + barQuarters * quarter, 0.0});
    return points;
}

// Points of a variable tempo map. The tempo of a point is ALWAYS quarters /
// interval, so that the grid reaches the next point exactly there: dropping a
// point or folding its tempo by an octave would shift the grid for the rest of
// the map.
std::vector<TempoPoint> variableTempoPoints(const std::vector<Beat>& beats, const BeatData& data,
                                            bool perBar, double octave)
{
    const int num = data.timeSigNum, denom = data.timeSigDenom;
    const double perBeat = Meter::quartersPerBeat(denom) * octave;

    std::vector<TempoPoint> points;
    int curNum = 0, curDenom = 0;
    // sigBeats: beats until the next downbeat (0 = unknown), -1 = no bar starts here
    auto add = [&](double time, int beatsToNext, int sigBeats, bool pickup)
    {
        TempoPoint p{time, beatsToNext * perBeat};
        if (sigBeats >= 0)
        {
            // An octave slower, a normal bar is half of what the signature says
            setBarSignature(p, octave < 1.0 && !pickup ? 0.0 : sigBeats * perBeat, num, denom);
            if (p.num == curNum && p.denom == curDenom)
                p.num = p.denom = 0;
            else
            {
                curNum = p.num;
                curDenom = p.denom;
            }
        }
        points.push_back(p);
    };

    std::vector<size_t> bars;
    for (size_t i = 0; i < beats.size(); ++i)
        if (beats[i].downbeat)
            bars.push_back(i);

    if (perBar && !bars.empty())
    {
        if (bars.front() > 0)
        {
            const int n = stepsBetween(beats, 0, bars.front());
            add(beats.front().time, n, n, true);
        }
        for (size_t b = 0; b < bars.size(); ++b)
        {
            const bool lastBar = b + 1 == bars.size();
            const size_t to = lastBar ? beats.size() - 1 : bars[b + 1];
            if (to == bars[b])
                break;  // the last beat is a downbeat: it only ends the last bar
            const int n = stepsBetween(beats, bars[b], to);
            add(beats[bars[b]].time, n, lastBar ? 0 : n, false);
        }
    }
    else
    {
        size_t next = 0;
        for (size_t i = 0; i + 1 < beats.size(); ++i)
        {
            while (next < bars.size() && bars[next] <= i)
                ++next;
            int sigBeats = -1;
            if (i == 0 || beats[i].downbeat)
                sigBeats = next < bars.size() ? stepsBetween(beats, i, bars[next]) : 0;
            add(beats[i].time, beats[i].steps, sigBeats, i == 0 && !beats[i].downbeat);
        }
    }
    points.push_back({beats.back().time, 0.0});
    return points;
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

// Straight has one grid for the whole item, which only fits beats played at its
// tempo. Beats of a stretch in another tempo or at another metrical level (double
// time, 3 against 2) are left out: one grid step for each of them would stretch the
// audio there and move everything behind it. The beats at both ends of the stretch
// stay. If the tempo does not fit the beats at all (typed by the user), it is meant
// as the new tempo and every beat counts.
static BeatData beatsAtTempo(const BeatData& data, double interval)
{
    BeatData result = data;
    auto& beats = result.beats;
    std::sort(beats.begin(), beats.end());
    const std::vector<float> all = beats;
    auto atTempo = [&](size_t i)    // the gap behind beat i
    {
        return i + 1 < all.size()
            && std::abs((static_cast<double>(all[i + 1]) - all[i]) / interval - 1.0) <= 0.25;
    };
    beats.clear();
    for (size_t i = 0; i < all.size(); ++i)
        if (atTempo(i) || (i > 0 && atTempo(i - 1)))
            beats.push_back(all[i]);
    if (beats.size() * 4 < all.size())
        beats = all;
    return result;
}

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
    // All math below (target, Marker::dst) stays source-absolute, i.e. pos +
    // takeOffset; takeOffset is subtracted only when the marker is written.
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

    // Bars and Project grid follow the local tempo, Straight has one interval
    const bool oneGrid = quantize == kStraight || (quantize == kBars && data.downbeats.size() < 2);
    const auto beats = collectBeats(oneGrid && interval > 0 ? beatsAtTempo(data, interval) : data, map,
        quantize == kOff ? 0.001 : quantize == kStraight ? interval * 0.5 : -1.0);

    std::vector<double> target(beats.size());
    std::vector<size_t> bars;
    for (size_t i = 0; i < beats.size(); ++i)
    {
        target[i] = beats[i].src;
        if (beats[i].downbeat)
            bars.push_back(i);
    }

    if (quantize == kProjectGrid)
    {
        // Beat n of the item goes to beat n of the grid, counted from one anchor.
        // Snapping every beat to its nearest line instead would drop or double
        // beats as soon as the item has drifted half a beat from the grid.
        const auto audible = audibleBeats(data, map);
        double anchorSrc = params.anchorSrc, anchorTime = params.anchorTime;
        const double beatLen = (median > 0 ? median : interval) / playrate;
        if (anchorTime < 0 && !audible.empty())
        {
            const Beat& a = audible[firstDownbeat(audible)];
            anchorSrc = a.src;
            anchorTime = nearestBarLine(a.time);
            if (!a.downbeat)
            {
                GridLines lines(a.time, beatLen);
                anchorTime = lines.at(0);
            }
        }
        size_t anchor = 0;
        for (size_t i = 0; i < beats.size(); ++i)
            if (std::abs(beats[i].src - anchorSrc) < std::abs(beats[anchor].src - anchorSrc))
                anchor = i;

        GridLines lines(anchorTime, beatLen);
        std::vector<double> snapped(beats.size());  // project time
        snapped[anchor] = lines.at(0);
        // Beats nobody hears continue at the speed of the nearest audible segment:
        // whatever the grid does out there must not bend the edges of the item
        auto continued = [&](size_t i, size_t nearIdx, size_t farIdx)
        {
            const double speed = farIdx < beats.size() && isAudible(beats[farIdx], map) && isAudible(beats[nearIdx], map)
                ? (snapped[nearIdx] - snapped[farIdx]) / (beats[nearIdx].time - beats[farIdx].time) : 1.0;
            return snapped[nearIdx] + (beats[i].time - beats[nearIdx].time) * speed;
        };
        const auto steps = gridSteps(beats, median > 0 ? median : interval);
        const size_t none = beats.size();
        size_t edge = none, inner = none;
        double n = 0;
        for (size_t i = anchor + 1; i < beats.size(); ++i)
        {
            n += steps[i - 1];
            if (edge == none && beats[i].time > map.itemEnd() + kSameTime)
            {
                edge = i - 1;
                inner = i >= 2 ? i - 2 : none;
            }
            snapped[i] = edge == none ? lines.at(n) : continued(i, edge, inner);
        }
        n = 0;
        edge = inner = none;
        for (size_t i = anchor; i-- > 0;)
        {
            n -= steps[i];
            if (edge == none)
            {
                snapped[i] = lines.at(n);
                // Before the anchor the project may still run at another tempo
                const double ratio = (snapped[i + 1] - snapped[i]) / (beats[i + 1].time - beats[i].time);
                if (beats[i].time < map.itemStart() - kSameTime || ratio < 0.8 || ratio > 1.25)
                {
                    edge = i + 1;
                    inner = i + 2;
                }
            }
            if (edge != none)
                snapped[i] = continued(i, edge, inner);
        }
        for (size_t i = 0; i < beats.size(); ++i)
            target[i] = (snapped[i] - itemPos) * playrate + takeOffset;
    }
    else if (quantize == kBars && bars.size() >= 2)
    {
        // Downbeats are anchors, the beats between them are spaced evenly. The
        // number of beats comes from the bar itself - it need not match the
        // time signature (edited downbeats, irregular bars, compound meters).
        double firstInterval = 0, lastInterval = 0;
        for (size_t b = 0; b + 1 < bars.size(); ++b)
        {
            const size_t from = bars[b], to = bars[b + 1];
            const double perBeat = (beats[to].src - beats[from].src) / stepsBetween(beats, from, to);
            for (size_t i = from + 1; i < to; ++i)
                target[i] = target[i - 1] + beats[i - 1].steps * perBeat;
            if (b == 0) firstInterval = perBeat;
            lastInterval = perBeat;
        }
        // Pickup and the bar after the last downbeat continue their neighbour
        for (size_t i = bars.front(); i-- > 0;)
            target[i] = target[i + 1] - beats[i].steps * firstInterval;
        for (size_t i = bars.back() + 1; i < beats.size(); ++i)
            target[i] = target[i - 1] + beats[i - 1].steps * lastInterval;
    }
    else if (quantize == kStraight || quantize == kBars)
    {
        // One continuous mathematical grid. Beats get their grid index by local
        // gap rounding (no drift). The anchor is the first AUDIBLE marker, so
        // the audible part of a trimmed item starts where it was.
        size_t anchor = beats.size();
        for (size_t i = 0; i < beats.size(); ++i)
        {
            if (params.downbeatsOnly && !beats[i].downbeat)
                continue;
            if (anchor == beats.size() || beats[anchor].src < takeOffset - 0.001)
                anchor = i;
        }
        // moved: how far the last beat is from where it was. Across a long stretch
        // without beats at this tempo the grid line is taken that keeps the audio
        // behind it nearest to its place: whole beats fit exactly, anything else
        // is spread over the stretch.
        auto gridBeats = [&](double gap, double moved)
        {
            const double n = gap / interval;
            return std::max(1.0, std::round(n >= 8 ? n - moved / interval : n));
        };
        for (size_t i = anchor + 1; i < beats.size(); ++i)
            target[i] = target[i - 1]
                + interval * gridBeats(beats[i].src - beats[i - 1].src, target[i - 1] - beats[i - 1].src);
        for (size_t i = std::min(anchor, beats.size()); i-- > 0 && anchor < beats.size();)
            target[i] = target[i + 1]
                - interval * gridBeats(beats[i + 1].src - beats[i].src, beats[i + 1].src - target[i + 1]);
    }

    struct Marker { double src, dst; };
    std::vector<Marker> markers;
    markers.reserve(beats.size());
    for (size_t i = 0; i < beats.size(); ++i)
    {
        if (params.downbeatsOnly && !beats[i].downbeat)
            continue;
        const double src = beats[i].src;
        const double dst = quantize == kOff
            ? src : src + std::clamp(params.strength, 0.0, 1.0) * (target[i] - src);

        // Two markers on one destination would create a 0.00x ratio: keep the
        // better match
        if (!markers.empty() && dst - markers.back().dst < 0.005)
        {
            if (std::abs(dst - src) < std::abs(markers.back().dst - markers.back().src)
                && (markers.size() < 2 || dst - markers[markers.size() - 2].dst >= 0.005))
                markers.back() = {src, dst};
            continue;
        }
        markers.push_back({src, dst});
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
    const double octave = Meter::octaveFactor(bpm, data.beats);
    const double beatQuarters = Meter::quartersPerBeat(data.timeSigDenom) * octave;
    const double quarterBpm = Meter::toQuarterBpm(bpm, data.timeSigDenom) * map.playrate();
    std::vector<TempoPoint> points;
    // Less than a bar without a downbeat: a constant grid continues to the next one
    const int toDownbeat = beats.front().toDownbeat;
    if (mode != kConstant && beats.size() >= 2 && toDownbeat == 0)
        points = variableTempoPoints(beats, data, mode == kVariableBars, octave);
    if (points.size() < 2)
    {
        const size_t down = firstDownbeat(beats);
        points = constantTempoPoints(
            beats[down].time + toDownbeat * beatQuarters * 60.0 / quarterBpm,
            (stepsBetween(beats, 0, down) + toDownbeat) * beatQuarters, beatQuarters,
            quarterBpm, data.timeSigNum, data.timeSigDenom);
    }
    if (!validPoints(points))
        return -1;

    // The map covers the audible beats, the last one with its full length
    double lastBeat = beatQuarters * 60.0 / quarterBpm;
    if (beats.size() >= 2)
        lastBeat = (beats.back().time - beats[beats.size() - 2].time) / beats[beats.size() - 2].steps;

    Undo_BeginBlock2(nullptr);
    int count = 0;
    {
        RefreshGuard refreshGuard;

        // The analysed item stays locked to time for good: its audio defines
        // the grid, so later tempo edits must not stretch it.
        SetMediaItemInfo_Value(item, "C_BEATATTACHMODE", 0);
        TimebaseGuard timebaseGuard;
        count = writeTempoMap(points, beatQuarters, beats.back().time + lastBeat, {item});
    }

    char label[64];
    snprintf(label, sizeof(label), "ReaBeat: Insert %d tempo marker%s", count, count == 1 ? "" : "s");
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
            if (!beats.empty())
            {
                const double down = beats[firstDownbeat(beats)].time;
                const double beatLen = 60.0 / targetQuarterBpm;
                double bar = nearestBarLine(down);
                double pos = map.itemStart() + (bar - down);
                if (pos < 0 && pos > -0.25 * beatLen)
                {
                    // The item cannot start before 0. A few ms are lead-in: cut
                    // them. Stretch marker positions count from the item start,
                    // so with markers the small offset is accepted instead.
                    if (GetTakeNumStretchMarkers(take) == 0)
                    {
                        SetMediaItemTakeInfo_Value(take, "D_STARTOFFS",
                            GetMediaItemTakeInfo_Value(take, "D_STARTOFFS") - pos * rate);
                        SetMediaItemInfo_Value(item, "D_LENGTH",
                            GetMediaItemInfo_Value(item, "D_LENGTH") + pos);
                    }
                    pos = 0;
                }
                for (int m = measureAt(bar + 1e-4), i = 0; pos < 0 && i < 64; ++i)
                    pos = map.itemStart() + (barLineTime(++m) - down);
                SetMediaItemInfo_Value(item, "D_POSITION", pos);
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
    const auto beats = audibleBeats(data, SourceMap(take, item, true));

    // The grid gets the reference's EFFECTIVE tempo (detected tempo scaled by
    // its playrate) and the slave must be played at that same tempo
    const double effectiveBpm = ref.tempo * refMap.playrate();
    const double rate = effectiveBpm / bpm;
    if (refBeats.empty() || beats.empty() || rate < 0.25 || rate > 4.0)
        return 0;

    const size_t refDown = firstDownbeat(refBeats), down = firstDownbeat(beats);
    const double downTime = refBeats[refDown].time;
    const double quarterBpm = Meter::toQuarterBpm(effectiveBpm, ref.timeSigDenom);
    const double beatLen = 60.0 / effectiveBpm;
    const double barLen = Meter::quartersPerBar(ref.timeSigNum, ref.timeSigDenom) * 60.0 / quarterBpm;

    // Beats before the common downbeat and behind it, counted in displayed beats
    const double refOctave = Meter::octaveFactor(ref.tempo, ref.beats);
    const double octave = Meter::octaveFactor(bpm, data.beats);
    const double pickup = std::max(stepsBetween(refBeats, 0, refDown) * refOctave,
                                   stepsBetween(beats, 0, down) * octave);
    auto gridBeatsBehind = [](const std::vector<Beat>& all, size_t from, const BeatData& source)
    {
        const auto steps = gridSteps(all, Meter::medianInterval(source.beats));
        double n = 1;
        for (size_t i = from; i < steps.size(); ++i)
            n += steps[i];
        return n;
    };
    const double behind = std::max(gridBeatsBehind(refBeats, refDown, ref) * refOctave,
                                   gridBeatsBehind(beats, down, data) * octave);

    const double quartersPerBeat = Meter::quartersPerBeat(ref.timeSigDenom);
    auto points = constantTempoPoints(downTime, pickup * quartersPerBeat, quartersPerBeat, quarterBpm,
                                      ref.timeSigNum, ref.timeSigDenom);
    if (!validPoints(points))
        return 0;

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

        // Slave position that puts its first downbeat on the reference's. The item
        // cannot start before 0: a small deficit is left to the stretch markers,
        // a larger one means starting whole bars later.
        double pos = downTime - (beats[down].src - GetMediaItemTakeInfo_Value(take, "D_STARTOFFS")) / rate;
        int barsLater = 0;
        if (pos < 0 && pos > -0.25 * beatLen)
            pos = 0;
        for (; pos < 0; ++barsLater)
            pos += barLen;

        const bool downbeatFirst = std::abs(points.front().time - downTime) < 1e-9;
        writeTempoMap(points, quartersPerBeat, downTime + behind * beatLen + barsLater * barLen,
                      {refItem, item});

        SetMediaItemTakeInfo_Value(take, "D_PLAYRATE", rate);
        SetMediaItemTakeInfo_Value(take, "B_PPITCH", 1.0);
        if (oldRate > 0)
            SetMediaItemInfo_Value(item, "D_LENGTH", oldLen * oldRate / rate);
        SetMediaItemInfo_Value(item, "D_POSITION", pos);
        UpdateItemInProject(item);

        // Both items count their beats from the common downbeat. Without markers on
        // the reference its natural timing would drift against the regular grid.
        StretchParams params;
        params.quantize = kProjectGrid;
        params.anchorTime = downbeatFirst ? points.front().time : downTime;
        params.anchorSrc = refBeats[refDown].src;
        params.bpm = ref.tempo;
        insertStretchMarkers(refTake, refItem, ref, params);

        if (barsLater > 0)
            params.anchorTime = downTime + barsLater * barLen;
        params.anchorSrc = beats[down].src;
        params.bpm = bpm;
        count = insertStretchMarkers(take, item, data, params);
    }

    char label[64];
    snprintf(label, sizeof(label), "ReaBeat: Sync to reference (%.1f BPM)", quarterBpm);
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
    auto beats = audibleBeats(data, map, kMinBeatGap);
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
        if (!midiItem && track)
            DeleteTrack(track);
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

    if (count == 0)
    {
        Undo_EndBlock2(nullptr, "", 0);  // nothing changed: no undo point
        return 0;
    }
    char label[64];
    snprintf(label, sizeof(label), "ReaBeat: MIDI click track (%d notes)", count);
    Undo_EndBlock2(nullptr, label, -1);
    return count;
}

// ============================================================
//  Project tempo
// ============================================================

bool ReaperActions::hasTempoMap()
{
    TempoMarker m;
    const int n = CountTempoTimeSigMarkers(nullptr);
    return n > 1 || (n == 1 && readTempoMarker(0, m) && m.time > kSameTime);
}

bool ReaperActions::setSessionTempo(double quarterBpm)
{
    // With a tempo map SetCurrentBPM changes or INSERTS a marker at the edit
    // cursor - never what "set the session tempo" means.
    if (!(quarterBpm >= kMinBpm && quarterBpm <= kMaxBpm) || hasTempoMap())
        return false;

    Undo_BeginBlock2(nullptr);
    {
        RefreshGuard refreshGuard;
        TimebaseGuard timebaseGuard;
        TempoMarker m;
        if (CountTempoTimeSigMarkers(nullptr) == 1 && readTempoMarker(0, m))
        {
            m.bpm = quarterBpm;
            writeTempoMarker(0, m);
        }
        else
            SetCurrentBPM(nullptr, quarterBpm, true);
    }
    Undo_EndBlock2(nullptr, "ReaBeat: Set project tempo", -1);
    return true;
}

double ReaperActions::getProjectBpm()
{
    double bpm = 0;
    double bpi = 0;
    GetProjectTimeSignature2(nullptr, &bpm, &bpi);
    return bpm;
}

double ReaperActions::projectBpmForItem(MediaItem_Take* take, MediaItem* item, const BeatData& data)
{
    if (!take || !item)
        return getProjectBpm();
    const auto beats = audibleBeats(data, SourceMap(take, item));
    // A map made from this item starts at its first beat, not at the item edge
    const double t = beats.empty() ? GetMediaItemInfo_Value(item, "D_POSITION")
                                   : beats[firstDownbeat(beats)].time;
    double bpm = 0;
    TimeMap_GetTimeSigAtTime(nullptr, t + 1e-4, nullptr, nullptr, &bpm);
    return bpm > 0 ? bpm : getProjectBpm();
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
