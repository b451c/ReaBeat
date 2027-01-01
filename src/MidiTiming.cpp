#include "MidiTiming.h"
#include "MidiFit.h"
#include "ReaperOptional.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <optional>
#include <string>

namespace
{

constexpr double kSame = 0.001;

struct RawEvent { double ppq; char flag; std::vector<char> message; };

// All events of a take, text and controllers too. The last one marks the end of the source.
std::vector<RawEvent> readEvents(MediaItem_Take* take)
{
    std::vector<char> buf(1 << 16);
    int size = 0, notes = 0, controllers = 0, texts = 0;
    // A take whose .mid file is missing has none: no larger buffer will help
    const bool any = MIDI_CountEvts(take, &notes, &controllers, &texts) > 0;
    for (;;)
    {
        size = static_cast<int>(buf.size());
        if (MIDI_GetAllEvts(take, buf.data(), &size) && size < static_cast<int>(buf.size()))
            break;
        if (!any || buf.size() >= (1u << 28))
            return {};
        buf.resize(buf.size() * 4);
    }

    // { int offset, char flag, int length, char message[length] }, not aligned
    std::vector<RawEvent> events;
    double ppq = 0;
    for (int at = 0; at + 9 <= size;)
    {
        int offset = 0, length = 0;
        std::memcpy(&offset, &buf[static_cast<size_t>(at)], 4);
        const char flag = buf[static_cast<size_t>(at) + 4];
        std::memcpy(&length, &buf[static_cast<size_t>(at) + 5], 4);
        at += 9;
        if (length < 0 || at + length > size)
            return {};
        ppq += offset;
        events.push_back({ppq, flag, {buf.begin() + at, buf.begin() + at + length}});
        at += length;
    }
    return events;
}

bool isNoteOn(const std::vector<char>& message)
{
    return message.size() >= 3 && (static_cast<unsigned char>(message[0]) & 0xF0) == 0x90 && message[2] != 0;
}

double itemStart(MediaItem* item) { return GetMediaItemInfo_Value(item, "D_POSITION"); }
double itemEnd(MediaItem* item) { return itemStart(item) + GetMediaItemInfo_Value(item, "D_LENGTH"); }

// The times of the notes one hears, chords as one
std::vector<double> onsets(MediaItem* item, MediaItem_Take* take)
{
    std::vector<double> times;
    for (const auto& e : readEvents(take))
        if (isNoteOn(e.message))
        {
            const double t = MIDI_GetProjTimeFromPPQPos(take, e.ppq);
            if (t >= itemStart(item) - kSame && t < itemEnd(item))
                times.push_back(t);
        }
    std::sort(times.begin(), times.end());
    std::vector<double> chords;
    for (double t : times)
        if (chords.empty() || t - chords.back() > MidiFit::kChord)
            chords.push_back(t);
    return chords;
}

// The item repeats a short source: the same notes in every pass, so they can only follow the
// grid. (GetMediaSourceLength still gives the old length right after the notes were written.)
bool isLooped(MediaItem* item, MediaItem_Take* take)
{
    if (GetMediaItemInfo_Value(item, "B_LOOPSRC") == 0)
        return false;
    const auto events = readEvents(take);
    return !events.empty() && MIDI_GetProjTimeFromPPQPos(take, events.back().ppq) < itemEnd(item) - 0.010;
}

// Takes of one pool share their notes. Empty: cannot tell.
std::string poolOf(MediaItem* item, MediaItem_Take* take)
{
    char guid[64] = {};
    GetSetMediaItemTakeInfo_String(take, "GUID", guid, false);
    std::vector<char> buf(1 << 16);
    for (;;)
    {
        if (!GetItemStateChunk(item, buf.data(), static_cast<int>(buf.size()), false))
            return {};
        if (std::strlen(buf.data()) < buf.size() - 2 || buf.size() >= (1u << 28))
            break;
        buf.resize(buf.size() * 4);
    }
    const std::string chunk(buf.data());
    const size_t own = guid[0] ? chunk.find(guid) : std::string::npos;
    const size_t at = own == std::string::npos ? own : chunk.find("POOLEDEVTS ", own);
    return at == std::string::npos ? std::string() : chunk.substr(at + 11, 38);
}

// How many takes of the project play the notes of each pool
std::map<std::string, int> poolSizes()
{
    std::map<std::string, int> pools;
    for (int i = 0; i < CountMediaItems(nullptr); ++i)
        if (auto* item = GetMediaItem(nullptr, i))
            for (int t = 0; t < CountTakes(item); ++t)
                if (auto* take = GetTake(item, t); take && TakeIsMIDI(take))
                    ++pools[poolOf(item, take)];
    pools.erase(std::string());
    return pools;
}

bool isShared(MediaItem* item, MediaItem_Take* take, const std::map<std::string, int>& pools)
{
    const auto it = pools.find(poolOf(item, take));
    return it != pools.end() && it->second > 1;
}

bool onBeatLine(double time)
{
    const double qn = TimeMap2_timeToQN(nullptr, time);
    return std::abs(qn - std::round(qn)) < 0.002;
}

// A file of whole beats, on the beat lines of the project: programmed like MIDI
bool isGridLoop(MediaItem* item, MediaItem_Take* take)
{
    auto* source = GetMediaItemTake_Source(take);
    bool quarters = false, reversed = false;
    double offs = 0, len = 0;
    if (!source || PCM_Source_GetSectionInfo(source, &offs, &len, &reversed))
        return false;
    const double length = GetMediaSourceLength(source, &quarters), rate = GetMediaItemTakeInfo_Value(take, "D_PLAYRATE");
    const double start = itemStart(item);
    if (quarters || length <= 0 || rate <= 0 || GetTakeNumStretchMarkers(take) > 0 || !onBeatLine(start) || !onBeatLine(itemEnd(item)))
        return false;
    const double beats = TimeMap2_timeToQN(nullptr, start + length / rate) - TimeMap2_timeToQN(nullptr, start);
    return beats > 0.9 && std::abs(beats - std::round(beats)) < 0.01;
}

// The same notes on the project grid and in the beats of the recording
struct Evidence
{
    std::vector<MidiFit::Place> grid, recording;

