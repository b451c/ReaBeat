#include "Companions.h"
#include "ActionRunner.h"
#include "MidiTiming.h"
#include "ReaperActions.h"

#include <algorithm>
#include <cmath>

namespace
{

double start(MediaItem* item) { return GetMediaItemInfo_Value(item, "D_POSITION"); }
double end(MediaItem* item) { return start(item) + GetMediaItemInfo_Value(item, "D_LENGTH"); }

double rateOf(MediaItem_Take* take)
{
    const double rate = GetMediaItemTakeInfo_Value(take, "D_PLAYRATE");
    return rate > 0 ? rate : 1.0;
}

std::string fileOf(MediaItem* item)
{
    auto* take = GetActiveTake(item);
    auto* source = take ? GetMediaItemTake_Source(take) : nullptr;
    char path[4096] = {};
    if (source && !TakeIsMIDI(take))
        GetMediaSourceFileName(source, path, sizeof(path));
    return path;
}

struct Point
{
    double time = 0, value = 0, tension = 0;
    int shape = 0;
    bool selected = false;
};

std::vector<Point> readPoints(TrackEnvelope* envelope, double from, double to)
{
    std::vector<Point> points;
    for (int i = 0; i < CountEnvelopePoints(envelope); ++i)
    {
        Point p;
        if (GetEnvelopePoint(envelope, i, &p.time, &p.value, &p.shape, &p.tension, &p.selected)
            && p.time >= from && p.time <= to)
            points.push_back(p);
    }
    return points;
}

void insertPoints(TrackEnvelope* envelope, const std::vector<Point>& points)
{
    bool noSort = true;
    for (const auto& p : points)
        InsertEnvelopePoint(envelope, p.time, p.value, p.shape, p.tension, p.selected, &noSort);
    Envelope_SortPoints(envelope);
}

// What an item carries along: its snap offset, the envelopes of the take, and with REAPER's
// option "Move envelope points with media items" the automation of the track below it
struct Belongings
{
    struct Envelope { TrackEnvelope* envelope; std::vector<Point> points; };
    MediaItem* item;
    MediaItem_Take* take;
    SourceMap before;
    double snap;
    std::vector<Envelope> ofTake, ofTrack;

    explicit Belongings(MediaItem* i)
        : item(i), take(GetActiveTake(i)), before(take, i), snap(GetMediaItemInfo_Value(i, "D_SNAPOFFSET"))
    {
        if (TakeIsMIDI(take))
            return;
        constexpr double kFar = 1e9;
        for (int e = 0; e < CountTakeEnvelopes(take); ++e)
            if (auto* envelope = GetTakeEnvelope(take, e))
                if (auto points = readPoints(envelope, -kFar, kFar); !points.empty())
                    ofTake.push_back({envelope, std::move(points)});
        auto* track = GetMediaItem_Track(item);
        if (GetToggleCommandState(40070) > 0)
            for (int e = 0; e < CountTrackEnvelopes(track); ++e)
                if (auto* envelope = GetTrackEnvelope(track, e))
                    if (auto points = readPoints(envelope, start(item) - 1e-6, end(item) + 1e-6); !points.empty())
                        ofTrack.push_back({envelope, std::move(points)});
    }

    void removeAutomation() const
    {
        for (const auto& e : ofTrack)
            DeleteEnvelopePointRange(e.envelope, before.itemStart() - 1e-6, before.itemEnd() + 2e-6);
    }

    void follow(bool markersChanged) const
    {
        const SourceMap after(take, item);
        auto moved = [&](double time) { return after.toTimeline(before.toSource(time)); };
        if (snap > 0)
            SetMediaItemInfo_Value(item, "D_SNAPOFFSET", std::max(0.0, moved(before.itemStart() + snap) - after.itemStart()));
        // Points of a take count from the item start in take time, so the rate alone moves them
        if (markersChanged)
            for (auto e : ofTake)
            {
                for (auto& p : e.points)
                    p.time = (moved(before.itemStart() + p.time / before.playrate()) - after.itemStart()) * after.playrate();
                DeleteEnvelopePointRange(e.envelope, -1e9, 1e9);
                insertPoints(e.envelope, e.points);
            }
        for (auto e : ofTrack)
        {
            for (auto& p : e.points)
                p.time = std::max(0.0, moved(p.time));
            // Old points where the item is now, but not those of a neighbour
            auto clear = [&](double from, double to)
            {
                auto* track = GetMediaItem_Track(item);
                for (int i = 0; i < CountMediaItems(nullptr); ++i)
                    if (auto* other = GetMediaItem(nullptr, i); other != item && GetMediaItem_Track(other) == track
                        && end(other) > from && start(other) < to)
                        return;
                if (to > from)
                    DeleteEnvelopePointRange(e.envelope, from, to);
            };
            clear(after.itemStart(), before.itemStart());
            clear(before.itemEnd(), after.itemEnd());
            insertPoints(e.envelope, e.points);
        }
    }
};

} // namespace

