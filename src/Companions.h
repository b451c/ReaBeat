#pragma once

#include "ReaperApi.h"

#include <string>
#include <vector>

// Items that were recorded together with the analysed one, such as the other microphones of a
// drum kit: they are in its REAPER group or selected with it, and play at the same time. What
// is done to the timing of one has to be done to all of them, or the recording falls apart.
namespace Companions
{
    // except: an item that is not one of them (the reference in Sync)
    std::vector<MediaItem*> of(MediaItem* item, const MediaItem* except = nullptr);

    // Why one of them cannot be changed, or an empty string
    std::string problem(const std::vector<MediaItem*>& items);
}

// Keeps companions with the item while its speed, place or stretch markers change: make one
// before the change, call follow() after it. Undo blocks are the caller's.
// ends: an item that got faster or slower ends at the same place of its recording.
class CompanionEdit
{
public:
    CompanionEdit(MediaItem* item, MediaItem_Take* take, const std::vector<MediaItem*>& companions);
    ~CompanionEdit();
    void follow(bool ends = true);

private:
    struct State;
    State* state_;
    CompanionEdit(const CompanionEdit&) = delete;
    CompanionEdit& operator=(const CompanionEdit&) = delete;
};
