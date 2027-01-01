#include "Companions.h"
#include "ActionRunner.h"
#include "MidiTiming.h"
#include "ReaperActions.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace
{

Companions::TempoSource g_tempoOf;

double start(MediaItem* item) { return GetMediaItemInfo_Value(item, "D_POSITION"); }
double end(MediaItem* item) { return start(item) + GetMediaItemInfo_Value(item, "D_LENGTH"); }

double rateOf(MediaItem_Take* take)
{
    const double rate = GetMediaItemTakeInfo_Value(take, "D_PLAYRATE");
    return rate > 0 ? rate : 1.0;
}

// The same part of files of the same length, as microphones of one recording have it. Parts of two
// songs can have the same start and end in the project, but not this
bool sameCut(MediaItem* a, MediaItem* b)
{
    auto cut = [](MediaItem* item)
    {
        auto* take = GetActiveTake(item);
        auto* source = take ? GetMediaItemTake_Source(take) : nullptr;
        bool isQN = false;
        return std::pair(source ? GetMediaSourceLength(source, &isQN) : -1.0, take ? GetMediaItemTakeInfo_Value(take, "D_STARTOFFS") : 0.0);
    };
    const auto x = cut(a), y = cut(b);
    return std::abs(x.first - y.first) < 0.001 && std::abs(x.second - y.second) < 0.001;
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

    // Old points where the item is now, but not those of a neighbour
    void clearAutomation() const
    {
        const SourceMap after(take, item);
        auto* track = GetMediaItem_Track(item);
        for (const auto& e : ofTrack)
            for (const auto& [from, to] : {std::pair{after.itemStart(), before.itemStart()}, std::pair{before.itemEnd(), after.itemEnd()}})
            {
                bool used = to <= from;
                for (int i = 0; !used && i < CountMediaItems(nullptr); ++i)
                    if (auto* other = GetMediaItem(nullptr, i); other != item && GetMediaItem_Track(other) == track
                        && end(other) > from && start(other) < to)
                        used = true;
                if (!used)
                    DeleteEnvelopePointRange(e.envelope, from, to);
            }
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
            insertPoints(e.envelope, e.points);
        }
    }
};

struct Marker { double src, pos, slope; };

std::vector<Marker> readMarkers(MediaItem_Take* take)
{
    std::vector<Marker> markers;
    for (int i = 0; i < GetTakeNumStretchMarkers(take); ++i)
        if (Marker m{}; GetTakeStretchMarker(take, i, &m.pos, &m.src) >= 0)
        {
            m.slope = GetTakeStretchMarkerSlope(take, i);
            markers.push_back(m);
        }
    return markers;
}

void writeMarkers(MediaItem_Take* take, const std::vector<Marker>& markers)
{
    if (const int old = GetTakeNumStretchMarkers(take); old > 0)
        DeleteTakeStretchMarkers(take, 0, &old);
    for (const auto& m : markers)
        SetTakeStretchMarker(take, -1, m.pos, &m.src);
    for (int i = 0; i < GetTakeNumStretchMarkers(take) && i < static_cast<int>(markers.size()); ++i)
        if (const double slope = markers[static_cast<size_t>(i)].slope; slope != 0)
            SetTakeStretchMarkerSlope(take, i, slope);
}

// Where an item is and how it plays its source
struct Playing
{
    double pos, rate, offs;
    Playing(MediaItem* item, MediaItem_Take* take)
        : pos(start(item)), rate(rateOf(take)), offs(GetMediaItemTakeInfo_Value(take, "D_STARTOFFS")) {}
};

