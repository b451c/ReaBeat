#include "ActionRunner.h"
#include "Companions.h"
#include "Meter.h"
#include "MidiTiming.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <optional>

namespace
{

using ActionRunner::Level;
using ActionRunner::Result;

std::string format(const char* fmt, ...)
{
    char buf[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    return buf;
}

Result fail(Level level, std::string message) { return {0, level, std::move(message)}; }

bool isLocked(MediaItem* item)
{
    return (static_cast<int>(GetMediaItemInfo_Value(item, "C_LOCK")) & 1) != 0;
}

// What happened to the MIDI items where the tempo changed
std::string midiText(const ReaperActions::MidiResult& midi)
{
    auto items = [](int n) { return format("%d item%s", n, n == 1 ? "" : "s"); };
    if (midi.follows > 0 && midi.keeps > 0)
        return format(". MIDI: %s on the new grid, %s as played", items(midi.follows).c_str(), items(midi.keeps).c_str());
    if (midi.follows > 0)
        return format(". MIDI: %s on the new grid", items(midi.follows).c_str());
    if (midi.keeps > 0)
        return format(". MIDI: %s as played", items(midi.keeps).c_str());
    return {};
}

// The detection can hear a slow song in double time, or a fast one in half time. The user does
// not want it half as fast for that: 1/2, 1 or 2, whatever needs the smaller change
double octaveFor(double ratio)
{
    for (const double octave : {0.5, 2.0})
        if (std::abs(std::log2(ratio)) > 0.5 && std::abs(std::log2(ratio / octave)) < std::log2(1.25))
            return octave;
    return 1.0;
}

// Seconds that two items of one track sound at the same time: with the next one and the one before
struct Overlap { double next = 0, before = 0; };
Overlap overlapOf(MediaItem* item)
{
    Overlap o;
    const double start = GetMediaItemInfo_Value(item, "D_POSITION"), end = start + GetMediaItemInfo_Value(item, "D_LENGTH");
    auto* track = GetMediaItem_Track(item);
    for (int i = 0; i < CountTrackMediaItems(track); ++i)
    {
        auto* other = GetTrackMediaItem(track, i);
        if (!other || other == item || GetMediaItemInfo_Value(other, "I_FIXEDLANE") != GetMediaItemInfo_Value(item, "I_FIXEDLANE"))
            continue;
        const double from = GetMediaItemInfo_Value(other, "D_POSITION"), to = from + GetMediaItemInfo_Value(other, "D_LENGTH");
        auto& side = from + to > start + end ? o.next : o.before;
        side = std::max(side, std::min(to, end) - std::max(from, start));
    }
    return o;
}

// Beats of a looped item: the same in every pass
BeatData allPasses(const BeatData& data, double sourceLength, double sourceEnd)
{
    BeatData all = data;
    const int passes = static_cast<int>(std::min(2000.0, std::ceil(sourceEnd / sourceLength)));
    for (int pass = 1; pass < passes && all.beats.size() < 100000; ++pass)
    {
        for (float b : data.beats)
            all.beats.push_back(static_cast<float>(b + pass * sourceLength));
        for (float b : data.downbeats)
            all.downbeats.push_back(static_cast<float>(b + pass * sourceLength));
    }
    return all;
}

bool extremeRatio(double r) { return r < 0.25 || r > 4.0; }

bool tempoOutOfRange(double bpm)
{
    return !(bpm >= ReaperActions::kMinBpm && bpm <= ReaperActions::kMaxBpm);
}

// What the user should know about the items around: appended to the status
std::string around(const Overlap& before, const Overlap& after, int leftAlone, int unchanged, const Companions::LeftMidi& midi, double lost)
{
    std::string text;
    if (lost > 0.030)
        text += format(", up to %.0f ms of the items beside it had no room", lost * 1000);
    if (after.next > before.next + 0.030)
        text += format(", now runs %.2f s into the next item", after.next);
    if (after.before > before.before + 0.030)
        text += format(", now begins %.2f s before the previous item ends", after.before);
    if (leftAlone > 0)
        text += format(". %d other item%s with the same start and end stayed as %s: undo, select %s too, Apply again", leftAlone,
                       leftAlone == 1 ? "" : "s", leftAlone == 1 ? "it was" : "they were", leftAlone == 1 ? "it" : "them");
    else if (unchanged > 0)
        text += format(". %d more selected item%s not changed: detect and Apply there separately", unchanged, unchanged == 1 ? " was" : "s were");
    if (midi.fixed > 0)
        text += format(". %d MIDI item%s not changed: looped, or the notes are shared with another item", midi.fixed,
                       midi.fixed == 1 ? " was" : "s were");
    if (midi.unsure > 0)
        text += format(". %d selected MIDI item%s not changed: to change MIDI and audio together, group them", midi.unsure,
                       midi.unsure == 1 ? " was" : "s were");
    return text;
}

int selectedBesides(const std::vector<MediaItem*>& known)
{
    int count = 0;
    for (int i = 0; i < CountSelectedMediaItems(nullptr); ++i)
        if (auto* item = GetSelectedMediaItem(nullptr, i); std::find(known.begin(), known.end(), item) == known.end())
            if (auto* take = GetActiveTake(item); take && !TakeIsMIDI(take))
                ++count;
    return count;
}

} // namespace

double ActionRunner::loopLength(MediaItem* item, MediaItem_Take* take)
{
    if (!item || !take || GetMediaItemInfo_Value(item, "B_LOOPSRC") == 0)
        return 0;
    auto* source = GetMediaItemTake_Source(take);
    bool isQN = false;
    const double length = source ? GetMediaSourceLength(source, &isQN) : 0;
    if (length <= 0 || isQN || ReaperActions::audibleSource(take, item).to <= length + 0.1)
        return 0;
    // Stretch markers alone can push the end of the file into the item (2.1.8 and older kept the
    // length of the item). That is no loop anybody made
    const double unstretched = GetMediaItemTakeInfo_Value(take, "D_STARTOFFS")
        + GetMediaItemInfo_Value(item, "D_LENGTH") * GetMediaItemTakeInfo_Value(take, "D_PLAYRATE");
    return unstretched > length + 0.1 ? length : 0;
}

std::string ActionRunner::unsupportedSource(MediaItem_Take* take)
{
    auto* source = take ? GetMediaItemTake_Source(take) : nullptr;
    if (!source)
        return "Item has no media source";
    double offs = 0, len = 0;
    bool reversed = false;
    if (!PCM_Source_GetSectionInfo(source, &offs, &len, &reversed))
        return {};
    return reversed ? "Reversed item - glue it first, then detect again"
                    : "Item uses a section of its source - glue it first, then detect again";
}

bool ActionRunner::findByKey(const std::string& key, MediaItem*& item, MediaItem_Take*& take)
{
    const int n = CountMediaItems(nullptr);
    for (int i = 0; i < n; ++i)
    {
        auto* candidate = GetMediaItem(nullptr, i);
        auto* active = candidate ? GetActiveTake(candidate) : nullptr;
        if (active && ReaperActions::itemKey(candidate, active) == key)
        {
            item = candidate;
            take = active;
            return true;
        }
    }
    return false;
}

ActionRunner::Result ActionRunner::run(MediaItem* item, MediaItem_Take* take, const BeatData& onePass,
                                       const Options& options, const Reference* reference)
{
    if (!ReaperActions::isValid(item, take))
        return fail(Level::kError, "Item no longer exists - select it again");

    const double loop = loopLength(item, take);
    const BeatData data = loop > 0 ? allPasses(onePass, loop, ReaperActions::audibleSource(take, item).to) : onePass;
    double bpm = options.userBpm > 0 ? options.userBpm : data.tempo;
    // A BPM the user corrected is taken as it is
    const bool ownBpm = data.tempo > 0 && std::abs(bpm / data.tempo - 1.0) > 0.001;
    double quarterBpm = Meter::toQuarterBpm(bpm, data.timeSigDenom);
    if (bpm <= 0)
        return fail(Level::kError, "No tempo detected - run detection first");

    ReaperActions::MidiResult midi{options.midi};
    if (options.action == Action::kSetSession)
    {
        // What is heard, as with Insert Tempo Map: after Match Tempo that is not the BPM of the file
        const double rate = GetMediaItemTakeInfo_Value(take, "D_PLAYRATE");
        quarterBpm *= rate;
        if (tempoOutOfRange(quarterBpm))
            return fail(Level::kError, format("REAPER cannot use %.1f BPM as a tempo", quarterBpm));
        if (ReaperActions::hasTempoMap())
            return fail(Level::kWarning, "Project has a tempo map - use Insert Tempo Map instead");
        if (!ReaperActions::setSessionTempo(quarterBpm, take, item, data, midi))
            return fail(Level::kError, "Could not set the project tempo");
        const double off = ReaperActions::firstDownbeatOff(take, item, data);
        return {1, Level::kSuccess, format("Project tempo set to %.1f BPM%s", quarterBpm,
                                                data.timeSigDenom == 8 ? " (quarter notes)" : "")
                + (std::abs(rate - 1) > 0.0005 ? format(", as the item plays (rate %.3fx)", rate) : "")
                + (off > 0.030 ? format(", first downbeat %.0f ms off the bar: Match Tempo with Align moves it there", off * 1000) : "")
                + midiText(midi)
                + (midi.loops > 0 ? format(". %d audio item%s cut to the old tempo went along", midi.loops, midi.loops == 1 ? "" : "s") : "")};
    }

    if (auto problem = unsupportedSource(take); !problem.empty())
        return fail(Level::kWarning, std::move(problem));

    const bool editsItem = options.action == Action::kStretchMarkers
        || options.action == Action::kMatchTempo || options.action == Action::kSync;
    if (editsItem && isLocked(item))
        return fail(Level::kWarning, "Item is locked - unlock it first");

    // Recorded together with the item (the other microphones of a drum kit): they get the same
    // timing, all of them or none
    const bool withReference = options.action == Action::kSync && reference && reference->item != item
        && ReaperActions::isValid(reference->item, reference->take);
    std::vector<MediaItem*> companions, refCompanions, sameSpan;
    Companions::LeftMidi leftMidi;
    if (editsItem)
    {
        auto* except = reference ? reference->item : nullptr;
        companions = Companions::of(item, except, options.action == Action::kMatchTempo);
        leftMidi = Companions::withPlayedMidi(companions, item, except, ReaperActions::beatTimes(take, item, data));
        sameSpan = Companions::sameSpan(item);
    }
    if (withReference)
    {
        refCompanions = Companions::of(reference->item, item);
        MidiTiming::dropFixed(refCompanions);
        leftMidi = {};  // the new grid moves what does not go along, see midiText
        Companions::share(companions, item, refCompanions, reference->item);
        for (auto* other : Companions::sameSpan(reference->item))
            if (std::find(sameSpan.begin(), sameSpan.end(), other) == sameSpan.end())
                sameSpan.push_back(other);
    }
    if (auto problem = Companions::problem(companions); !problem.empty())
        return fail(Level::kWarning, std::move(problem));
    if (auto problem = Companions::problem(refCompanions); !problem.empty())
        return fail(Level::kWarning, "Reference: " + problem);
    const int together = 1 + static_cast<int>(companions.size());
    double companionLost = 0;
    auto known = companions;
    known.insert(known.end(), refCompanions.begin(), refCompanions.end());
    known.push_back(item);
    if (reference)
        known.push_back(reference->item);
    const int leftAlone = static_cast<int>(std::count_if(sameSpan.begin(), sameSpan.end(),
        [&](MediaItem* i)
        {
            // One that is selected and was not changed is another recording: selectedBesides counts it
            return GetMediaItemInfo_Value(i, "B_UISEL") == 0 && std::find(known.begin(), known.end(), i) == known.end();
        }));
    const Overlap overlapBefore = overlapOf(item);

    Result result;
    switch (options.action)
    {
        case Action::kStretchMarkers:
        {
            if (data.beats.empty() || (options.downbeatsOnly && data.downbeats.empty()))
                return fail(Level::kError, options.downbeatsOnly
                    ? "No downbeats found. Set Markers to Every beat."
                    : "No beats detected - run detection first");

            ReaperActions::StretchParams params;
            params.quantize = options.quantize;
            params.stretchFlag = options.stretchFlag;
            params.bpm = bpm;
            params.strength = options.strength;
            params.downbeatsOnly = options.downbeatsOnly;
            double moved = 0, lost = 0, cutOff = 0;
            params.moved = &moved;
            params.lost = &lost;
            params.cutOff = &cutOff;
            bool unstretched = false;
            if (options.quantize == ReaperActions::kOff || options.strength <= 0)
                params.unstretched = &unstretched;
            params.companions = companions;
            params.companionLost = &companionLost;
            // Before the markers move any beat to another part of the project's tempo map
            const double gridBpm = ReaperActions::projectBpmForItem(take, item, data);
            result.count = ReaperActions::insertStretchMarkers(take, item, data, params);
            if (result.count <= 0)
                return fail(Level::kError, "Could not insert stretch markers in this item");

            static const char* modeNames[] = {"", "", " (straight)", " (bars)", " (project grid)"};
            const int q = options.quantize;
            result.level = Level::kSuccess;
            result.message = format("Inserted %d stretch markers%s", result.count,
                                    q >= 1 && q <= 4 ? modeNames[q] : "");
            if (together > 1)
                result.message += format(" in %d items", together);
            if (unstretched)
                result.message += ", the earlier ones and their stretching are gone";
            if (std::abs(moved) >= 0.0005)
                result.message += format(", item moved %.0f ms %s", std::abs(moved) * 1000, moved < 0 ? "left" : "right");
            if (lost > 0.030)
                result.message += format(", its first %.0f ms have no room at the project start", lost * 1000);
            if (cutOff > 0.030)
                result.message += format(", its last %.0f ms have no room before the next item", cutOff * 1000);
            if (q == ReaperActions::kBars && options.downbeatsOnly && data.downbeats.size() > 1)
            {
                result.level = Level::kWarning;
                result.message += ". Bars leaves the downbeats where they are: to even out the beats, set Markers to Every beat";
            }
            if (q == ReaperActions::kProjectGrid)
            {
                // An octave apart is fine: the grid is subdivided or thinned out
                const double played = quarterBpm * GetMediaItemTakeInfo_Value(take, "D_PLAYRATE");
                const double octaves = std::log2(gridBpm / played);
                if (std::abs(octaves - std::round(octaves)) > std::log2(1.1))
                {
                    result.level = Level::kWarning;
                    result.message = format(
                        "Inserted %d markers, but the item plays at %.0f BPM and the project at %.0f. "
                        "Undo, then Match Tempo first",
                        result.count, played, gridBpm);
                }
            }
            break;
        }

        case Action::kTempoMap:
        {
            const double played = quarterBpm * GetMediaItemTakeInfo_Value(take, "D_PLAYRATE");
            if (tempoOutOfRange(played))
                return fail(Level::kError, format("REAPER cannot use %.1f BPM as a tempo", played));
            bool drifts = false;
            result.count = ReaperActions::insertTempoMap(take, item, data, options.tempoMode, bpm, midi, &drifts);
            if (result.count < 0)
                return fail(Level::kError, "No tempo markers inserted - some beats are too close together for a tempo");
            if (result.count == 0)
                return fail(Level::kError, "No tempo markers inserted - no beats inside the item");
            result.level = Level::kSuccess;
            result.message = format("Inserted %d tempo marker%s", result.count, result.count == 1 ? "" : "s");
            if (options.tempoMode == ReaperActions::kConstant && data.beats.size() > 1
                && Meter::barFactor(bpm, data.beats, data.timeSigNum, data.timeSigDenom) == 0)
            {
                result.level = Level::kWarning;
                result.message = format("Grid set to %.1f BPM, but the item's bars do not fit it. Check the BPM.",
                                        played);
            }
            else if (drifts)
            {
                result.level = Level::kWarning;
                result.message = ownBpm
                    ? format("Grid set to %.1f BPM, but many beats leave it. Check the BPM, or use Variable - bars", played)
                    : format("Grid set to %.1f BPM, but many beats leave it. If the tempo changes, use Variable - bars", played);
                result.message += midiText(midi);
            }
            else
                result.message += midiText(midi);
            break;
        }

        case Action::kMatchTempo:
        {
            if (options.targetBpm <= 0 && ReaperActions::followsProject(take, item, data, bpm))
                return {0, Level::kSuccess, "The item already follows the project grid - nothing to change"};
            const double target = options.targetBpm > 0 ? options.targetBpm
                                                        : ReaperActions::projectBpmForItem(take, item, data);
            const double shownBpm = quarterBpm;
            if (const double octave = octaveFor(target / quarterBpm); octave != 1.0 && options.targetBpm <= 0 && !ownBpm)
            {
                bpm *= octave;
                quarterBpm *= octave;
                if (ReaperActions::followsProject(take, item, data, bpm))
                    return {0, Level::kSuccess, "The item already follows the project grid - nothing to change"};
            }
            const double ratio = target / quarterBpm;
            if (extremeRatio(ratio))
                return fail(Level::kWarning, format(
                    "%.1f to %.1f BPM is too far (%.1fx). Try /2 or x2.",
                    quarterBpm, target, ratio));
            ReaperActions::Aligned aligned;
            if (!ReaperActions::matchTempo(take, item, data, bpm, target, options.alignDownbeat, &aligned, companions))
                return fail(Level::kError, "Could not change the item's playback rate");
            companionLost = aligned.lost;
            result.count = 1;
            result.level = Level::kSuccess;
            result.message = together > 1 ? format("%d items now play at %.1f BPM (rate %.3fx)", together, target, ratio)
                                          : format("Item now plays at %.1f BPM (rate %.3fx)", target, ratio);
            if (shownBpm != quarterBpm)
                result.message += format(", counted as %.1f BPM, not %.1f", quarterBpm, shownBpm);
            if (aligned.bar)
                result.message += format(", first downbeat on bar %d of the project", *aligned.bar);
            else if (aligned.off > 0)
                result.message += format(", first downbeat %.0f ms off the bar", aligned.off * 1000);
            if (aligned.drifts)
            {
                result.level = Level::kWarning;
                result.message += ". Many of its beats leave the grid. If its tempo changes, Insert Stretch Markers with Project grid holds it";
            }
            break;
        }

        case Action::kSync:
        {
            if (!reference || reference->data.beats.empty() || data.beats.empty())
                return fail(Level::kWarning, "Detect beats in both items first");
            if (!ReaperActions::isValid(reference->item, reference->take) || reference->item == item)
                return fail(Level::kWarning,
                    "Sync failed: reference item not found (deleted, or another take is active)");
            if (auto problem = unsupportedSource(reference->take); !problem.empty())
                return fail(Level::kWarning, "Reference: " + problem);
            if (isLocked(reference->item))
                return fail(Level::kWarning, "Reference item is locked - unlock it first");

            const double refLoop = loopLength(reference->item, reference->take);
            const BeatData refData = refLoop > 0 ? allPasses(reference->data, refLoop,
                ReaperActions::audibleSource(reference->take, reference->item).to) : reference->data;
            const double effective = reference->data.tempo
                * GetMediaItemTakeInfo_Value(reference->take, "D_PLAYRATE");
            if (!ownBpm)
                bpm *= octaveFor(effective / bpm);
            if (extremeRatio(effective / bpm))
                return fail(Level::kWarning, format(
                    "%.1f to %.1f BPM is too far (%.1fx). Try /2 or x2.", bpm, effective, effective / bpm));

            const double gridBpm = Meter::toQuarterBpm(effective, reference->data.timeSigDenom);
            if (tempoOutOfRange(gridBpm))
                return fail(Level::kError, format("REAPER cannot use %.1f BPM as a tempo", gridBpm));

            int laterBar = 0;
            result.count = ReaperActions::syncToReference(reference->take, reference->item,
                                                          refData, take, item, data, bpm,
                                                          midi, refCompanions, companions, &laterBar, &companionLost);
            if (result.count <= 0)
                return fail(Level::kWarning, "Sync failed: no beats inside one of the items");
            result.level = Level::kSuccess;
            result.message = (refCompanions.empty() && companions.empty()
                ? format("Both items now follow one %.1f BPM grid", gridBpm)
                : format("%d items now follow one %.1f BPM grid", together + 1 + static_cast<int>(refCompanions.size()), gridBpm))
                + (laterBar > 0 ? format(", this one from bar %d of the reference on", laterBar) : "") + midiText(midi);
            break;
        }

        case Action::kClickTrack:
        {
            bool again = false;
            result.count = ReaperActions::insertClickTrack(take, item, data, &again);
            if (result.count <= 0)
                return fail(Level::kError, "No click track created - no beats inside the item");
            result.level = Level::kSuccess;
            result.message = format(again ? "MIDI click track updated: %d notes"
                                          : "MIDI click track: %d notes - add an instrument to hear it", result.count);
            break;
        }

        case Action::kSetSession:
            break;  // handled above
    }

    if (editsItem && result.count > 0)
        if (const auto text = around(overlapBefore, overlapOf(item), leftAlone, selectedBesides(known),
                                     leftMidi, companionLost); !text.empty())
        {
            result.level = Level::kWarning;
            result.message += text;
        }
    return result;
}
