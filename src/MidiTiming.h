#pragma once

#include "MidiFit.h"
#include "ReaperApi.h"

#include <functional>
#include <limits>
#include <vector>

// MIDI and a change of the tempo map. REAPER stores notes in quarters, so they follow every
// change of the tempo, whatever timebase the item has: that only moves the item itself.
// Right for a part that was programmed to the grid. A part that was played along with a
// recording has to sound as before, like the audio, and the new grid goes under it.

enum class MidiMode { kAuto = 1, kFollowGrid = 2, kKeepTiming = 3 };

// What happens to every MIDI item of the project. Made before anything is changed.
struct MidiPlan
{
    std::vector<MediaItem*> follow, keep;
    std::vector<MediaTrack*> tracks;    // only MIDI that follows: their automation goes along
    int follows = 0, keeps = 0;         // items in the part of the project that changes
    int loops = 0;                      // audio loops that follow, see MidiChange::withLoops

    bool isFollowing(const MediaItem* item) const;
    bool isFollowing(const MediaTrack* track) const;
};

struct MidiChange
{
    MidiMode mode = MidiMode::kAuto;
    std::vector<double> beats;          // of the recording the new grid is made from, project time
    double from = 0;                    // the grid changes from here ...
    double to = std::numeric_limits<double>::infinity();    // ... to here
    // What is behind has its old grid again, and stays where it is
    bool keepsBehind = false;
    // Grouped with the recording: they stay with it, unless the user picked "follow the grid"
    std::vector<MediaItem*> withAudio;
    // Audio loops that are cut to the old tempo and lie on its grid follow as REAPER lets them
    // (timebase beats). Only for a new project tempo: a tempo map never stretches audio
    bool withLoops = false;
};

MidiPlan planMidi(const MidiChange& change);

// Remembers when every event of some MIDI items plays, and puts it back there.
class MidiTiming
{
public:
    explicit MidiTiming(const std::vector<MediaItem*>& items);
    // warp: where a time goes (default: it stays)
    void restore(const std::function<double(double)>& warp = {});

    // Notes that are looped or shared with other items sound at several places: they cannot get
    // a time of their own. Removes such MIDI from the list and returns how many there were
    static int dropFixed(std::vector<MediaItem*>& items);
    // Whether the notes are where the beats of the recording are (project time) or on the grid
    static MidiFit::Belongs belongsTo(MediaItem* item, const std::vector<double>& beats);

private:
    struct Event { double time; char flag; std::vector<char> message; };
    struct Part { MediaItem* item; MediaItem_Take* take; std::vector<Event> events; };
    std::vector<Part> parts_;
};
