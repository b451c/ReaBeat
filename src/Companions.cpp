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

} // namespace

std::vector<MediaItem*> Companions::of(MediaItem* item, const MediaItem* except)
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
    for (int i = 0; i < CountMediaItems(nullptr); ++i)
    {
        auto* other = GetMediaItem(nullptr, i);
        if (!other || other == item || other == except || !GetActiveTake(other))
            continue;
        const double otherGroup = GetMediaItemInfo_Value(other, "I_GROUPID");
        if (exceptGroup != 0 && otherGroup == exceptGroup && otherGroup != group)
            continue;
        const bool together = (group != 0 && otherGroup == group)
            || (selected && GetMediaItemInfo_Value(other, "B_UISEL") != 0);
        if (together && std::min(end(item), end(other)) - std::max(start(item), start(other)) > 0.010)
            found.push_back(other);
    }
    return found;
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
};

CompanionEdit::CompanionEdit(MediaItem* item, MediaItem_Take* take, const std::vector<MediaItem*>& companions)
    : state_(nullptr)
{
    if (companions.empty())
        return;
    std::vector<MediaItem*> midi;
    for (auto* other : companions)
        if (TakeIsMIDI(GetActiveTake(other)))
            midi.push_back(other);
    state_ = new State{item, take, start(item), rateOf(take), SourceMap(take, item), {}, MidiTiming(midi)};
    for (auto* other : companions)
    {
        auto* otherTake = GetActiveTake(other);
        state_->others.push_back({other, otherTake, start(other), rateOf(otherTake),
                                  SourceMap(otherTake, other).toSource(end(other)), TakeIsMIDI(otherTake)});
    }
}

CompanionEdit::~CompanionEdit() { delete state_; }

void CompanionEdit::follow(bool ends)
{
    if (!state_)
        return;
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
        {
            SetMediaItemTakeInfo_Value(other.take, "D_PLAYRATE", rate);
            SetMediaItemTakeInfo_Value(other.take, "B_PPITCH", 1.0);
        }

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

        if (ends)
            ReaperActions::keepEnd(other.take, other.item, other.sourceEnd);
        UpdateItemInProject(other.item);
    }
    state_->midi.restore(moved);
}