void setRateKeepingPitch(MediaItem_Take* take, double rate)
{
    const double old = rateOf(take);
    if (GetMediaItemTakeInfo_Value(take, "B_PPITCH") == 0 && std::abs(old - 1.0) > 1e-9)
        SetMediaItemTakeInfo_Value(take, "D_PITCH", GetMediaItemTakeInfo_Value(take, "D_PITCH") + 12 * std::log2(old));
    SetMediaItemTakeInfo_Value(take, "D_PLAYRATE", rate);
    SetMediaItemTakeInfo_Value(take, "B_PPITCH", 1.0);
}

std::vector<MediaItem*> Companions::of(MediaItem* item, const MediaItem* except, bool pieces)
{
    std::vector<MediaItem*> found;
    if (!item)
        return found;
    const bool selected = GetMediaItemInfo_Value(item, "B_UISEL") != 0;
    // Options: item grouping enabled. Switched off, the user wants to edit single items
    const double group = GetToggleCommandState(1156) != 0 ? GetMediaItemInfo_Value(item, "I_GROUPID") : 0;
    const double exceptGroup = except ? GetMediaItemInfo_Value(const_cast<MediaItem*>(except), "I_GROUPID") : 0;
    if (group == 0 && (!selected || CountSelectedMediaItems(nullptr) < 2))
        return found;
    // Everything about an item is read once: the window asks several times a second
    struct Place { MediaItem* item; double from, to, lane; MediaTrack* track; std::string file; };
    auto placeOf = [&](MediaItem* i)
    {
        return Place{i, start(i), end(i), GetMediaItemInfo_Value(i, "I_FIXEDLANE"), GetMediaItem_Track(i),
                     pieces ? fileOf(i) : std::string()};
    };
    std::vector<Place> candidates;
    for (int i = 0; i < CountMediaItems(nullptr); ++i)
    {
        auto* other = GetMediaItem(nullptr, i);
        if (!other || other == item || other == except || !GetActiveTake(other))
            continue;
        const double otherGroup = GetMediaItemInfo_Value(other, "I_GROUPID");
        if (exceptGroup != 0 && otherGroup == exceptGroup && otherGroup != group)
            continue;
        if ((group != 0 && otherGroup == group) || (selected && GetMediaItemInfo_Value(other, "B_UISEL") != 0))
            candidates.push_back(placeOf(other));
    }

    auto belongs = [&](const Place& a, const Place& b)
    {
        const double common = std::min(a.to, b.to) - std::max(a.from, b.from);
        // On one track two items follow each other: a crossfaded next song is another recording
        if (a.track == b.track && a.lane == b.lane)
            return pieces && common > -0.030 && !a.file.empty() && a.file == b.file;
        return common > 0.010;
    };
    std::vector<Place> reached{placeOf(item)};
    for (size_t next = 0; next < reached.size() && (pieces || next == 0); ++next)
    {
        const Place from = reached[next];
        for (auto& other : candidates)
            if (other.item && belongs(from, other))
            {
                reached.push_back(other);
                found.push_back(other.item);
                other.item = nullptr;
            }
        std::erase_if(candidates, [](const Place& p) { return !p.item; });
    }
    return found;
}

std::vector<MediaItem*> Companions::sameSpan(MediaItem* item)
{
    std::vector<MediaItem*> found;
    for (int i = 0; i < CountMediaItems(nullptr); ++i)
    {
        auto* other = GetMediaItem(nullptr, i);
        auto* take = other ? GetActiveTake(other) : nullptr;
        if (take && other != item && !TakeIsMIDI(take) && GetMediaItem_Track(other) != GetMediaItem_Track(item)
            && std::abs(start(other) - start(item)) < 0.001 && std::abs(end(other) - end(item)) < 0.001)
            found.push_back(other);
    }
    return found;
}

