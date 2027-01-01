#pragma once

#include "ReaperApi.h"

#include <string>
#include <vector>

// Items that were recorded together with the analysed one, such as the other microphones of a
// drum kit: they are in its REAPER group or selected with it, and play at the same time. What
// is done to the timing of one has to be done to all of them, or the recording falls apart.
namespace Companions
{
    // except: an item that is not one of them (the reference in Sync).
    // pieces: also the other pieces of a cut recording that join the item without a gap, and the
    // copies of a loop beside it. Only for Match, which changes the speed: where the beats of
    // another piece are is not known.
    std::vector<MediaItem*> of(MediaItem* item, const MediaItem* except = nullptr, bool pieces = false);

    // Why one of them cannot be changed, or an empty string
    std::string problem(const std::vector<MediaItem*>& items);

    // Audio items that begin and end exactly with the item, on other tracks: most likely
    // recorded with it
    std::vector<MediaItem*> sameSpan(MediaItem* item);

    // Every other item that plays the same file
    std::vector<MediaItem*> sameFile(MediaItem* item);

    // Audio that plays between the two times, or is another piece of the same recording, must
    // not be stretched by later changes of a tempo map that was made from the item
    void lockToTime(MediaItem* item, double from, double to);
}

// Keeps together what belongs together while the speed, the place or the stretch markers of an
// item change: its companions, and of all of them the snap offset, the take envelopes and the
// automation of the track. Make one before the change, call follow() after it. Undo blocks are
// the caller's.
class CompanionEdit
{
public:
    CompanionEdit(MediaItem* item, MediaItem_Take* take, const std::vector<MediaItem*>& companions);
    ~CompanionEdit();
    // kSpeed: only speed and place changed (Match), every item keeps its own stretch markers.
    // kMarkers: one marker was edited by hand, no item gets longer or shorter
    enum Change { kTiming, kSpeed, kMarkers };
    void follow(Change change = kTiming);

private:
    struct State;
    State* state_;
    CompanionEdit(const CompanionEdit&) = delete;
    CompanionEdit& operator=(const CompanionEdit&) = delete;
};

// Changes the playback rate. The pitch stays as it is heard, also of a sample that was slowed
// down like a tape before ("preserve pitch" off)
void setRateKeepingPitch(MediaItem_Take* take, double rate);
