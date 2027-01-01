#include "ReaperActions.h"
#include "Companions.h"
#include "Meter.h"
#include "ReaperOptional.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <optional>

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
    static bool read(const char* name, int& value)
    {
        int size = 0;
        const int offs = g_reaperOptional.projectconfig_var_getoffs ? g_reaperOptional.projectconfig_var_getoffs(name, &size) : 0;
        if (!offs || size != static_cast<int>(sizeof(int)) || !g_reaperOptional.projectconfig_var_addr)
            return false;
        value = *static_cast<const int*>(g_reaperOptional.projectconfig_var_addr(nullptr, offs));
        return true;
    }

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
// "time"; only the MIDI items that belong to the grid follow it (planMidi), and the
// automation of tracks that have nothing else. Putting the settings back moves nothing
// (tested in REAPER 7.0 and 7.79 for every combination of project, track and item
// timebase).
class TimebaseGuard
{
public:
    explicit TimebaseGuard(const MidiPlan& plan) : objects_("itemtimelock", 0), tempoEnvelope_("tempoenvtimelock", 0)
    {
        const int n = CountMediaItems(nullptr);
        for (int i = 0; i < n; ++i)
        {
            auto* item = GetMediaItem(nullptr, i);
            auto* take = item ? GetActiveTake(item) : nullptr;
            if (!take)
                continue;
            const double mode = GetMediaItemInfo_Value(item, "C_BEATATTACHMODE");
            // 2 ("beats, position only") stays if the user gave it to this item
            const double wanted = !plan.isFollowing(item) ? 0 : mode > 0 ? mode : 1;
            if (mode == wanted)
                continue;
            items_.push_back({item, mode, GetMediaItemInfo_Value(item, "C_AUTOSTRETCH")});
            SetMediaItemInfo_Value(item, "C_BEATATTACHMODE", wanted);
        }

        for (int i = -1; i < CountTracks(nullptr); ++i)
        {
            auto* track = i < 0 ? GetMasterTrack(nullptr) : GetTrack(nullptr, i);
            const double mode = track ? GetMediaTrackInfo_Value(track, "C_BEATATTACHMODE") : 0;
            const double wanted = track && plan.isFollowing(track) ? 1 : 0;
            if (mode == wanted || (mode < 0 && wanted == 0))
                continue;
            tracks_.push_back({track, mode});
            SetMediaTrackInfo_Value(track, "C_BEATATTACHMODE", wanted);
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

// The same rule as in the window (SourceRange::inside)
bool isAudible(const Beat& b, const SourceMap& map)
{
    return b.src >= map.toSource(map.itemStart()) - kJustBefore && b.time <= map.itemEnd() + kSameTime;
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

// Bar number as the ruler shows it, with the measure offset of the project settings.
std::optional<int> barNumber(double barLine)
{
    char text[64] = {};
    format_timestr_pos(barLine + 1e-4, text, sizeof(text), 2);  // measures.beats
    char* end = nullptr;
    const long number = std::strtol(text, &end, 10);
    if (end == text || *end != '.')
        return std::nullopt;
    return static_cast<int>(number);
}

// The beat lines of the project grid, numbered from an anchor, with the spacing
// nearest to the material's own beat: half or quarter beats when the project runs
// an octave slower, every 2nd / 4th line when it runs faster. They come from
// REAPER's tempo map, so they follow every tempo change, also inside a bar.
class GridLines
{
public:
    // times: where beats of that spacing play. The project tempo and meter are taken there:
    // at the anchor they may be those of a single odd beat, or of an intro tapped 3 against 2.
    GridLines(double anchor, double beatLen, const std::vector<double>& times)
    {
        const int m = measureAt(anchor + 1e-6);
        int num = 4, denom = 4;
        double bpm = 120;
        TimeMap_GetTimeSigAtTime(nullptr, (times.empty() ? anchor : times[times.size() / 2]) + 1e-6,
                                 &num, &denom, &bpm);
        std::vector<double> tempos;
        for (double t : times)
        {
            TimeMap_GetTimeSigAtTime(nullptr, t + 1e-6, nullptr, nullptr, &bpm);
            tempos.push_back(bpm);
        }
        if (!tempos.empty())
            bpm = lowerMedian(tempos);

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

        typicalLength_ = lineQuarters_ * stride_ * 60.0 / bpm;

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

    // The place of a project time, searched from a place near it
    double placeOf(double time, double from)
    {
        long n = static_cast<long>(std::floor(from));
        while (line(n) > time) --n;
        while (line(n + 1) <= time) ++n;
        return static_cast<double>(n) + (time - line(n)) / (line(n + 1) - line(n));
    }

    // Between two lines, where the steady beats are
    double typicalLength() const { return typicalLength_; }

    bool isBar(long n)
    {
        const double t = line(n);
        return std::abs(nearestBarLine(t) - t) < 1e-6;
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
    double lineQuarters_ = 1, typicalLength_ = 1;
    int firstMeasure_ = 0, nextMeasure_ = 0;
};

// ============================================================
//  Counting grid beats
// ============================================================

// Two spacings belong to the same tempo when they are at most a quarter apart.
constexpr double kSameTempo = 1.25;

// Fewer downbeats than this behind a run at another tempo do not tell where the bars are.
constexpr size_t kMinDowns = 4;
// Grid beats the audio may be moved for the sake of the bars, all runs together.
constexpr double kMaxAhead = 1.5;

bool sameTempo(double ratio) { return ratio * kSameTempo > 1.0 && ratio < kSameTempo; }

// The spacing most beats of an item have, whatever level or other tempo parts of it
// are tapped in. It is a middle value, so a slow drift is centred on it. bpm: the
// tempo shown to the user; it decides, unless it does not fit the beats.
double usualInterval(const std::vector<Beat>& beats, double median, double bpm)
{
    if (beats.size() < 2 || median <= 0)
        return median;
    std::vector<double> octaves;    // all gaps, folded to one octave around the median
    for (size_t i = 0; i + 1 < beats.size(); ++i)
    {
        const double o = std::log2((beats[i + 1].src - beats[i].src) / median);
        octaves.push_back(o - std::round(o));
    }
    std::sort(octaves.begin(), octaves.end());
    const size_t n = octaves.size();
    auto unrolled = [&](size_t i) { return i < n ? octaves[i] : octaves[i - n] + 1.0; };
    const double width = 2 * std::log2(kSameTempo);
    size_t from = 0, count = 0;
    for (size_t i = 0, end = 0; i < n; ++i)
    {
        while (end < i + n && unrolled(end) - unrolled(i) <= width) ++end;
        if (end - i > count)
        {
            from = i;
            count = end - i;
        }
    }
    double centre = unrolled(from + (count - 1) / 2);
    if (bpm > 0)
    {
        const double shown = std::log2(60.0 / bpm / median);
        const auto fits = std::count_if(octaves.begin(), octaves.end(), [&](double o)
        {
            return std::abs(o - shown - std::round(o - shown)) < width / 2;
        });
        if (static_cast<size_t>(fits) * 4 >= n)
            centre = shown;
    }
    for (int pass = 0; pass < 3; ++pass)    // two tempos may share the first window
    {
        std::vector<double> members;
        for (double o : octaves)
        {
            const double d = o - centre - std::round(o - centre);
            if (std::abs(d) < width / 2)
                members.push_back(d);
        }
        centre += lowerMedian(members);
    }
    double interval = median * std::exp2(centre - std::round(centre));
    if (bpm > 0)
    {
        // Of two levels that are both common, the one shown to the user is the beat
        const double shown = interval * std::exp2(std::round(std::log2(60.0 / bpm / interval)));
        const auto there = std::count_if(beats.begin() + 1, beats.end(), [&](const Beat& b)
        {
            return sameTempo((b.src - (&b - 1)->src) / shown);
        });
        if (static_cast<size_t>(there) * 4 >= n)
            interval = shown;
    }
    return interval;
}

// The beats that take part in conforming to a grid, and their places on it.
struct Pulse
{
    std::vector<Beat> beats;
    std::vector<double> place;      // in grid beats, counted from the pin or first beat
    size_t pin = 0;
    double interval = 0;
};

// A stretch of `total` grid beats gets a whole number of them. ahead: how many grid
// beats too many were counted before. It decides when the remainder is about half a
// beat, and in a long stretch part of it is made good, unnoticeably.
double wholeBeats(double total, double ahead)
{
    double n = std::round(total);
    if (total >= 8)
        n = std::round(total - std::clamp(ahead, -0.05 * total, 0.05 * total));
    else if (std::abs(total - std::floor(total) - 0.5) < 0.2)
    {
        const double less = std::floor(total) - total + ahead, more = less + 1.0;
        if (std::abs(std::abs(less) - std::abs(more)) > 1e-6)
            n = std::abs(less) < std::abs(more) ? std::floor(total) : std::ceil(total);
    }
    return std::max(1.0, n);
}

// The one rule for Straight, Project grid and Sync: beats at the item's tempo go to
// grid beats, one by one. A run at another tempo (3 against 2, a fill, a rubato) is
// not forced onto the grid. Only its ends are kept, a whole number of grid beats
// apart, so it keeps its speed but for a remainder of about half a beat at most.
//
// What counts as the item's tempo is fixed: `interval`, give or take a quarter. A
// reference that follows the beats could walk away from it, an octave in the worst
// case. Within that range the count follows a drift (fixedTempo: it does not).
//
// Half and quarter beats are the same tempo at another metrical level. They stay on
// the grid as subdivisions, unless fixedTempo.
// pin: this beat is kept in any case, and the count starts there.
// grid: the grid the pin is on at place 0. A run ends at the line nearest to where the
// audio gets at the speed it had before the run. In a project of one tempo that is the
// same as counting; on a tempo map that follows the item, runs stay where they are.
// isBar: is there a bar line at a place? With it a run may end one line earlier or later,
// if that puts the downbeats behind it on bar lines.
constexpr size_t kNoPin = static_cast<size_t>(-1);

Pulse countPulse(const std::vector<Beat>& all, double interval, bool fixedTempo,
                 size_t pin = kNoPin, GridLines* grid = nullptr,
                 const std::function<bool(long)>& isBar = {})
{
    Pulse out;
    out.interval = interval;
    const size_t n = all.empty() ? 0 : all.size() - 1;
    if (n == 0 || interval <= 0)
    {
        out.beats = all;
        out.place.assign(all.size(), 0.0);
        return out;
    }
    auto gap = [&](size_t i) { return all[i + 1].src - all[i].src; };

    // Length of a grid beat at every gap: the mean of the beats around it that are at
    // the item's tempo
    std::vector<double> sum{0.0};
    std::vector<size_t> before(n);
    for (size_t i = 0; i < n; ++i)
    {
        before[i] = sum.size() - 1;
        if (sameTempo(gap(i) / interval))
            sum.push_back(sum.back() + gap(i));
    }
    std::vector<double> units(n);   // every gap in grid beats
    for (size_t i = 0; i < n; ++i)
    {
        const size_t from = before[i] > 16 ? before[i] - 16 : 0;
        const size_t to = std::min(sum.size() - 1, before[i] + 16);
        units[i] = gap(i) / (!fixedTempo && to > from
            ? (sum[to] - sum[from]) / static_cast<double>(to - from) : interval);
    }

    enum class Kind { beat, part, off };
    std::vector<Kind> kind(n, Kind::off);
    std::vector<double> steps = units;
    for (size_t i = 0; i < n; ++i)
    {
        const double whole = std::round(units[i]);
        const double level = std::round(std::log2(units[i]));
        if (sameTempo(gap(i) / interval) || (whole >= 2 && std::abs(units[i] - whole) <= 0.2))
        {
            kind[i] = Kind::beat;
            steps[i] = std::max(1.0, whole);
        }
        else if (!fixedTempo && (level == -1 || level == -2)
                 && std::abs(std::log2(units[i]) - level) < 0.2)
        {
            kind[i] = Kind::part;
            steps[i] = std::exp2(level);
        }
    }

    // A few half beats or beats inside a run at another tempo are chance
    struct Segment { size_t from, to; Kind kind; };
    auto segments = [&]
    {
        std::vector<Segment> s;
        for (size_t i = 0; i < n; ++i)
        {
            if (s.empty() || s.back().kind != kind[i] || i == pin)
                s.push_back({i, i, kind[i]});
            s.back().to = i + 1;
        }
        return s;
    };
    for (int pass = 0; pass < 2; ++pass)
        for (Kind chance : {Kind::part, Kind::beat})
        {
            const auto s = segments();
            for (size_t k = 0; k < s.size(); ++k)
            {
                const bool prev = k > 0 && s[k - 1].kind == Kind::off;
                const bool next = k + 1 < s.size() && s[k + 1].kind == Kind::off;
                double length = 0;
                for (size_t i = s[k].from; i < s[k].to; ++i) length += steps[i];
                if (s[k].kind == chance && (chance == Kind::part ? (prev || next) && s[k].to - s[k].from < 8
                                                                 : prev && next && length < 3))
                    for (size_t i = s[k].from; i < s[k].to; ++i)
                    {
                        kind[i] = Kind::off;
                        steps[i] = units[i];
                    }
            }
        }

    // Next to nothing at the item's tempo: every beat counts
    size_t fitting = 0;
    for (size_t i = 0; i <= n; ++i)
        fitting += (i < n && kind[i] != Kind::off) || (i > 0 && kind[i - 1] != Kind::off);
    if (fitting * 4 < all.size())
        for (size_t i = 0; i < n; ++i)
        {
            kind[i] = Kind::beat;
            steps[i] = fixedTempo ? std::max(1.0, std::round(units[i])) : all[i].steps;
        }

    const size_t start = pin == kNoPin ? 0 : pin;
    std::vector<double> place(n + 1, 0.0);
    std::vector<bool> kept(n + 1, false);
    kept[start] = pin != kNoPin || kind[0] != Kind::off;

    // Grid beats from beat a to beat b, before rounding
    auto runLength = [&](size_t a, size_t b, double counted)
    {
        if (!grid)
            return counted;
        // The speed so far: over the last 16 gaps at the item's tempo. Not over the runs
        // in between, or one remainder would add to the next
        double played = 0, source = 0;
        const double from = grid->at(place[a]);
        for (size_t i = a, seen = 0; i != start && seen < 16;)
        {
            const size_t k = i > start ? i - 1 : i;     // the gap towards the start
            const size_t next = i > start ? i - 1 : i + 1;
            if (kind[k] == Kind::beat && steps[k] == 1)
            {
                played += std::abs(grid->at(place[i]) - grid->at(place[next]));
                source += gap(k);
                ++seen;
            }
            i = next;
        }
        const double speed = source > 0 ? played / source : grid->typicalLength() / interval;
        return std::abs(grid->placeOf(from + (all[b].src - all[a].src) * speed, place[a]) - place[a]);
    };
    // Grid beats for a run from beat a to beat b: `nearest`, or one less or more if most
    // of the downbeats up to the next run are on bar lines then, and not with `nearest`.
    // The run is stretched no further than wholeBeats does it, and several runs in a row
    // do not add up: the audio never gets more than kMaxAhead beats away.
    auto toBar = [&](size_t a, size_t b, double total, double nearest, double ahead)
    {
        const bool forward = b > a;
        const double sign = forward ? 1.0 : -1.0;
        std::vector<double> downs;      // their places, relative to b
        double rel = 0, parts = 0;
        for (size_t i = b;; i = forward ? i + 1 : i - 1)
        {
            const bool end = i == (forward ? n : 0);
            const size_t next = forward ? i : i - 1;    // gap
            if (parts > 0 && (end || kind[next] != Kind::part))
            {
                rel += wholeBeats(parts, 0);
                parts = 0;
            }
            if (all[i].downbeat && parts == 0)
                downs.push_back(sign * rel);
            if (end || kind[next] == Kind::off)
                break;
            (kind[next] == Kind::part ? parts : rel) += steps[next];
        }
        auto onBars = [&](double count)
        {
            return std::count_if(downs.begin(), downs.end(), [&](double d)
            {
                const double at = place[a] + sign * count + d;
                return std::abs(at - std::round(at)) < 0.01 && isBar(std::lround(at));
            });
        };
        const auto half = static_cast<long>(downs.size() / 2);
        if (downs.size() < kMinDowns || onBars(nearest) > half)
            return nearest;
        const double limit = total < 8 ? 0.7 : 0.5 + 0.05 * total;
        for (double count : {nearest - 1, nearest + 1})
            if (count >= 1 && std::abs(count - total) < limit
                && std::abs(ahead + count - total) < kMaxAhead && onBars(count) > half)
                return count;
        return nearest;
    };
    auto layOut = [&](const Segment& run, bool forward, double& ahead)
    {
        const double sign = forward ? 1.0 : -1.0;
        const size_t a = forward ? run.from : run.to, b = forward ? run.to : run.from;
        auto step = [&](size_t k) { return forward ? a + k : a - k; };
        double counted = 0;
        for (size_t i = run.from; i < run.to; ++i) counted += steps[i];

        double scale = 1.0;
        const bool open = b == (forward ? n : 0) || (a == 0 && !kept[0]);
        if (run.kind != Kind::beat)
        {
            // At the ends of the item there is no beat to come back to the grid for
            const double total = runLength(a, b, counted);
            double count = open ? total : wholeBeats(total, ahead);
            if (isBar && !open && run.kind == Kind::off)
                count = toBar(a, b, total, count, ahead);
            ahead += count - total;
            scale = count / counted;
        }
        for (size_t k = 1; k <= run.to - run.from; ++k)
        {
            const size_t gapIndex = forward ? step(k) - 1 : step(k);
            double count = steps[gapIndex] * scale;
            if (run.kind == Kind::beat)
            {
                double total = units[gapIndex];
                if (count > 1)
                {
                    total = grid ? runLength(step(k - 1), step(k), total) : total;
                    if (grid || count >= 8)
                        count = wholeBeats(total, ahead);
                }
                if (fixedTempo)
                    ahead += count - total;
            }
            place[step(k)] = place[step(k - 1)] + sign * count;
            kept[step(k)] = run.kind != Kind::off;
        }
        if (run.kind == Kind::off)
            kept[b] = !open || !fixedTempo || (a == 0 && b < n);
    };
    const auto runs = segments();
    double ahead = 0;
    for (const auto& run : runs)
        if (run.from >= start)
            layOut(run, true, ahead);
    ahead = 0;
    for (size_t k = runs.size(); k-- > 0;)
        if (runs[k].to <= start)
            layOut(runs[k], false, ahead);

    for (size_t i = 0; i <= n; ++i)
        if (kept[i])
        {
            if (i == pin)
                out.pin = out.beats.size();
            out.beats.push_back(all[i]);
            out.place.push_back(place[i]);
        }
    return out;
}

size_t beatAt(const std::vector<Beat>& beats, double src)
{
    size_t best = 0;
    for (size_t i = 0; i < beats.size(); ++i)
        if (std::abs(beats[i].src - src) < std::abs(beats[best].src - src))
            best = i;
    return best;
}

// A project that already has a bar line at every downbeat of the item was mapped from
// it. Then the downbeats stay, whatever the beats between them look like: the map may
// have spread them evenly over an odd bar. Empty if this is not such a project.
Pulse followedPulse(const std::vector<Beat>& beats, const SourceMap& map, size_t pin, double interval,
                    GridLines& grid)
{
    std::vector<size_t> downs;
    size_t onBars = 0;
    for (size_t i = 0; i < beats.size(); ++i)
        if (beats[i].downbeat && isAudible(beats[i], map))
        {
            downs.push_back(i);
            onBars += std::abs(nearestBarLine(beats[i].time) - beats[i].time) < 0.002;
        }
    // The first one may have been moved to a bar line next to it
    if (downs.size() < 4 || onBars + 1 < downs.size())
        return {};

    Pulse out;
    out.interval = interval;
    std::vector<double> place(beats.size());
    std::vector<bool> kept(beats.size(), true);
    for (size_t d : downs)
        place[d] = std::round(grid.placeOf(beats[d].time, d == downs.front() ? 0.0 : place[downs.front()]));
    for (size_t k = 0; k + 1 < downs.size(); ++k)
    {
        const size_t from = downs[k], to = downs[k + 1];
        const double lines = place[to] - place[from];
        if (lines < 1)
            return {};
        const bool fits = stepsBetween(beats, from, to) == std::lround(lines);
        for (size_t i = from + 1; i < to; ++i)
        {
            place[i] = place[i - 1] + beats[i - 1].steps;
            kept[i] = fits;
        }
    }
    for (size_t i = downs.front(); i-- > 0;)
        place[i] = place[i + 1] - beats[i].steps;
    for (size_t i = downs.back() + 1; i < beats.size(); ++i)
        place[i] = place[i - 1] + beats[i - 1].steps;
    for (size_t i = 0; i < beats.size(); ++i)
        if (kept[i])
        {
            if (i == pin)
                out.pin = out.beats.size();
            out.beats.push_back(beats[i]);
            out.place.push_back(place[i]);
        }
    return out;
}

// Where beat `first` would be if it were as regular as the ones behind it, relative
// to where it is. A grid that hangs on one beat inherits its error; this takes it out.
// Follows the local tempo (Theil-Sen line through up to 16 beats).
double timingError(const Pulse& pulse, size_t first)
{
    std::vector<double> x, y, slopes, at0;
    for (size_t i = first; i < pulse.beats.size() && x.size() < 16; ++i)
    {
        x.push_back(pulse.place[i] - pulse.place[first]);
        y.push_back(pulse.beats[i].src - pulse.beats[first].src);
        const size_t k = x.size() - 1;
        // A run at another tempo tells nothing about this beat
        if (k > 0 && std::abs((y[k] - y[k - 1]) / pulse.interval - (x[k] - x[k - 1])) > 0.3 * (x[k] - x[k - 1]))
        {
            x.pop_back();
            y.pop_back();
            break;
        }
    }
    if (x.size() < 5)
        return 0.0;
    for (size_t i = 0; i < x.size(); ++i)
        for (size_t k = 0; k < i; ++k)
            slopes.push_back((y[i] - y[k]) / (x[i] - x[k]));
    const double slope = lowerMedian(slopes);
    for (size_t i = 0; i < x.size(); ++i)
        at0.push_back(y[i] - slope * x[i]);
    return lowerMedian(at0);
}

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

// Is there anything behind `rangeEnd` that needs the old grid: a tempo marker or an item?
// own: the items a map is made from. nextSignature gets the next marker with a signature.
bool usedBehind(double rangeEnd, const std::vector<MediaItem*>& own, TempoMarker* nextSignatureOut = nullptr)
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
    if (nextSignatureOut)
        *nextSignatureOut = nextSignature;
    return protect;
}

// The marker that makes the project behind `rangeEnd` keep its old bar lines,
// tempo and meter. Must be called before anything is changed. false = nothing is
// there to protect (the new tempo simply continues), or the next marker with a
// signature starts its own bar right there.
bool oldGridBehind(double rangeEnd, const std::vector<MediaItem*>& own, TempoMarker& restore)
{
    const int markers = CountTempoTimeSigMarkers(nullptr);
    TempoMarker m, nextSignature;
    if (!usedBehind(rangeEnd, own, &nextSignature))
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
// that range as it was. own: the items the map is made from, firstBeat: of the first one.
// The first point may be moved to a bar line that is almost there, points is
// updated. Returns the number of markers written.
int writeTempoMap(std::vector<TempoPoint>& points, double beatQuarters, double rangeEnd,
                  const std::vector<MediaItem*>& own, double firstBeat)
{
    TempoMarker restore;
    const bool restoreBehind = oldGridBehind(rangeEnd, own, restore);

    // Almost on a bar line: use it, and let the first beat absorb the difference.
    // The alternative is a bar of a few milliseconds.
    const double start = points.front().time;
    const double bar = std::max(0.0, nearestBarLine(start));
    // Just before the item (kJustBefore): the bar line the item starts on stays
    const double itemStart = GetMediaItemInfo_Value(own.front(), "D_POSITION");
    const bool beforeItem = firstBeat < itemStart - kSameTime;
    if (start < 0 || std::abs(bar - start) <= 0.020
        || (beforeItem && bar >= start && bar <= itemStart + kSameTime
            && bar - start <= itemStart - firstBeat + 0.020))
    {
        const double quarters = points[0].quarters;
        const double beat = beatQuarters * (points[1].time - start) / quarters;
        // A constant map has one interval: only its first beat may differ. So it is with a first
        // beat before the item: the others, which can be heard, are exactly on the grid
        if ((points.size() == 2 || beforeItem) && std::abs(bar - start) > 1e-7 && quarters > beatQuarters + 1e-6)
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

// Bars of the item in the project. factor: grid beats per detected beat. The user may
// see half or twice the beat rate, but every downbeat stays on a bar line: four beats
// at half the BPM are a bar of 2/4, at twice the BPM two bars of 4/4.
struct Bar
{
    Meter::Signature signature{4, 4};
    double quarters = 4;    // one bar of that signature
    double detected = 4;    // from downbeat to downbeat: one or more of them
    double factor = 1;
    bool fits = true;       // false: the BPM has nothing to do with the beats
};

Bar barOf(const BeatData& data, double bpm)
{
    Bar bar;
    const double factor = Meter::barFactor(bpm, data.beats, data.timeSigNum, data.timeSigDenom);
    bar.fits = factor > 0;
    bar.factor = bar.fits ? factor : 1.0;
    bar.signature = Meter::writtenSignature(data.timeSigNum, data.timeSigDenom, bar.factor);
    bar.quarters = Meter::quartersPerBar(bar.signature.num, bar.signature.denom);
    bar.detected = Meter::quartersPerBar(data.timeSigNum, data.timeSigDenom) * bar.factor;
    return bar;
}

// Signature for one bar of `quarters`: the normal one if it is a whole number of normal
// bars, else its own.
void setBarSignature(TempoPoint& p, double quarters, const Bar& normal)
{
    const auto s = Meter::writtenSignature(normal.signature.num, normal.signature.denom, quarters / normal.quarters);
    p.num = s.num;
    p.denom = s.denom;
}

// A constant grid placed where most beats are, not on one of them.
struct GridFit
{
    double origin = 0, interval = 0;    // line k is at origin + k * interval
    long first = 0;                     // line of the first beat
    long bar = 0;                       // the bar line nearest to the first downbeat
    double at(long k) const { return origin + static_cast<double>(k) * interval; }
};

// The item drifts: less than two thirds of its beats are on its own even grid
bool leavesGrid(const GridFit& fit, const std::vector<Beat>& beats, double playrate)
{
    const double reach = std::min(0.030 / (fit.interval * playrate), 0.2);
    const auto onGrid = std::count_if(beats.begin(), beats.end(), [&](const Beat& b)
    {
        const double x = (b.time - fit.origin) / fit.interval;
        return std::abs(x - std::round(x)) <= reach;
    });
    return static_cast<size_t>(onGrid) * 3 < beats.size() * 2;
}

// perBar: detected beats per bar, 0 = unknown.
GridFit fitGrid(const std::vector<Beat>& beats, double interval, long perBar)
{
    const size_t down = firstDownbeat(beats);
    GridFit fit;
    fit.origin = beats[down].time;
    fit.interval = interval;
    const size_t n = beats.size();
    std::vector<double> phase;      // of every beat, -0.5 to 0.5 from the first downbeat's
    for (const auto& b : beats)
    {
        const double x = (b.time - fit.origin) / interval;
        phase.push_back(x - std::round(x));
    }
    auto sorted = phase;
    std::sort(sorted.begin(), sorted.end());
    auto unrolled = [&](size_t i) { return i < n ? sorted[i] : sorted[i - n] + 1.0; };

    // The 60 ms with the most beats; of nearly equal ones that nearest to the first downbeat
    const double reach = std::min(0.030 / interval, 0.2);
    std::vector<size_t> count(n);
    for (size_t i = 0, end = 0; i < n; ++i)
    {
        while (end < i + n && unrolled(end) - unrolled(i) <= 2 * reach) ++end;
        count[i] = end - i;
    }
    const size_t most = *std::max_element(count.begin(), count.end());
    double centre = 0, best = 1e9;
    for (size_t i = 0; i < n; ++i)
    {
        double c = unrolled(i + (count[i] - 1) / 2);
        c -= std::round(c);
        if (count[i] * 20 >= most * 19 && std::abs(c) < best)
        {
            best = std::abs(c);
            centre = c;
        }
    }
    auto distance = [&](size_t i)
    {
        const double d = phase[i] - centre;
        return d - std::round(d);
    };
    for (int pass = 0; pass < 3; ++pass)
    {
        std::vector<double> members;
        for (size_t i = 0; i < n; ++i)
            if (std::abs(distance(i)) <= reach)
                members.push_back(distance(i));
        if (!members.empty())
            centre += lowerMedian(members);
    }
    fit.origin += centre * interval;
    auto line = [&](size_t i) { return std::lround((beats[i].time - fit.origin) / interval); };
    fit.first = line(0);
    if (beats[0].time < fit.at(fit.first) - 0.25 * interval)    // no beat outside the grid
        --fit.first;
    fit.bar = line(down);
    if (perBar < 2 || !beats[down].downbeat)
        return fit;

    // Most downbeats decide where the bars begin
    std::vector<int> votes(static_cast<size_t>(perBar));
    auto beatOfBar = [&](long k) { return static_cast<size_t>((k % perBar + perBar) % perBar); };
    for (size_t i = 0; i < n; ++i)
        if (beats[i].downbeat && std::abs(distance(i)) <= reach)
            ++votes[beatOfBar(line(i))];
    size_t winner = beatOfBar(fit.bar);
    for (size_t v = 0; v < votes.size(); ++v)
        if (votes[v] > votes[winner])
            winner = v;
    long shift = static_cast<long>(winner) - static_cast<long>(beatOfBar(fit.bar));
    if (shift > perBar / 2) shift -= perBar;
    if (shift < -perBar / 2) shift += perBar;
    fit.bar += shift;
    return fit;
}

long beatsPerBar(const BeatData& data)
{
    const double beats = Meter::quartersPerBar(data.timeSigNum, data.timeSigDenom)
                       / Meter::quartersPerBeat(data.timeSigDenom);
    return std::abs(beats - std::round(beats)) < 1e-6 ? std::lround(beats) : 0;
}

// Constant grid through a downbeat, extended back over `pickup` quarters so that
// the beats before the downbeat are on it too.
std::vector<TempoPoint> constantTempoPoints(double downbeat, double pickup, double beatQuarters,
                                            double quarterBpm, const Bar& bar)
{
    const double barQuarters = bar.quarters;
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
        setBarSignature(p, rest, bar);
        points.push_back(p);
    }
    points.push_back({downbeat - wholeBars * quarter, barQuarters, bar.signature.num, bar.signature.denom});
    points.push_back({points.back().time + barQuarters * quarter, 0.0});
    return points;
}

// Points of a variable tempo map. The tempo of a point is ALWAYS quarters /
// interval, so that the grid reaches the next point exactly there: dropping a
// point or folding its tempo by an octave would shift the grid for the rest of
// the map.
std::vector<TempoPoint> variableTempoPoints(const std::vector<Beat>& beats, const BeatData& data,
                                            bool perBar, const Bar& bar)
{
    const double perBeat = Meter::quartersPerBeat(data.timeSigDenom) * bar.factor;

    std::vector<TempoPoint> points;
    int curNum = 0, curDenom = 0;
    double sinceBar = 0;        // quarters since the last written signature
    // sigBeats: beats until the next downbeat (0 = unknown), -1 = no bar starts here
    auto add = [&](double time, int beatsToNext, int sigBeats)
    {
        TempoPoint p{time, beatsToNext * perBeat};
        if (sigBeats >= 0)
        {
            setBarSignature(p, sigBeats > 0 ? sigBeats * perBeat : bar.quarters, bar);
            // The same meter goes on, unless the last bar was cut short
            const double bars = curNum > 0 ? sinceBar * curDenom / 4.0 / curNum : 0.5;
            if (p.num == curNum && p.denom == curDenom && std::abs(bars - std::round(bars)) < 1e-6)
                p.num = p.denom = 0;
            else
            {
                curNum = p.num;
                curDenom = p.denom;
                sinceBar = 0;
            }
        }
        sinceBar += p.quarters;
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
            add(beats.front().time, n, n);
        }
        for (size_t b = 0; b < bars.size(); ++b)
        {
            const bool lastBar = b + 1 == bars.size();
            const size_t to = lastBar ? beats.size() - 1 : bars[b + 1];
            if (to == bars[b])
                break;  // the last beat is a downbeat: it only ends the last bar
            const int n = stepsBetween(beats, bars[b], to);
            add(beats[bars[b]].time, n, lastBar ? 0 : n);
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
            add(beats[i].time, beats[i].steps, sigBeats);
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

double SourceMap::toSource(double time) const
{
    const double pos = (time - itemPos_) * rate_;
    if (pairs_.empty())
        return pos + offset_;
    auto it = std::lower_bound(pairs_.begin(), pairs_.end(), pos,
        [](const Pair& p, double x) { return p.pos < x; });
    if (it == pairs_.begin())
        return it->src - (it->pos - pos);
    if (it == pairs_.end())
        return pairs_.back().src + (pos - pairs_.back().pos);
    const auto& a = *(it - 1);
    const double span = it->pos - a.pos;
    return span > 0 ? a.src + (pos - a.pos) / span * (it->src - a.src) : it->src;
}

SourceRange ReaperActions::audibleSource(MediaItem_Take* take, MediaItem* item)
{
    if (!take || !item)
        return {};
    const SourceMap map(take, item);
    return {std::max(0.0, map.toSource(map.itemStart())), map.toSource(map.itemEnd())};
}

double ReaperActions::keepEnd(MediaItem_Take* take, MediaItem* item, double sourceEnd, const std::vector<MediaItem*>& together)
{
    const SourceMap map(take, item);
    const double start = map.itemStart(), old = map.itemEnd();
    double end = std::max(start + 0.01, map.toTimeline(sourceEnd));
    if (std::abs(end - old) < 1e-4)
        return 0;
    // Never into the next item of its track (and lane): two parts would sound at once
    double lost = 0;
    if (end > old)
    {
        auto* track = GetMediaItem_Track(item);
        const double lane = GetMediaItemInfo_Value(item, "I_FIXEDLANE");
        for (int i = 0; i < CountMediaItems(nullptr); ++i)
        {
            auto* other = GetMediaItem(nullptr, i);
            const double pos = GetMediaItemInfo_Value(other, "D_POSITION");
            if (other == item || GetMediaItem_Track(other) != track || pos <= start || pos >= end
                || GetMediaItemInfo_Value(other, "I_FIXEDLANE") != lane
                || std::find(together.begin(), together.end(), other) != together.end())
                continue;
            const double allowed = std::max(old, pos);
            lost = std::max(lost, end - allowed);
        }
        end -= lost;
    }
    SetMediaItemInfo_Value(item, "D_LENGTH", end - start);
    return lost;
}

// ============================================================
//  Insert Stretch Markers
// ============================================================

// Project grid: beat n of the item goes to beat n of the grid, counted from one anchor.
// Snapping every beat to its nearest line instead would drop or double beats as soon as
// the item has drifted half a beat from the grid. lines gets the grid, with the anchor
// at line 0. placed: the item as a whole goes to a bar line (not in Sync, nor on its own map).
static Pulse gridPulse(const std::vector<Beat>& beats, const BeatData& data, const SourceMap& map,
                       const ReaperActions::StretchParams& params, double median,
                       std::optional<GridLines>& lines, bool& placed)
{
    placed = false;
    double anchorSrc = params.anchorSrc, anchorTime = params.anchorTime;
    const double beatSrc = usualInterval(beats, median, params.bpm);
    const double beatLen = beatSrc / map.playrate();
    const auto audible = audibleBeats(data, map);
    std::vector<double> steady;
    for (size_t i = 0; i + 1 < audible.size(); ++i)
        if (sameTempo((audible[i + 1].src - audible[i].src) / beatSrc))
            steady.push_back(audible[i].time);

    const bool ownAnchor = anchorTime < 0 && !audible.empty();
    const Beat first = audible.empty() ? Beat{} : audible[firstDownbeat(audible)];
    if (ownAnchor)
    {
        anchorSrc = first.src;
        anchorTime = first.downbeat ? nearestBarLine(first.time) : GridLines(first.time, beatLen, steady).at(0);
    }
    const size_t anchor = beatAt(beats, anchorSrc);
    lines.emplace(anchorTime, beatLen, steady);
    if (ownAnchor)
        if (auto followed = followedPulse(beats, map, anchor, beatSrc, *lines); !followed.beats.empty())
            return followed;
    placed = ownAnchor;
    auto count = [&]
    {
        return countPulse(beats, beatSrc, false, anchor, &*lines, [&](long line) { return lines->isBar(line); });
    };
    if (!ownAnchor || !first.downbeat)
        return count();

    // The first downbeat may be the odd one out: go by most of them. Every line within a
    // bar of it is tried. Nothing plays before 0: no beat may go there
    struct Candidate { double distance, time; size_t onBars; bool cut; Pulse pulse; };
    size_t downs = 0;
    auto candidate = [&](double time)
    {
        lines.emplace(time, beatLen, steady);
        Candidate c{std::abs(time - first.time), time, 0, false, count()};
        const auto heard = std::find_if(c.pulse.beats.begin(), c.pulse.beats.end(),
                                        [&](const Beat& b) { return isAudible(b, map); });
        if (heard != c.pulse.beats.end())
            c.cut = lines->at(c.pulse.place[static_cast<size_t>(heard - c.pulse.beats.begin())]) < -kJustBefore;
        downs = 0;
        for (size_t i = 0; i < c.pulse.beats.size(); ++i)
            if (c.pulse.beats[i].downbeat && isAudible(c.pulse.beats[i], map))
            {
                const long line = std::lround(c.pulse.place[i]);
                ++downs;
                c.onBars += lines->at(static_cast<double>(line)) > -kSameTime && lines->isBar(line);
            }
        return c;
    };
    const int measure = measureAt(anchorTime + 1e-6);
    const double barLen = barLineTime(measure + 1) - barLineTime(measure);
    std::vector<double> times;
    for (int shift = -64; shift <= 64; ++shift)
        if (const double t = lines->at(shift); std::abs(t - first.time) < barLen)
            times.push_back(t);
    auto best = candidate(anchorTime);
    if (best.onBars == downs && !best.cut)
        return best.pulse;
    std::vector<Candidate> candidates;
    for (double t : times)
        if (auto c = candidate(t); !c.cut)
            candidates.push_back(std::move(c));
    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate& x, const Candidate& y) { return x.distance < y.distance; });
    const size_t margin = downs / 20;
    size_t most = 0;
    for (const auto& c : candidates)
        most = std::max(most, c.onBars);
    if (best.cut || most > best.onBars + margin)
        for (auto& c : candidates)      // of nearly equal ones the nearest
            if (c.onBars > 0 && c.onBars + std::max<size_t>(1, margin) >= most)
            {
                best = std::move(c);
                break;
            }
    lines.emplace(best.time, beatLen, steady);
    return best.pulse;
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

    auto beats = collectBeats(data, map, quantize == kOff ? 0.001 : -1.0);
    // The first beat the window shows in the item, also if the grid leaves it out
    const auto shown = collectBeats(data, map, 0.001);
    const auto heardFirst = std::find_if(shown.begin(), shown.end(), [&](const Beat& b) { return isAudible(b, map); });
    const Beat first = heardFirst != shown.end() ? *heardFirst : Beat{};
    const bool anyHeard = heardFirst != shown.end();
    const bool bySteps = quantize == kStraight || quantize == kProjectGrid
        || (quantize == kBars && std::count_if(beats.begin(), beats.end(),
                                               [](const Beat& b) { return b.downbeat; }) < 2);
    Pulse pulse;
    if (bySteps && quantize != kProjectGrid)
    {
        pulse = countPulse(beats, interval, true);
        beats = pulse.beats;
    }

    std::optional<GridLines> lines;
    bool placed = false;
    if (quantize == kProjectGrid)
    {
        pulse = gridPulse(beats, data, map, params, median > 0 ? median : interval, lines, placed);
        beats = pulse.beats;
    }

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
        const size_t anchor = pulse.pin;
        std::vector<double> snapped(beats.size());  // project time
        snapped[anchor] = lines->at(0);
        // Beats nobody hears continue at the speed of the nearest audible segment:
        // whatever the grid does out there must not bend the edges of the item
        auto continued = [&](size_t i, size_t nearIdx, size_t farIdx)
        {
            const double speed = farIdx < beats.size() && isAudible(beats[farIdx], map) && isAudible(beats[nearIdx], map)
                ? (snapped[nearIdx] - snapped[farIdx]) / (beats[nearIdx].time - beats[farIdx].time) : 1.0;
            return snapped[nearIdx] + (beats[i].time - beats[nearIdx].time) * speed;
        };
        const size_t none = beats.size();
        size_t edge = none, inner = none;
        for (size_t i = anchor + 1; i < beats.size(); ++i)
        {
            if (edge == none && beats[i].time > map.itemEnd() + kSameTime)
            {
                edge = i - 1;
                inner = i >= 2 ? i - 2 : none;
            }
            snapped[i] = edge == none ? lines->at(pulse.place[i]) : continued(i, edge, inner);
        }
        edge = inner = none;
        for (size_t i = anchor; i-- > 0;)
        {
            if (edge == none)
            {
                snapped[i] = lines->at(pulse.place[i]);
                // Before the anchor the project may still run at another tempo
                const double ratio = (snapped[i + 1] - snapped[i]) / (beats[i + 1].time - beats[i].time);
                if (!isAudible(beats[i], map) || ratio < 0.8 || ratio > 1.25)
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
    else if (quantize == kBars && !bySteps)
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
    else if (bySteps)
    {
        // One continuous mathematical grid. It starts at the first AUDIBLE marker, so
        // the audible part of a trimmed item stays where it was
        size_t anchor = beats.size();
        for (size_t i = 0; i < beats.size(); ++i)
        {
            if (params.downbeatsOnly && !beats[i].downbeat)
                continue;
            if (anchor == beats.size() || beats[anchor].src < takeOffset - 0.001)
                anchor = i;
        }
        if (anchor < beats.size())
        {
            const double start = beats[anchor].src + timingError(pulse, anchor);
            for (size_t i = 0; i < beats.size(); ++i)
                target[i] = start + (pulse.place[i] - pulse.place[anchor]) * interval;
        }
    }

    // Strength says how much of the looseness of the beats goes. That the whole item lies beside
    // the grid, or drifts away from it, is no looseness: half of that would be no grid at all
    const double strength = std::clamp(params.strength, 0.0, 1.0);
    std::vector<double> loose(beats.size());
    for (size_t i = 0; i < beats.size(); ++i)
        loose[i] = beats[i].src - target[i];
    if (quantize == kProjectGrid && params.anchorTime < 0 && strength > 0 && strength < 1)
    {
        const auto all = loose;
        for (size_t i = 0; i < beats.size(); ++i)
        {
            // Line through the distances of 8 beats on either side
            double n = 0, sx = 0, sy = 0, sxx = 0, sxy = 0;
            for (size_t j = i > 8 ? i - 8 : 0; j < std::min(beats.size(), i + 9); ++j)
            {
                const double x = beats[j].src - beats[i].src;
                n += 1; sx += x; sy += all[j]; sxx += x * x; sxy += x * all[j];
            }
            const double det = n * sxx - sx * sx;
            const double slow = n >= 3 && det > 1e-9 ? (sxx * sy - sx * sxy) / det : all[i];
            // Up to 30 ms it can be the way the player plays: late on every beat
            const double kept = std::clamp(2.0 - std::abs(slow) / (0.030 * playrate), 0.0, 1.0);
            loose[i] -= slow * (1.0 - kept);
        }
    }

    struct Marker { double src, dst; bool heard; };
    std::vector<Marker> markers;
    markers.reserve(beats.size());
    for (size_t i = 0; i < beats.size(); ++i)
    {
        if (params.downbeatsOnly && !beats[i].downbeat)
            continue;
        const double src = beats[i].src;
        const double dst = quantize == kOff
            ? src : strength > 0 ? target[i] + (1.0 - strength) * loose[i] : src;

        // Two markers on one destination would create a 0.00x ratio: keep the
        // better match
        if (!markers.empty() && dst - markers.back().dst < 0.005)
        {
            if (std::abs(dst - src) < std::abs(markers.back().dst - markers.back().src)
                && (markers.size() < 2 || dst - markers[markers.size() - 2].dst >= 0.005))
                markers.back() = {src, dst, isAudible(beats[i], map)};
            continue;
        }
        markers.push_back({src, dst, isAudible(beats[i], map)});
    }

    if (markers.empty())
        return 0;

    // The first beat may now lie before the item, where nobody hears it
    double move = 0, lost = 0;
    if (anyHeard && quantize != kOff && params.anchorTime < 0)
    {
        size_t next = 0;
        while (next < markers.size() && markers[next].src < first.src)
            ++next;
        double dst = markers.back().dst + first.src - markers.back().src;
        if (next == 0)
            dst = markers.front().dst + first.src - markers.front().src;
        else if (next < markers.size())
        {
            const auto &a = markers[next - 1], &b = markers[next];
            dst = a.dst + (first.src - a.src) / (b.src - a.src) * (b.dst - a.dst);
        }
        const double lack = std::min(first.src, takeOffset) - dst;
        if (quantize == kProjectGrid)
        {
            // The music can move by up to half a bar: the item goes along
            if (lack > kSameTime || (placed && std::abs(dst - first.src) > kJustBefore))
            {
                move = (dst - first.src) / playrate;
                lost = std::max(0.0, -itemPos - move);      // the project starts at 0
                move += lost;
            }
        }
        else if (lack > 0 && (quantize == kStraight || bySteps))
        {
            for (auto& m : markers)     // an even grid can start anywhere
                m.dst += lack;
        }
        else if (lack > 0 && next < markers.size() && markers[next].src == first.src
                 && (next + 1 == markers.size() || markers[next + 1].dst - markers[next].dst > lack + 0.005))
            markers[next].dst += lack;  // Bars: the downbeats stay, so only this one
    }
    if (params.moved)
        *params.moved = move;
    if (params.lost)
        *params.lost = lost;

    double sourceEnd = SourceMap(take, item).toSource(map.itemEnd());
    // Older versions kept the length of an item that got faster: behind the end of its file it
    // then plays the beginning again. Now it ends with its music
    {
        bool quarters = false;
        auto* source = GetMediaItemTake_Source(take);
        const double length = source ? GetMediaSourceLength(source, &quarters) : 0;
        if (length > 0 && !quarters && sourceEnd > length + 0.01 && map.toSource(map.itemEnd()) <= length + 0.1)
            sourceEnd = length;
    }

    Undo_BeginBlock2(nullptr);
    int count = 0, heard = 0;
    {
        RefreshGuard refreshGuard;
        CompanionEdit companions(item, take, params.companions);

        // Always replace existing markers (one Ctrl+Z restores them)
        const int existing = GetTakeNumStretchMarkers(take);
        if (params.unstretched)
            for (int i = 0; i < existing; ++i)
            {
                double pos = 0, src = 0;
                if (GetTakeStretchMarker(take, i, &pos, &src) >= 0 && std::abs(pos - (src - takeOffset)) > 0.002)
                    *params.unstretched = true;
            }
        if (existing > 0)
            DeleteTakeStretchMarkers(take, 0, &existing);

        if (move != 0)
            SetMediaItemInfo_Value(item, "D_POSITION", itemPos + move);
        for (const auto& m : markers)
            if (SetTakeStretchMarker(take, -1, m.dst - takeOffset - move * playrate, &m.src) >= 0)
            {
                ++count;
                heard += m.heard ? 1 : 0;
            }

        if (params.stretchFlag > 0 && count > 0)
            SetMediaItemTakeInfo_Value(take, "I_STRETCHFLAGS", params.stretchFlag);

        // A faster or slower item ends earlier or later, not in the middle of its last bar
        const double cutOff = keepEnd(take, item, sourceEnd);
        if (params.cutOff)
            *params.cutOff = cutOff;
        const double companionLost = companions.follow();
        if (params.companionLost)
            *params.companionLost = std::max(*params.companionLost, companionLost);
        UpdateItemInProject(item);
    }

    // Beats outside the item get markers too, it may become longer again. The user is told
    // about those of the item, as many as the window shows beats
    if (heard > 0)
        count = heard;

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

// beats: of the recording the grid is made from. The grid changes between `from` and `to`.
static MidiPlan midiPlan(ReaperActions::MidiResult& midi, const std::vector<Beat>& beats, double from, double to,
                         const std::vector<MediaItem*>& own, const std::vector<MediaItem*>& companions, bool withLoops = false)
{
    MidiChange change;
    change.withLoops = withLoops;
    change.mode = midi.mode;
    for (const auto& b : beats)
        change.beats.push_back(b.time);
    change.from = from;
    change.to = to;
    change.keepsBehind = std::isfinite(to) && usedBehind(to, own);
    change.withAudio = companions;
    auto plan = planMidi(change);
    midi.follows = plan.follows;
    midi.keeps = plan.keeps;
    midi.loops = plan.loops;
    return plan;
}

int ReaperActions::insertTempoMap(MediaItem_Take* take, MediaItem* item,
                                  const BeatData& data, TempoMapMode mode, double bpm, MidiResult& midi,
                                  bool* drifts)
{
    if (!take || !item || data.beats.empty() || bpm <= 0)
        return 0;

    const SourceMap map(take, item);
    const auto beats = audibleBeats(data, map);
    if (beats.empty())
        return 0;

    // Everything is computed BEFORE the project is touched
    const Bar bar = barOf(data, bpm);
    const double beatQuarters = Meter::quartersPerBeat(data.timeSigDenom) * bar.factor;
    const double quarterBpm = Meter::toQuarterBpm(bpm, data.timeSigDenom) * map.playrate();
    std::vector<TempoPoint> points;
    // Less than a bar without a downbeat: a constant grid continues to the next one
    const int toDownbeat = beats.front().toDownbeat;
    if (mode != kConstant && beats.size() >= 2 && toDownbeat == 0)
        points = variableTempoPoints(beats, data, mode == kVariableBars, bar);
    if (points.size() < 2)
    {
        // The first beat need not be on a line: the lines are where most beats are
        const double interval = beatQuarters * 60.0 / quarterBpm;
        const long perBar = beatsPerBar(data);
        double down = beats[firstDownbeat(beats)].time + toDownbeat * interval;
        double pickup = stepsBetween(beats, 0, firstDownbeat(beats)) + toDownbeat;
        if (bar.fits)
        {
            const auto fit = fitGrid(beats, interval, perBar);
            long line = fit.bar + toDownbeat;
            while (perBar > 0 && line - perBar >= fit.first) line -= perBar;
            while (perBar > 0 && line < fit.first) line += perBar;
            down = fit.at(line);
            pickup = static_cast<double>(std::max(0L, line - fit.first));
            if (drifts)
                *drifts = leavesGrid(fit, beats, map.playrate());
        }
        points = constantTempoPoints(down, pickup * beatQuarters, beatQuarters, quarterBpm, bar);
    }
    if (!validPoints(points))
        return -1;

    // The map covers the audible beats, the last one with its full length
    double lastBeat = beatQuarters * 60.0 / quarterBpm;
    if (beats.size() >= 2)
        lastBeat = (beats.back().time - beats[beats.size() - 2].time) / beats[beats.size() - 2].steps;

    const double rangeEnd = beats.back().time + lastBeat;
    const auto companions = Companions::of(item);
    const auto plan = midiPlan(midi, beats, points.front().time, rangeEnd, {item}, companions);

    Undo_BeginBlock2(nullptr);
    int count = 0;
    {
        RefreshGuard refreshGuard;

        // The analysed item stays locked to time for good: its audio defines
        // the grid, so later tempo edits must not stretch it. So do the items recorded with it
        SetMediaItemInfo_Value(item, "C_BEATATTACHMODE", 0);
        for (auto* other : companions)
            if (!TakeIsMIDI(GetActiveTake(other)))
                SetMediaItemInfo_Value(other, "C_BEATATTACHMODE", 0);
        Companions::lockToTime(item, map.itemStart(), map.itemEnd());
        MidiTiming played(plan.keep);
        TimebaseGuard timebaseGuard(plan);
        count = writeTempoMap(points, beatQuarters, rangeEnd, {item}, beats.front().time);
        played.restore();
    }

    char label[64];
    snprintf(label, sizeof(label), "ReaBeat: Insert %d tempo marker%s", count, count == 1 ? "" : "s");
    Undo_EndBlock2(nullptr, label, -1);
    return count;
}

// ============================================================
//  Match Tempo
// ============================================================

namespace
{

double projectBpmAt(double time)
{
    double bpm = 0;
    TimeMap_GetTimeSigAtTime(nullptr, time + 1e-4, nullptr, nullptr, &bpm);
    return bpm;
}

struct ProjectTempo
{
    double bpm = 0;         // the median
    bool varies = false;    // a map with many tempos, not one with a different first beat
};

// Without the last beat: a map made from the item ends there. The window asks for this
// all the time, so a few hundred beats have to do.
// Not before `from`, the item start: a beat just before it can be in another tempo.
ProjectTempo tempoUnder(const std::vector<Beat>& beats, double from)
{
    const size_t step = 1 + beats.size() / 512;
    std::vector<double> tempos;
    for (size_t i = 0; i < std::max<size_t>(1, beats.size() - 1); i += step)
        tempos.push_back(projectBpmAt(std::max(from, beats[i].time)));
    ProjectTempo t;
    t.bpm = lowerMedian(tempos);
    const auto others = std::count_if(tempos.begin(), tempos.end(),
                                      [&](double b) { return std::abs(b / t.bpm - 1.0) > 0.001; });
    t.varies = others > 1 && static_cast<size_t>(others) * 10 > tempos.size();
    return t;
}

// Distance to the nearest beat line of the project, or to one of `parts` of a beat
double beatLineDistance(double time, int parts)
{
    int measure = 0, num = 4;
    const double beats = TimeMap2_timeToBeats(nullptr, time, &measure, &num, nullptr, nullptr);
    double best = std::abs(nearestBarLine(time) - time);
    const double line = std::round(beats * parts) / parts;
    if (line < num)
        best = std::min(best, std::abs(TimeMap2_beatsToTime(nullptr, line, &measure) - time));
    return best;
}

// Bar line of the constant grid through most beats, as a project time. It is taken from the
// middle of the item: a constant map made from the item may differ at its first beat.
double fittedBarLine(const GridFit& fit, const std::vector<Beat>& beats, long perBar)
{
    if (perBar <= 0)
        return fit.at(fit.bar);
    const double bar = static_cast<double>(perBar) * fit.interval;
    const double middle = 0.5 * (beats.front().time + beats.back().time);
    return fit.at(fit.bar) + std::ceil((middle - fit.at(fit.bar)) / bar - 1e-9) * bar;
}

// What Match puts on a bar line at the project's one tempo: the grid of most beats, or of an
// item that drifts, which one grid does not fit, its first downbeat.
// Of 53 songs the steady ones have more than two thirds of their beats within 30 ms of one
// grid, also with an intro that was read wrongly; those that drift have less. Measured in the
// recording: the project tempo must not decide it.
double lineToAlign(const GridFit& fit, const std::vector<Beat>& beats, long perBar, double playrate)
{
    const Beat& first = beats[firstDownbeat(beats)];
    if (first.downbeat && leavesGrid(fit, beats, playrate))
        return first.time;
    double line = fittedBarLine(fit, beats, perBar);
    // Counted in half time, two bars of the song fill one of the project: the first one begins it
    const double bar = static_cast<double>(perBar) * fit.interval;
    if (first.downbeat && bar > 0)
    {
        const int m = measureAt(nearestBarLine(line) + 1e-4);
        const long inOne = std::lround((barLineTime(m + 1) - barLineTime(m)) / bar);
        if (const long n = std::lround((line - first.time) / bar); inOne > 1)
            line -= static_cast<double>((n % inOne + inOne) % inOne) * bar;
    }
    return line;
}

}

bool ReaperActions::followsProject(MediaItem_Take* take, MediaItem* item, const BeatData& data, double bpm)
{
    if (!take || !item || bpm <= 0)
        return false;
    const SourceMap map(take, item);
    const auto beats = audibleBeats(data, map);
    if (beats.size() < 2)
        return false;
    const auto project = tempoUnder(beats, map.itemStart());
    const double playrate = GetMediaItemTakeInfo_Value(take, "D_PLAYRATE");
    const double played = Meter::toQuarterBpm(bpm, data.timeSigDenom) * playrate;
    if (project.bpm <= 0 || played <= 0)
        return false;
    const double octaves = std::log2(project.bpm / played);
    const double tempoError = std::abs(octaves - std::round(octaves));

    // Exactly in place, as on a variable map made from the item, or after Project grid. The
    // first point may be off: a map starts on a bar line that was almost there. The last beat
    // tells an item at another tempo from one that fits.
    std::vector<double> bars, lines;    // distances
    for (const auto& b : beats)
        if (b.downbeat)
            bars.push_back(std::abs(nearestBarLine(b.time) - b.time));
    for (const auto& b : beats)
        if (bars.empty() || &b == &beats.back())
            lines.push_back(beatLineDistance(b.time, 4));
    auto within = [](const std::vector<double>& d, double limit)
    {
        return static_cast<size_t>(std::count_if(d.begin(), d.end(), [&](double x) { return x < limit; }));
    };
    bool conformed = GetTakeNumStretchMarkers(take) > 0;
    TempoMarker m;
    for (int i = 0; i < CountTempoTimeSigMarkers(nullptr) && !conformed; ++i)
        conformed = readTempoMarker(i, m) && m.time > beats.front().time - 0.030 && m.time < beats.back().time;
    std::vector<double> points = bars;
    points.insert(points.end(), lines.begin(), lines.end());
    const size_t exact = within(points, 0.002);
    const bool inPlace = exact == points.size()
        || (exact + 1 == points.size() && (points.size() > 4 || (exact >= 2 && points.front() >= 0.002)));
    if (conformed && exact >= 1 && inPlace
        && (tempoError < std::log2(1.1) || (project.varies && exact >= 4)))
        return true;

    // Close enough, as on a map made from another take or stem of the same song
    if (project.varies)
    {
        if (bars.size() < kMinDowns)
        {
            bars.clear();
            for (const auto& b : beats)
                bars.push_back(beatLineDistance(b.time, 1));
        }
        return tempoError < std::log2(1.03) && bars.size() >= kMinDowns
            && within(bars, 0.030) * 2 > bars.size();
    }

    // One tempo: that of the item, with the grid where most of its beats are
    const Bar meter = barOf(data, bpm);
    if (!meter.fits || std::abs(project.bpm / played - 1.0) > 1e-6)
        return false;
    const long perBar = beatsPerBar(data);
    const auto fit = fitGrid(beats, 60.0 / bpm * meter.factor / playrate, perBar);
    auto onBar = [](double time) { return std::abs(nearestBarLine(time) - time) < 0.0005; };
    const double line = lineToAlign(fit, beats, perBar, playrate);
    // Counted in half time, the other bars of the song are in the middle of one: a part that was
    // split there is in its place
    const double bar = static_cast<double>(perBar) * fit.interval;
    const int m0 = measureAt(line + 1e-4);
    const long inOne = bar > 0 ? std::clamp(std::lround((barLineTime(m0 + 1) - barLineTime(m0)) / bar), 1L, 4L) : 1;
    for (long i = 0; i < inOne; ++i)
        if (onBar(line + static_cast<double>(i) * bar))
            return true;
    // A constant map made from an item that drifts has the grid of most beats. It begins on the
    // line of the first beat, which can be a little before the beat
    for (int i = 0; i < CountTempoTimeSigMarkers(nullptr) && !conformed; ++i)
        conformed = readTempoMarker(i, m) && m.time > beats.front().time - fit.interval && m.time < beats.back().time;
    return conformed && onBar(fittedBarLine(fit, beats, perBar));
}

bool ReaperActions::matchTempo(MediaItem_Take* take, MediaItem* item, const BeatData& data,
                               double bpm, double targetQuarterBpm, bool alignDownbeat,
                               Aligned* aligned, const std::vector<MediaItem*>& companions)
{
    if (aligned)
        *aligned = {};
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

    // Read before the item changes: it may cover other parts of the tempo map then
    const bool atProjectTempo =
        std::abs(targetQuarterBpm / projectBpmForItem(take, item, data) - 1.0) < 1e-6;

    Undo_BeginBlock2(nullptr);
    {
        RefreshGuard refreshGuard;
        CompanionEdit others(item, take, companions);

        const double oldRate = GetMediaItemTakeInfo_Value(take, "D_PLAYRATE");
        const double oldLen = GetMediaItemInfo_Value(item, "D_LENGTH");

        setRateKeepingPitch(take, rate);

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
                // At the project's one tempo: where most beats fit, not where the first
                // downbeat happens to be. At a typed tempo, or on a map with many, the item
                // has no grid in common with the project: then the first downbeat itself
                const Beat& first = beats[firstDownbeat(beats)];
                double down = first.time;
                if (const Bar meter = barOf(data, bpm);
                    atProjectTempo && meter.fits && !tempoUnder(beats, map.itemStart()).varies)
                {
                    const auto fit = fitGrid(beats, 60.0 / bpm * meter.factor / rate, beatsPerBar(data));
                    down = lineToAlign(fit, beats, beatsPerBar(data), rate);
                    if (aligned)
                        aligned->drifts = leavesGrid(fit, beats, rate);
                }
                const double bar = nearestBarLine(down);
                double pos = map.itemStart() + (bar - down);
                // The item cannot start before 0. A few ms are accepted as they are, else it
                // goes to a later bar. Its start is never cut, nor that of an item beside it
                const double lead = others.lead(rate / (oldRate > 0 ? oldRate : rate));
                const bool besideBar = pos < -0.001 && pos > -0.030 && lead < 0.001;
                if (pos < 0 && pos > -0.030 && lead < 0.001)
                    pos = 0;
                for (int m = measureAt(bar + 1e-4), i = 0; pos < lead - 1e-6 && i < 64; ++i)
                    pos = map.itemStart() + (barLineTime(++m) - down);
                SetMediaItemInfo_Value(item, "D_POSITION", pos);

                // The grid of most beats can leave the first downbeat off the bar
                const double lands = first.time + pos - map.itemStart();
                const double line = nearestBarLine(lands);
                if (aligned && first.downbeat && !besideBar && std::abs(lands - line) < 0.030)
                    aligned->bar = barNumber(line);
                else if (aligned && first.downbeat && !besideBar)
                    aligned->off = std::abs(lands - line);
            }
        }
        const double lost = others.follow(CompanionEdit::kSpeed);
        if (aligned)
            aligned->lost = lost;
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
                                   double bpm, MidiResult& midi, const std::vector<MediaItem*>& refCompanions,
                                   const std::vector<MediaItem*>& companions, int* laterBar, double* companionLost)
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

    // Both items count from their first audible downbeats. The grid goes where the
    // reference's one belongs, judged by the beats behind it
    const size_t refDown = firstDownbeat(refBeats), down = firstDownbeat(beats);
    const SourceMap map(take, item, true);
    const Bar bar = barOf(ref, ref.tempo);
    const double quartersPerBeat = Meter::quartersPerBeat(ref.timeSigDenom);
    const double octave = Meter::octaveFactor(bpm, data.beats);
    // factor: displayed beats per detected beat. The bars are those of the map below
    auto countFrom = [&](const std::vector<Beat>& all, const BeatData& source, double shownBpm, double src, double factor)
    {
        const double beat = usualInterval(all, Meter::medianInterval(source.beats), shownBpm);
        return countPulse(all, beat, false, beatAt(all, src), nullptr, [&](long place)
        {
            const double bars = static_cast<double>(place) * factor * quartersPerBeat / bar.quarters;
            return std::abs(bars - std::round(bars)) < 1e-6;
        });
    };
    const auto refPulse = countFrom(collectBeats(ref, refMap, -1), ref, ref.tempo, refBeats[refDown].src, bar.factor);
    const auto pulse = countFrom(collectBeats(data, map, -1), data, bpm, beats[down].src, octave);
    const double downTime = refBeats[refDown].time + timingError(refPulse, refPulse.pin) / refMap.playrate();
    const double downSrc = beats[down].src + timingError(pulse, pulse.pin);

    const double quarterBpm = Meter::toQuarterBpm(effectiveBpm, ref.timeSigDenom);
    const double beatLen = 60.0 / effectiveBpm;
    const double barLen = bar.detected * 60.0 / quarterBpm;

    // Grid beats before the common downbeat and from it to the end, in displayed beats
    auto gridBeats = [](const Pulse& p, const SourceMap& m, bool behind)
    {
        double n = 0;
        for (size_t i = 0; i < p.beats.size(); ++i)
            if (isAudible(p.beats[i], m))
                n = std::max(n, p.place[i] * (behind ? 1 : -1));
        return std::ceil(n - 1e-6) + (behind ? 1 : 0);
    };
    const double pickup = std::max(gridBeats(refPulse, refMap, false) * bar.factor,
                                   gridBeats(pulse, map, false) * octave);
    const double behind = std::max(gridBeats(refPulse, refMap, true) * bar.factor,
                                   gridBeats(pulse, map, true) * octave);

    auto points = constantTempoPoints(downTime, pickup * quartersPerBeat, quartersPerBeat, quarterBpm, bar);
    if (!validPoints(points))
        return 0;

    // A short part that lies further inside the reference, such as the solo of another take,
    // stays there and goes to the nearest bar. Two performances begin together
    int firstBar = 0;
    const double partDown = SourceMap(take, item).toTimeline(beats[down].src);
    if (beats.size() * 2 < refBeats.size() && partDown > refBeats[refDown].time + 4 * barLen && partDown < refBeats.back().time)
    {
        size_t closest = refPulse.pin;
        for (size_t i = 0; i < refPulse.beats.size(); ++i)
            if (std::abs(refPulse.beats[i].time - partDown) < std::abs(refPulse.beats[closest].time - partDown))
                closest = i;
        firstBar = std::max(0, static_cast<int>(std::lround(refPulse.place[closest] * bar.factor * beatLen / barLen)));
    }

    const double rangeEnd = downTime + std::max(behind * beatLen, firstBar * barLen + gridBeats(pulse, map, true) * octave * beatLen);
    auto together = refCompanions;
    together.insert(together.end(), companions.begin(), companions.end());
    const auto plan = midiPlan(midi, refBeats, points.front().time, rangeEnd, {refItem, item}, together);

    int count = 0;
    Undo_BeginBlock2(nullptr);
    {
        RefreshGuard refreshGuard;
        // Both items stay locked to time for good: they define the grid
        SetMediaItemInfo_Value(refItem, "C_BEATATTACHMODE", 0);
        SetMediaItemInfo_Value(item, "C_BEATATTACHMODE", 0);
        for (auto* other : together)
            if (!TakeIsMIDI(GetActiveTake(other)))
                SetMediaItemInfo_Value(other, "C_BEATATTACHMODE", 0);
        Companions::lockToTime(refItem, refMap.itemStart(), refMap.itemEnd());
        const SourceMap played(refTake, refItem);
        MidiTiming playedMidi(plan.keep);
        TimebaseGuard timebaseGuard(plan);

        const double oldRate = GetMediaItemTakeInfo_Value(take, "D_PLAYRATE");
        const double oldLen = GetMediaItemInfo_Value(item, "D_LENGTH");

        // Slave position that puts its first downbeat on the reference's. The item
        // cannot start before 0: a small deficit is left to the stretch markers,
        // a larger one means starting whole bars later.
        double pos = downTime + firstBar * barLen - (downSrc - GetMediaItemTakeInfo_Value(take, "D_STARTOFFS")) / rate;
        int barsLater = 0;
        CompanionEdit others(item, take, companions);
        if (pos < 0 && pos > -0.25 * beatLen)
            pos = 0;
        for (; pos < 0; ++barsLater)
            pos += barLen;
        if (laterBar)
            *laterBar = firstBar + barsLater > 0 ? firstBar + barsLater + 1 : 0;

        const bool downbeatFirst = std::abs(points.front().time - downTime) < 1e-9;
        writeTempoMap(points, quartersPerBeat, rangeEnd + barsLater * barLen,
                      {refItem, item}, refBeats.front().time);
        playedMidi.restore();

        setRateKeepingPitch(take, rate);
        if (oldRate > 0)
            SetMediaItemInfo_Value(item, "D_LENGTH", oldLen * oldRate / rate);
        SetMediaItemInfo_Value(item, "D_POSITION", pos);
        double lost = others.follow();
        UpdateItemInProject(item);

        // Both items count their beats from the common downbeat. Without markers on
        // the reference its natural timing would drift against the regular grid.
        StretchParams params;
        params.quantize = kProjectGrid;
        params.anchorTime = downbeatFirst ? points.front().time : downTime;
        params.anchorSrc = refBeats[refDown].src;
        params.bpm = ref.tempo;
        params.companions = refCompanions;
        params.companionLost = &lost;
        // MIDI played along with the reference stays with it on the even grid
        std::vector<MediaItem*> alongRef;
        for (auto* other : plan.keep)
            if (std::find(together.begin(), together.end(), other) == together.end()
                && GetMediaItemInfo_Value(other, "D_POSITION") < refMap.itemEnd())
                alongRef.push_back(other);
        MidiTiming alongMidi(alongRef);
        insertStretchMarkers(refTake, refItem, ref, params);
        alongMidi.restore([&played, even = SourceMap(refTake, refItem)](double t) { return even.toTimeline(played.toSource(t)); });
        params.companions = companions;

        if (firstBar + barsLater > 0)
            params.anchorTime = downTime + (firstBar + barsLater) * barLen;
        params.anchorSrc = beats[down].src;
        params.bpm = bpm;
        count = insertStretchMarkers(take, item, data, params);
        if (companionLost)
            *companionLost = lost;
    }

    char label[64];
    snprintf(label, sizeof(label), "ReaBeat: Sync to reference (%.1f BPM)", quarterBpm);
    Undo_EndBlock2(nullptr, label, -1);
    return count;
}

// ============================================================
//  MIDI click track
// ============================================================

int ReaperActions::insertClickTrack(MediaItem_Take* take, MediaItem* item, const BeatData& data, bool* again)
{
    if (again)
        *again = false;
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
        char kName[] = "ReaBeat click";
        const double start = map.itemStart(), end = map.itemEnd();
        auto* track = index < CountTracks(nullptr) ? GetTrack(nullptr, index) : nullptr;
        char name[256] = {};    // with its size: P_NAME would write a long name over the end
        const bool there = track && GetTrackName(track, name, sizeof(name)) && std::strcmp(name, kName) == 0;
        if (there)
        {
            for (int i = CountTrackMediaItems(track); i-- > 0;)
            {
                auto* old = GetTrackMediaItem(track, i);
                auto* oldTake = old ? GetActiveTake(old) : nullptr;
                if (!oldTake || !TakeIsMIDI(oldTake))
                    continue;
                // At the same place, give or take what Match moved. The clicks of the next song,
                // which may overlap a little, stay
                const double pos = GetMediaItemInfo_Value(old, "D_POSITION"), oldEnd = pos + GetMediaItemInfo_Value(old, "D_LENGTH");
                if (std::min(end, oldEnd) - std::max(start, pos) <= 0.5 * std::min(end - start, oldEnd - pos))
                    continue;
                // The item is a part of a longer one: the clicks of the other parts stay
                auto otherPart = [&](double from, double to)
                {
                    for (int k = 0; k < CountTrackMediaItems(itemTrack); ++k)
                        if (auto* part = GetTrackMediaItem(itemTrack, k); part && part != item)
                        {
                            const double at = GetMediaItemInfo_Value(part, "D_POSITION"), its = GetMediaItemInfo_Value(part, "D_LENGTH");
                            if (std::min(to, at + its) - std::max(from, at) > 0.5 * its)
                                return true;
                        }
                    return false;
                };
                if (otherPart(end, oldEnd))
                    SplitMediaItem(old, end);
                if (otherPart(pos, start))
                    old = SplitMediaItem(old, start);
                if (old && DeleteTrackMediaItem(track, old) && again)
                    *again = true;
            }
        }
        else
        {
            InsertTrackAtIndex(index, false);
            track = GetTrack(nullptr, index);
            // Below the last track of a folder: it stays in the folder
            const double depth = GetMediaTrackInfo_Value(itemTrack, "I_FOLDERDEPTH");
            if (track && depth < 0)
            {
                SetMediaTrackInfo_Value(itemTrack, "I_FOLDERDEPTH", 0);
                SetMediaTrackInfo_Value(track, "I_FOLDERDEPTH", depth);
            }
        }
        auto* midiItem = track ? CreateNewMIDIItemInProj(track, start, end, nullptr) : nullptr;
        if (!midiItem && track && !there)
            DeleteTrack(track);
        if (midiItem)
        {
            if (!there)
                GetSetMediaTrackInfo_String(track, "P_NAME", kName, true);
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

bool ReaperActions::setSessionTempo(double quarterBpm, MediaItem_Take* take, MediaItem* item,
                                    const BeatData& data, MidiResult& midi)
{
    // With a tempo map SetCurrentBPM changes or INSERTS a marker at the edit
    // cursor - never what "set the session tempo" means.
    if (!(quarterBpm >= kMinBpm && quarterBpm <= kMaxBpm) || hasTempoMap())
        return false;
    auto recorded = Companions::of(item);
    recorded.push_back(item);
    for (const auto& more : {Companions::sameSpan(item), Companions::sameFile(item)})
        recorded.insert(recorded.end(), more.begin(), more.end());
    const auto plan = midiPlan(midi, audibleBeats(data, SourceMap(take, item)), 0,
                               std::numeric_limits<double>::infinity(), {item}, recorded, true);

    // Markers and regions of the arrangement, by their place in quarters
    struct Mark { int index; bool region; double pos, end; int number, color; std::string name; };
    std::vector<Mark> marks;
    if (int lock = 0; (plan.follows > 0 || plan.loops > 0) && ProjectSettingGuard::read("itemtimelock", lock) && lock != 0)
    {
        auto onLine = [](double t) { const double qn = TimeMap2_timeToQN(nullptr, t); return std::abs(qn - std::round(qn)) < 0.002; };
        Mark m{};
        const char* name = nullptr;
        for (int i = 0; m.index = i, EnumProjectMarkers3(nullptr, i, &m.region, &m.pos, &m.end, &name, &m.number, &m.color) > 0; ++i)
            if (m.pos > 0 && onLine(m.pos) && (!m.region || onLine(m.end)))
            {
                m.name = name ? name : "";
                m.pos = TimeMap2_timeToQN(nullptr, m.pos);
                m.end = m.region ? TimeMap2_timeToQN(nullptr, m.end) : 0;
                marks.push_back(m);
            }
    }

    Undo_BeginBlock2(nullptr);
    {
        RefreshGuard refreshGuard;
        MidiTiming played(plan.keep);
        TimebaseGuard timebaseGuard(plan);
        TempoMarker m;
        if (CountTempoTimeSigMarkers(nullptr) == 1 && readTempoMarker(0, m))
        {
            m.bpm = quarterBpm;
            writeTempoMarker(0, m);
        }
        else
            SetCurrentBPM(nullptr, quarterBpm, true);
        UpdateTimeline();
        // By index: two markers can have the same number. Sorted at the end, or the index changes
        for (const auto& m : marks)
            SetProjectMarkerByIndex2(nullptr, m.index, m.region, TimeMap2_QNToTime(nullptr, m.pos),
                                     m.region ? TimeMap2_QNToTime(nullptr, m.end) : 0, m.number, m.name.c_str(), m.color, 2);
        if (!marks.empty())
            SetProjectMarkerByIndex2(nullptr, -1, false, 0, 0, -1, "", 0, 2);
        played.restore();
    }
    Undo_EndBlock2(nullptr, "ReaBeat: Set project tempo", -1);
    return true;
}

double ReaperActions::firstDownbeatOff(MediaItem_Take* take, MediaItem* item, const BeatData& data)
{
    const auto beats = audibleBeats(data, SourceMap(take, item));
    if (beats.empty() || data.downbeats.empty())
        return 0;
    const double time = beats[firstDownbeat(beats)].time;
    return std::abs(nearestBarLine(time) - time);
}

std::vector<double> ReaperActions::beatTimes(MediaItem_Take* take, MediaItem* item, const BeatData& data)
{
    std::vector<double> times;
    for (const auto& b : audibleBeats(data, SourceMap(take, item)))
        times.push_back(b.time);
    return times;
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
    const SourceMap map(take, item);
    const auto beats = audibleBeats(data, map);
    const double bpm = beats.empty() ? projectBpmAt(map.itemStart()) : tempoUnder(beats, map.itemStart()).bpm;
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
                                        double src, double dst, const std::vector<MediaItem*>& companions)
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

    CompanionEdit others(item, take, companions);
    int idx = SetTakeStretchMarker(take, -1, dst, &src);
    others.follow(CompanionEdit::kMarkers);

    UpdateItemInProject(item);
    Undo_EndBlock2(nullptr, "ReaBeat: Add stretch marker", -1);

    return idx;
}

bool ReaperActions::moveOneStretchMarker(MediaItem_Take* take, MediaItem* item,
                                          double oldSrc, double newSrc, const std::vector<MediaItem*>& companions)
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

    CompanionEdit others(item, take, companions);
    SetTakeStretchMarker(take, targetIdx, newDst, &newSrc);
    others.follow(CompanionEdit::kMarkers);

    UpdateItemInProject(item);
    Undo_EndBlock2(nullptr, "ReaBeat: Move stretch marker", -1);

    return true;
}

bool ReaperActions::deleteOneStretchMarker(MediaItem_Take* take, MediaItem* item,
                                            double src, const std::vector<MediaItem*>& companions)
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

    CompanionEdit others(item, take, companions);
    int one = 1;
    DeleteTakeStretchMarkers(take, targetIdx, &one);
    others.follow(CompanionEdit::kMarkers);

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
    // Two versions of a project that are open at once have items with the same GUIDs
    char project[32] = {};
    std::snprintf(project, sizeof(project), "%p", static_cast<void*>(item ? GetItemProjectContext(item) : nullptr));
    return std::string(project) + itemGuid + takeGuid;
}