    void add(const std::vector<double>& times, const std::vector<double>& beats)
    {
        if (beats.size() < 2)
            return;
        for (double t : times)
        {
            const auto next = std::upper_bound(beats.begin() + 1, beats.end() - 1, t);
            const double a = *(next - 1), length = *next - a;
            if (length <= 0 || t < a - length || t > *next + length)
                continue;   // the recording does not play there
            const double qn = TimeMap2_timeToQN(nullptr, t);
            const double quarter = TimeMap2_QNToTime(nullptr, qn + 0.5) - TimeMap2_QNToTime(nullptr, qn - 0.5);
            grid.push_back({qn, quarter});
            recording.push_back({static_cast<double>(next - 1 - beats.begin()) + (t - a) / length, length});
        }
    }
    MidiFit::Belongs verdict() const { return MidiFit::judge(grid, recording); }
};

} // namespace

bool MidiPlan::isFollowing(const MediaItem* item) const
{
    return std::find(follow.begin(), follow.end(), item) != follow.end();
}

bool MidiPlan::isFollowing(const MediaTrack* track) const
{
    return std::find(tracks.begin(), tracks.end(), track) != tracks.end();
}

MidiPlan planMidi(const MidiChange& change)
{
    struct Entry
    {
        MediaItem* item;
        MediaItem_Take* take;
        int timebase;               // of the item or its track, -1 = that of the project
        bool looped, shared;
        Evidence evidence;
        MidiFit::Belongs belongs = MidiFit::Belongs::kUnknown;
        bool follows = true;
    };
    MidiPlan plan;
    const bool projectOnBeats = [] {
        int size = 0;
        const int offs = g_reaperOptional.projectconfig_var_getoffs
            ? g_reaperOptional.projectconfig_var_getoffs("itemtimelock", &size) : 0;
        const auto* var = offs > 0 && g_reaperOptional.projectconfig_var_addr
            ? static_cast<const int*>(g_reaperOptional.projectconfig_var_addr(nullptr, offs)) : nullptr;
        return !var || *var != 0;
    }();

    std::map<MediaTrack*, std::vector<Entry>> tracks;
    std::map<MediaTrack*, bool> hasOther;
    bool audioBehind = false;
    const auto pools = poolSizes();
    const int n = CountMediaItems(nullptr);
    for (int i = 0; i < n; ++i)
    {
        auto* item = GetMediaItem(nullptr, i);
        auto* take = item ? GetActiveTake(item) : nullptr;
        if (!take)
            continue;
        auto* track = GetMediaItem_Track(item);
        double timebase = GetMediaItemInfo_Value(item, "C_BEATATTACHMODE");
        if (timebase < 0)
            timebase = GetMediaTrackInfo_Value(track, "C_BEATATTACHMODE");
        if (!TakeIsMIDI(take))
        {
            if (change.withLoops && (timebase < 0 ? projectOnBeats : timebase > 0) && isGridLoop(item, take)
                && std::find(change.withAudio.begin(), change.withAudio.end(), item) == change.withAudio.end())
            {
                plan.follow.push_back(item);
                ++plan.loops;
                tracks[track];  // its automation: below
                continue;
            }
            hasOther[track] = true;
            audioBehind |= change.keepsBehind && itemStart(item) >= change.to - kSame;
            continue;
        }
        tracks[track].push_back({item, take, static_cast<int>(timebase), isLooped(item, take), isShared(item, take, pools), {}});
    }

    for (auto& [track, entries] : tracks)
    {
        std::sort(entries.begin(), entries.end(),
                  [](const Entry& a, const Entry& b) { return itemStart(a.item) < itemStart(b.item); });

        // A short item tells little: then all items of the track together do
        Evidence whole;
        for (auto& e : entries)
            if (change.mode == MidiMode::kAuto && e.timebase < 0 && !e.looped)
            {
                const auto times = onsets(e.item, e.take);
                e.evidence.add(times, change.beats);
                e.belongs = e.evidence.verdict();
                whole.add(times, change.beats);
            }
        const auto together = whole.verdict();

        const Entry* before = nullptr;
        bool allFollow = true;
        for (auto& e : entries)
        {
            const double start = itemStart(e.item), end = itemEnd(e.item);
            if (e.timebase >= 0)
                e.follows = e.timebase != 0;    // set by the user for this very item or track
            else if (change.mode == MidiMode::kAuto
                     && std::find(change.withAudio.begin(), change.withAudio.end(), e.item) != change.withAudio.end())
                e.follows = false;
            else if (e.looped)
                e.follows = true;
            else if (change.mode != MidiMode::kAuto)
                e.follows = change.mode == MidiMode::kFollowGrid;
            else
            {
                const auto belongs = e.belongs != MidiFit::Belongs::kUnknown ? e.belongs : together;
                e.follows = belongs == MidiFit::Belongs::kGrid
                    || (belongs == MidiFit::Belongs::kUnknown
                        && (projectOnBeats || (onBeatLine(start) && onBeatLine(end))));
            }

            // Its notes cannot be put back where they were (see MidiTiming::dropFixed)
            const bool cannotKeep = e.looped || e.shared;
            if (cannotKeep && e.timebase < 0)
                e.follows = true;

            // Another song behind the recording keeps its grid, so its MIDI stays with its
            // audio. A part that goes on from the changed bars without a gap goes with them
            const bool behind = change.keepsBehind && start >= change.to - kSame;
            if (behind && e.follows && e.timebase < 0 && audioBehind
                && !(before && before->follows && start - itemEnd(before->item) < 0.010))
                e.follows = false;

            (e.follows ? plan.follow : plan.keep).push_back(e.item);
            allFollow &= e.follows;
            if (end > change.from + kSame && !(!e.follows && (behind || cannotKeep)))
                ++(e.follows ? plan.follows : plan.keeps);
            before = &e;
        }
        if (allFollow && !hasOther[track] && GetMediaTrackInfo_Value(track, "C_BEATATTACHMODE") != 0)
            plan.tracks.push_back(track);
    }
    return plan;
}