std::vector<MediaItem*> Companions::sameFile(MediaItem* item)
{
    std::vector<MediaItem*> found;
    if (const auto file = fileOf(item); !file.empty())
        for (int i = 0; i < CountMediaItems(nullptr); ++i)
            if (auto* other = GetMediaItem(nullptr, i); other && other != item && fileOf(other) == file)
                found.push_back(other);
    return found;
}

void Companions::lockToTime(MediaItem* item, double from, double to)
{
    const auto file = fileOf(item);
    for (int i = 0; i < CountMediaItems(nullptr); ++i)
    {
        auto* other = GetMediaItem(nullptr, i);
        auto* take = other ? GetActiveTake(other) : nullptr;
        // A timebase that the user gave to the item or its track stays
        if (!take || TakeIsMIDI(take) || GetMediaItemInfo_Value(other, "C_BEATATTACHMODE") >= 0
            || GetMediaTrackInfo_Value(GetMediaItem_Track(other), "C_BEATATTACHMODE") >= 0)
            continue;
        if (std::min(end(other), to) - std::max(start(other), from) > 0.010 || (!file.empty() && fileOf(other) == file))
            SetMediaItemInfo_Value(other, "C_BEATATTACHMODE", 0);
    }
}

std::string Companions::problem(const std::vector<MediaItem*>& items)
{
    for (auto* item : items)
    {
        auto* take = GetActiveTake(item);
        if ((static_cast<int>(GetMediaItemInfo_Value(item, "C_LOCK")) & 1) != 0)
            return "An item that is grouped or selected with it is locked - unlock it first";
        if (!TakeIsMIDI(take) && !ActionRunner::unsupportedSource(take).empty())
            return "An item that is grouped or selected with it is reversed or a section - glue it first";
    }
    return {};
}

struct CompanionEdit::State
{
    struct Other
    {
        MediaItem* item;
        MediaItem_Take* take;
        double pos, rate;
        double sourceEnd;       // where it ends in its source
        bool midi;
    };
    MediaItem* item;
    MediaItem_Take* take;
    double pos, rate;
    SourceMap before;
    std::vector<Other> others;
    MidiTiming midi;
    std::vector<Belongings> belongings;
    bool markers;           // the item had stretch markers
};

CompanionEdit::CompanionEdit(MediaItem* item, MediaItem_Take* take, const std::vector<MediaItem*>& companions)
    : state_(nullptr)
{
    std::vector<MediaItem*> midi;
    for (auto* other : companions)
        if (TakeIsMIDI(GetActiveTake(other)))
            midi.push_back(other);
    state_ = new State{item, take, start(item), rateOf(take), SourceMap(take, item), {}, MidiTiming(midi), {},
                       GetTakeNumStretchMarkers(take) > 0};
    state_->belongings.emplace_back(item);
    for (auto* other : companions)
    {
        auto* otherTake = GetActiveTake(other);
        state_->others.push_back({other, otherTake, start(other), rateOf(otherTake),
                                  SourceMap(otherTake, other).toSource(end(other)), TakeIsMIDI(otherTake)});
        state_->belongings.emplace_back(other);
        // A point on the joint of two pieces goes along once
        auto& added = state_->belongings.back();
        for (size_t i = 0; i + 1 < state_->belongings.size(); ++i)
            for (const auto& a : state_->belongings[i].ofTrack)
                for (auto& b : added.ofTrack)
                    if (a.envelope == b.envelope)
                        std::erase_if(b.points, [&](const Point& p)
                        { return std::any_of(a.points.begin(), a.points.end(), [&](const Point& q) { return p.time == q.time; }); });
    }
}

CompanionEdit::~CompanionEdit() { delete state_; }

