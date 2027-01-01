#include "ActionRunner.h"
#include "Meter.h"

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

// The item repeats its source: beats are known for the first pass only.
bool playsPastSourceEnd(MediaItem* item, MediaItem_Take* take)
{
    if (GetMediaItemInfo_Value(item, "B_LOOPSRC") == 0)
        return false;
    auto* source = GetMediaItemTake_Source(take);
    bool isQN = false;
    const double srcLen = source ? GetMediaSourceLength(source, &isQN) : 0;
    if (srcLen <= 0 || isQN)
        return false;
    const double used = GetMediaItemInfo_Value(item, "D_LENGTH")
                      * GetMediaItemTakeInfo_Value(take, "D_PLAYRATE");
    return GetMediaItemTakeInfo_Value(take, "D_STARTOFFS") + used > srcLen + 0.1;
}

bool extremeRatio(double r) { return r < 0.25 || r > 4.0; }

bool tempoOutOfRange(double bpm)
{
    return !(bpm >= ReaperActions::kMinBpm && bpm <= ReaperActions::kMaxBpm);
}

} // namespace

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

ActionRunner::Result ActionRunner::run(MediaItem* item, MediaItem_Take* take, const BeatData& data,
                                       const Options& options, const Reference* reference)
{
    if (!ReaperActions::isValid(item, take))
        return fail(Level::kError, "Item no longer exists - select it again");

    const double bpm = options.userBpm > 0 ? options.userBpm : data.tempo;
    const double quarterBpm = Meter::toQuarterBpm(bpm, data.timeSigDenom);
    if (bpm <= 0)
        return fail(Level::kError, "No tempo detected - run detection first");

    if (options.action == Action::kSetSession)
    {
        if (tempoOutOfRange(quarterBpm))
            return fail(Level::kError, format("REAPER cannot use %.1f BPM as a tempo", quarterBpm));
        if (ReaperActions::hasTempoMap())
            return fail(Level::kWarning, "Project has a tempo map - use Insert Tempo Map instead");
        if (!ReaperActions::setSessionTempo(quarterBpm))
            return fail(Level::kError, "Could not set the project tempo");
        return {1, Level::kSuccess, format("Project tempo set to %.1f BPM%s", quarterBpm,
                                                data.timeSigDenom == 8 ? " (quarter notes)" : "")};
    }

    if (auto problem = unsupportedSource(take); !problem.empty())
        return fail(Level::kWarning, std::move(problem));

    const bool editsItem = options.action == Action::kStretchMarkers
        || options.action == Action::kMatchTempo || options.action == Action::kSync;
    if (editsItem && isLocked(item))
        return fail(Level::kWarning, "Item is locked - unlock it first");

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
            double moved = 0, lost = 0;
            params.moved = &moved;
            params.lost = &lost;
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
            if (std::abs(moved) >= 0.0005)
                result.message += format(", item moved %.0f ms %s", std::abs(moved) * 1000, moved < 0 ? "left" : "right");
            if (lost > 0.030)
                result.message += format(", its first %.0f ms have no room at the project start", lost * 1000);
            if (q == ReaperActions::kProjectGrid)
            {
                // An octave apart is fine: the grid is subdivided or thinned out
                const double played = quarterBpm * GetMediaItemTakeInfo_Value(take, "D_PLAYRATE");
                const double octaves = std::log2(gridBpm / played);
                if (std::abs(octaves - std::round(octaves)) > std::log2(1.1))
                {
                    result.level = Level::kWarning;
                    result.message = format(
                        "Inserted %d markers, but the project is at %.0f BPM and the item at %.0f. "
                        "Undo, then Insert Tempo Map first.",
                        result.count, gridBpm, played);
                }
            }
            break;
        }

        case Action::kTempoMap:
        {
            const double played = quarterBpm * GetMediaItemTakeInfo_Value(take, "D_PLAYRATE");
            if (tempoOutOfRange(played))
                return fail(Level::kError, format("REAPER cannot use %.1f BPM as a tempo", played));
            result.count = ReaperActions::insertTempoMap(take, item, data, options.tempoMode, bpm);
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
            break;
        }

        case Action::kMatchTempo:
        {
            if (options.targetBpm <= 0 && ReaperActions::followsProject(take, item, data, bpm))
                return {0, Level::kSuccess, "The item already follows the project grid - nothing to change"};
            const double target = options.targetBpm > 0 ? options.targetBpm
                                                        : ReaperActions::projectBpmForItem(take, item, data);
            const double ratio = target / quarterBpm;
            if (extremeRatio(ratio))
                return fail(Level::kWarning, format(
                    "%.1f to %.1f BPM is too far (%.1fx). Try /2 or x2.",
                    quarterBpm, target, ratio));
            ReaperActions::Aligned aligned;
            if (!ReaperActions::matchTempo(take, item, data, bpm, target, options.alignDownbeat, &aligned))
                return fail(Level::kError, "Could not change the item's playback rate");
            result.count = 1;
            result.level = Level::kSuccess;
            result.message = format("Item now plays at %.1f BPM (rate %.3fx)", target, ratio);
            if (aligned.bar)
                result.message += format(", first downbeat on bar %d", *aligned.bar);
            else if (aligned.off > 0)
                result.message += format(", first downbeat %.0f ms off the bar", aligned.off * 1000);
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

            const double effective = reference->data.tempo
                * GetMediaItemTakeInfo_Value(reference->take, "D_PLAYRATE");
            if (extremeRatio(effective / bpm))
                return fail(Level::kWarning, format(
                    "%.1f to %.1f BPM is too far (%.1fx). Try /2 or x2.", bpm, effective, effective / bpm));

            const double gridBpm = Meter::toQuarterBpm(effective, reference->data.timeSigDenom);
            if (tempoOutOfRange(gridBpm))
                return fail(Level::kError, format("REAPER cannot use %.1f BPM as a tempo", gridBpm));

            result.count = ReaperActions::syncToReference(reference->take, reference->item,
                                                          reference->data, take, item, data, bpm);
            if (result.count <= 0)
                return fail(Level::kWarning, "Sync failed: no beats inside one of the items");
            result.level = Level::kSuccess;
            result.message = format("Both items now follow one %.1f BPM grid", gridBpm);
            break;
        }

        case Action::kClickTrack:
            result.count = ReaperActions::insertClickTrack(take, item, data);
            if (result.count <= 0)
                return fail(Level::kError, "No click track created - no beats inside the item");
            result.level = Level::kSuccess;
            result.message = format("MIDI click track: %d notes - add an instrument to hear it",
                                    result.count);
            break;

        case Action::kSetSession:
            break;  // handled above
    }

    if (result.level == Level::kSuccess && playsPastSourceEnd(item, take))
    {
        result.level = Level::kWarning;
        result.message += " - looped item: only the first pass was done";
    }
    return result;
}