MidiTiming::MidiTiming(const std::vector<MediaItem*>& items)
{
    const auto pools = items.empty() ? std::map<std::string, int>() : poolSizes();
    for (auto* item : items)
    {
        for (int i = 0; i < CountTakes(item); ++i)
        {
            auto* take = GetTake(item, i);
            if (!take || !TakeIsMIDI(take) || isShared(item, take, pools) || isLooped(item, take))
                continue;
            Part part{item, take, {}};
            for (auto& e : readEvents(take))
                part.events.push_back({MIDI_GetProjTimeFromPPQPos(take, e.ppq), e.flag, std::move(e.message)});
            if (!part.events.empty())
                parts_.push_back(std::move(part));
        }
    }
}

int MidiTiming::dropFixed(std::vector<MediaItem*>& items)
{
    if (std::none_of(items.begin(), items.end(), [](MediaItem* i) { return TakeIsMIDI(GetActiveTake(i)); }))
        return 0;
    const auto pools = poolSizes();
    return static_cast<int>(std::erase_if(items, [&](MediaItem* i)
    {
        auto* take = GetActiveTake(i);
        return TakeIsMIDI(take) && (isLooped(i, take) || isShared(i, take, pools));
    }));
}

bool MidiTiming::playedWith(MediaItem* item, const std::vector<double>& beats)
{
    Evidence evidence;
    if (auto* take = GetActiveTake(item))
        evidence.add(onsets(item, take), beats);
    return evidence.verdict() == MidiFit::Belongs::kRecording;
}