// The markers of one item for another that was recorded with it: at the same moments of the
// recording and of the project. fileEnd: of the other, 0 = it is looped.
std::vector<Marker> markersFor(const std::vector<Marker>& all, const Playing& item, const Playing& other, double fileEnd)
{
    std::vector<Marker> markers;
    for (const auto& m : all)
    {
        const double unstretched = item.pos + (m.src - item.offs) / item.rate;
        markers.push_back({other.offs + (unstretched - other.pos) * other.rate,
                           (item.pos + m.pos / item.rate - other.pos) * other.rate, m.slope});
    }
    // Its file begins or ends between two of them: one at the edge keeps the speed there
    auto cut = [&](double edge, bool front)
    {
        for (size_t i = 0; i + 1 < markers.size(); ++i)
        {
            const auto a = markers[i], b = markers[i + 1];
            if (a.src >= edge || b.src <= edge)
                continue;
            const Marker m{edge, a.pos + (edge - a.src) / (b.src - a.src) * (b.pos - a.pos), 0};
            (front ? markers[i] : markers[i + 1]) = m;
            break;
        }
        std::erase_if(markers, [&](const Marker& m) { return front ? m.src < edge : m.src > edge; });
    };
    cut(0, true);
    if (fileEnd > 0)
        cut(fileEnd, false);
    std::vector<Marker> apart;
    for (const auto& m : markers)
        if (apart.empty() || (m.src - apart.back().src > 0.002 && m.pos - apart.back().pos > 0.002))
            apart.push_back(m);
    return apart;
}

double fileEndOf(MediaItem* item, MediaItem_Take* take)
{
    bool quarters = false;
    auto* source = GetMediaItemTake_Source(take);
    return source && ActionRunner::loopLength(item, take) <= 0 ? GetMediaSourceLength(source, &quarters) : 0;
}

double groupOf(MediaItem* item) { return GetMediaItemInfo_Value(item, "I_GROUPID"); }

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
    const double group = GetToggleCommandState(1156) != 0 ? groupOf(item) : 0;
    const double exceptGroup = except ? groupOf(const_cast<MediaItem*>(except)) : 0;
    if (group == 0 && (!selected || CountSelectedMediaItems(nullptr) < 2))
        return found;
    // Everything about an item is read once: the window asks several times a second
    struct Place { MediaItem* item; double from, to, lane; MediaTrack* track; std::string file; };
    auto placeOf = [&](MediaItem* i)
    {
        return Place{i, start(i), end(i), GetMediaItemInfo_Value(i, "I_FIXEDLANE"), GetMediaItem_Track(i),
                     pieces ? fileOf(i) : std::string()};
    };
    const double tempo = selected && g_tempoOf ? g_tempoOf(item) : 0;
    const auto file = tempo > 0 ? fileOf(item) : std::string();
    auto anotherTempo = [&](MediaItem* other)
    {
        // Detected wrongly on one microphone, or a take that breathes
        if (std::abs(start(other) - start(item)) < 0.001 && std::abs(end(other) - end(item)) < 0.001 && sameCut(other, item))
            return false;
        if (!file.empty() && fileOf(other) == file)
            return false;
        const double its = tempo > 0 ? g_tempoOf(other) : 0;
        const double octaves = its > 0 ? std::log2(its / tempo) : 0;
        return std::abs(octaves - std::round(octaves)) > std::log2(1.03);
    };
    std::vector<Place> candidates;
    for (int i = 0; i < CountMediaItems(nullptr); ++i)
    {
        auto* other = GetMediaItem(nullptr, i);
        if (!other || other == item || other == except || !GetActiveTake(other))
            continue;
        const double otherGroup = groupOf(other);
        if (exceptGroup != 0 && otherGroup == exceptGroup && otherGroup != group)
            continue;
        if ((group != 0 && otherGroup == group)
            || (selected && GetMediaItemInfo_Value(other, "B_UISEL") != 0 && !TakeIsMIDI(GetActiveTake(other)) && !anotherTempo(other)))
            candidates.push_back(placeOf(other));
    }

    // own: a is the item or another piece of its take. What lies beside the piece of another
    // track need not have anything to do with the item
    auto belongs = [&](const Place& a, const Place& b, bool own)
    {
        const double common = std::min(a.to, b.to) - std::max(a.from, b.from);
        // On one track two items follow each other: a crossfaded next song is another recording
        if (a.track == b.track && a.lane == b.lane)
            return pieces && common > -0.030 && !a.file.empty() && a.file == b.file;
        return own && common > 0.010;
    };
    std::vector<Place> reached{placeOf(item)};
    const Place first = reached.front();
    for (size_t next = 0; next < reached.size() && (pieces || next == 0); ++next)
    {
        const Place from = reached[next];
        const bool own = next == 0 || (from.track == first.track && from.lane == first.lane && from.file == first.file);
        for (auto& other : candidates)
            if (other.item && belongs(from, other, own))
            {
                reached.push_back(other);
                found.push_back(other.item);
                other.item = nullptr;
            }
        std::erase_if(candidates, [](const Place& p) { return !p.item; });
    }
    return found;
}