void CompanionEdit::follow(Change change)
{
    const auto& s = *state_;
    const double newPos = start(s.item), newRate = rateOf(s.take);
    const double speed = newRate / s.rate;
    const SourceMap after(s.take, s.item);
    const double offs = GetMediaItemTakeInfo_Value(s.take, "D_STARTOFFS");

    // The same place in the recording, before and after
    auto moved = [&](double time) { return after.toTimeline(s.before.toSource(time)); };

    for (const auto& other : s.others)
    {
        // Without stretch markers all of them run side by side: the distance of their starts
        // only changes with the speed
        double pos = newPos + (other.pos - s.pos) / speed;
        if (other.midi)
        {
            const double from = std::max(0.0, moved(start(other.item))), to = moved(end(other.item));
            SetMediaItemInfo_Value(other.item, "D_POSITION", from);
            SetMediaItemInfo_Value(other.item, "D_LENGTH", std::max(0.01, to - from));
            continue;   // its notes: below
        }

        const double rate = other.rate * speed;
        double otherOffs = GetMediaItemTakeInfo_Value(other.take, "D_STARTOFFS");
        if (pos < 0)
        {
            // It starts before the analysed one, and there is no room before 0
            otherOffs -= pos * rate;
            SetMediaItemTakeInfo_Value(other.take, "D_STARTOFFS", otherOffs);
            pos = 0;
        }
        SetMediaItemInfo_Value(other.item, "D_POSITION", pos);
        if (std::abs(speed - 1.0) > 1e-9)
            setRateKeepingPitch(other.take, rate);
        if (change == kSpeed)
            continue;   // its length: below

        // Every marker of the analysed item, at the same moment of the recording and of the project
        struct Marker { double src, pos; };
        std::vector<Marker> markers;
        const int n = GetTakeNumStretchMarkers(s.take);
        for (int i = 0; i < n; ++i)
        {
            double at = 0, src = 0;
            if (GetTakeStretchMarker(s.take, i, &at, &src) < 0)
                continue;
            const double unstretched = newPos + (src - offs) / newRate;
            markers.push_back({otherOffs + (unstretched - pos) * rate, (newPos + at / newRate - pos) * rate});
        }
        // Its file begins or ends between two of them: one at the edge keeps the speed there
        const double length = [&] {
            bool quarters = false;
            auto* source = GetMediaItemTake_Source(other.take);
            return source ? GetMediaSourceLength(source, &quarters) : 0.0;
        }();
        auto cut = [&](double edge, bool front)
        {
            for (size_t i = 0; i + 1 < markers.size(); ++i)
            {
                const auto a = markers[i], b = markers[i + 1];
                if (a.src >= edge || b.src <= edge)
                    continue;
                const Marker m{edge, a.pos + (edge - a.src) / (b.src - a.src) * (b.pos - a.pos)};
                (front ? markers[i] : markers[i + 1]) = m;
                break;
            }
            std::erase_if(markers, [&](const Marker& m) { return front ? m.src < edge : m.src > edge; });
        };
        cut(0, true);
        if (length > 0)
            cut(length, false);

        const int old = GetTakeNumStretchMarkers(other.take);
        if (old > 0)
            DeleteTakeStretchMarkers(other.take, 0, &old);
        for (size_t i = 0; i < markers.size(); ++i)
            if (i == 0 || (markers[i].src - markers[i - 1].src > 0.002 && markers[i].pos - markers[i - 1].pos > 0.002))
                SetTakeStretchMarker(other.take, -1, markers[i].pos, &markers[i].src);
        if (n > 0)
            SetMediaItemTakeInfo_Value(other.take, "I_STRETCHFLAGS", GetMediaItemTakeInfo_Value(s.take, "I_STRETCHFLAGS"));

        if (change == kTiming)
            ReaperActions::keepEnd(other.take, other.item, other.sourceEnd);
        UpdateItemInProject(other.item);
    }
    // Pieces of one take make room for each other: first all of them move, then they get their ends
    if (change == kSpeed)
        for (const auto& other : s.others)
            if (!other.midi)
            {
                ReaperActions::keepEnd(other.take, other.item, other.sourceEnd);
                UpdateItemInProject(other.item);
            }
    state_->midi.restore(moved);

    // Other takes of the same pass that nobody changed yet get the new speed too, as with
    // REAPER's own rate actions. One that was matched before keeps its own
    if (std::abs(s.rate - 1.0) < 1e-9 && std::abs(speed - 1.0) > 1e-9)
        for (const auto& b : s.belongings)
            for (int t = 0; !TakeIsMIDI(b.take) && t < CountTakes(b.item); ++t)
                if (auto* take = GetTake(b.item, t); take && take != b.take && !TakeIsMIDI(take)
                    && std::abs(rateOf(take) - 1.0) < 1e-9 && GetTakeNumStretchMarkers(take) == 0)
                    setRateKeepingPitch(take, speed);

    for (const auto& b : s.belongings)
        b.removeAutomation();
    for (const auto& b : s.belongings)
        b.follow(change != kSpeed && (s.markers || GetTakeNumStretchMarkers(s.take) > 0));
}