void MidiTiming::restore(const std::function<double(double)>& warp)
{
    for (const auto& part : parts_)
    {
        std::vector<double> ppq;
        auto place = [&] {
            ppq.clear();
            for (const auto& e : part.events)
                ppq.push_back(MIDI_GetPPQPosFromProjTime(part.take, warp ? warp(e.time) : e.time));
        };
        place();
        // Notes before the start of a trimmed item, which nobody hears, can get a place before
        // the start of the source: let it begin earlier
        for (int i = 0; i < 3 && ppq.front() < -0.5; ++i)
        {
            const double rate = GetMediaItemTakeInfo_Value(part.take, "D_PLAYRATE");
            const double lack = MIDI_GetProjTimeFromPPQPos(part.take, 0)
                              - (warp ? warp(part.events.front().time) : part.events.front().time);
            SetMediaItemTakeInfo_Value(part.take, "D_STARTOFFS",
                GetMediaItemTakeInfo_Value(part.take, "D_STARTOFFS") + lack * (rate > 0 ? rate : 1.0));
            place();
        }

        std::vector<char> buf;
        int last = 0;
        bool changed = false;
        const auto now = readEvents(part.take);
        for (size_t i = 0; i < part.events.size(); ++i)
        {
            const auto& e = part.events[i];
            const int at = std::max(last, static_cast<int>(std::lround(ppq[i])));
            changed |= i >= now.size() || std::abs(now[i].ppq - at) > 0.5;
            const int offset = at - last, length = static_cast<int>(e.message.size());
            last = at;
            const size_t head = buf.size();
            buf.resize(head + 9);
            std::memcpy(&buf[head], &offset, 4);
            buf[head + 4] = e.flag;
            std::memcpy(&buf[head + 5], &length, 4);
            buf.insert(buf.end(), e.message.begin(), e.message.end());
        }
        if (changed && MIDI_SetAllEvts(part.take, buf.data(), static_cast<int>(buf.size())))
            UpdateItemInProject(part.item);
    }
}