Companions::TempoSource Companions::setTempoSource(TempoSource source) { return std::exchange(g_tempoOf, std::move(source)); }

Companions::LeftMidi Companions::withPlayedMidi(std::vector<MediaItem*>& items, MediaItem* item, const MediaItem* except, const std::vector<double>& beats)
{
    LeftMidi left;
    if (GetMediaItemInfo_Value(item, "B_UISEL") != 0)
        for (int i = 0; i < CountSelectedMediaItems(nullptr); ++i)
        {
            auto* other = GetSelectedMediaItem(nullptr, i);
            auto* take = other ? GetActiveTake(other) : nullptr;
            if (take && TakeIsMIDI(take) && other != except && std::find(items.begin(), items.end(), other) == items.end()
                && std::min(end(item), end(other)) - std::max(start(item), start(other)) > 0.010)
            {
                const auto belongs = MidiTiming::belongsTo(other, beats);
                if (belongs == MidiFit::Belongs::kRecording)
                    items.push_back(other);
                else if (belongs == MidiFit::Belongs::kUnknown)
                    ++left.unsure;
            }
        }
    left.fixed = MidiTiming::dropFixed(items);
    return left;
}

void Companions::share(std::vector<MediaItem*>& ofA, MediaItem* a, std::vector<MediaItem*>& ofB, MediaItem* b)
{
    auto distance = [](MediaItem* x, MediaItem* y)
    {
        const double edges = std::abs(start(x) - start(y)) + std::abs(end(x) - end(y));
        auto number = [](MediaItem* i) { return GetMediaTrackInfo_Value(GetMediaItem_Track(i), "IP_TRACKNUMBER"); };
        return std::pair(edges < 0.002 ? 0.0 : edges, std::abs(number(x) - number(y)));
    };
    auto belongsTo = [&](MediaItem* item, MediaItem* own, MediaItem* other)
    {
        const double group = groupOf(item);
        if (group != 0 && groupOf(own) != groupOf(other) && (group == groupOf(own) || group == groupOf(other)))
            return group == groupOf(own);
        return distance(item, own) <= distance(item, other);
    };
    auto sort = [&](std::vector<MediaItem*>& from, MediaItem* own, std::vector<MediaItem*>& to, MediaItem* other)
    {
        for (size_t i = from.size(); i-- > 0;)
        {
            auto* item = from[i];
            const auto there = std::find(to.begin(), to.end(), item);
            if (belongsTo(item, own, other))
            {
                if (there != to.end())
                    to.erase(there);
                continue;
            }
            // Not in both lists: only with the very start and end of the other one, and not of its own
            if (there == to.end() && (distance(item, other).first > 0 || distance(item, own).first <= 0))
                continue;
            if (there == to.end())
                to.push_back(item);
            from.erase(from.begin() + static_cast<std::ptrdiff_t>(i));
        }
    };
    sort(ofA, a, ofB, b);
    sort(ofB, b, ofA, a);
}

std::vector<MediaItem*> Companions::inStep(MediaItem* item, MediaItem_Take* take, const std::vector<MediaItem*>& companions)
{
    std::vector<MediaItem*> found;
    const auto own = readMarkers(take);
    for (auto* other : companions)
    {
        auto* otherTake = GetActiveTake(other);
        if (TakeIsMIDI(otherTake))
        {
            found.push_back(other);
            continue;
        }
        const auto expected = markersFor(own, Playing(item, take), Playing(other, otherTake), fileEndOf(other, otherTake));
        const auto markers = readMarkers(otherTake);
        if (std::equal(markers.begin(), markers.end(), expected.begin(), expected.end(), [](const Marker& a, const Marker& b)
                       { return std::abs(a.src - b.src) < 0.002 && std::abs(a.pos - b.pos) < 0.002; }))
            found.push_back(other);
    }
    MidiTiming::dropFixed(found);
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
        double fileEnd;         // of its source, 0 = looped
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
                                  SourceMap(otherTake, other).toSource(end(other)), fileEndOf(other, otherTake),
                                  TakeIsMIDI(otherTake)});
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

double CompanionEdit::lead(double speed) const
{
    double most = 0;
    for (const auto& other : state_->others)
        most = std::max(most, (state_->pos - other.pos) / speed);
    return most;
}

double CompanionEdit::follow(Change change)
{
    const auto& s = *state_;
    const double newPos = start(s.item), newRate = rateOf(s.take);
    const double speed = newRate / s.rate;
    const SourceMap after(s.take, s.item);
    const auto markers = readMarkers(s.take);
    double lost = 0;
    std::vector<MediaItem*> cutAtStart, together{s.item};
    for (const auto& other : s.others)
        together.push_back(other.item);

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
            lost = std::max(lost, from - moved(start(other.item)));
            SetMediaItemInfo_Value(other.item, "D_POSITION", from);
            SetMediaItemInfo_Value(other.item, "D_LENGTH", std::max(0.01, to - from));
            continue;   // its notes: below
        }

        const double rate = other.rate * speed;
        if (pos < 0)
        {
            // It starts before the analysed one, and there is no room before 0
            SetMediaItemTakeInfo_Value(other.take, "D_STARTOFFS", GetMediaItemTakeInfo_Value(other.take, "D_STARTOFFS") - pos * rate);
            if (change == kSpeed)
            {
                // Its own markers count from its start
                auto its = readMarkers(other.take);
                for (auto& m : its)
                    m.pos += pos * rate;
                if (!its.empty())
                    writeMarkers(other.take, its);
                cutAtStart.push_back(other.item);
            }
            lost = std::max(lost, -pos);
            pos = 0;
        }
        SetMediaItemInfo_Value(other.item, "D_POSITION", pos);
        if (std::abs(speed - 1.0) > 1e-9)
            setRateKeepingPitch(other.take, rate);
        if (change == kSpeed)
            continue;   // its length: below

        writeMarkers(other.take, markersFor(markers, Playing(s.item, s.take), Playing(other.item, other.take), other.fileEnd));
        if (!markers.empty())
            SetMediaItemTakeInfo_Value(other.take, "I_STRETCHFLAGS", GetMediaItemTakeInfo_Value(s.take, "I_STRETCHFLAGS"));

        if (change == kTiming)
            lost = std::max(lost, ReaperActions::keepEnd(other.take, other.item, other.sourceEnd));
        UpdateItemInProject(other.item);
    }
    // Pieces of one take make room for each other: first all of them move, then they get their
    // ends. Where two of them are crossfaded they still are
    if (change == kSpeed)
        for (const auto& other : s.others)
            if (!other.midi)
            {
                lost = std::max(lost, ReaperActions::keepEnd(other.take, other.item, other.sourceEnd, together));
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
        b.clearAutomation();
    for (const auto& b : s.belongings)
        b.follow((change != kSpeed && (s.markers || !markers.empty()))
                 || std::find(cutAtStart.begin(), cutAtStart.end(), b.item) != cutAtStart.end());
    return lost;
}
