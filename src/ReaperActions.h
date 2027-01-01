#pragma once

#include "ReaperApi.h"  // REAPER API (minimal function set)
#include "MidiTiming.h"
#include "SourceRange.h"

#include <optional>
#include <string>
#include <vector>

// Beat positions of one take, in SOURCE-ABSOLUTE seconds: they count from the start
// of the source file, wherever the item starts in it.
struct BeatData
{
    std::vector<float> beats;
    std::vector<float> downbeats;
    double tempo = 0;        // detected beats per minute (dotted quarters in x/8 meters)
    int timeSigNum = 4;
    int timeSigDenom = 4;
};

// Converts source positions of a take to project time, through playrate, item
// trim and stretch markers. Reads the take once - rebuild it after changes.
class SourceMap
{
public:
    // ignoreMarkers: treat the take as if it had no stretch markers
    SourceMap(MediaItem_Take* take, MediaItem* item, bool ignoreMarkers = false);
    double toTimeline(double src) const;
    double toSource(double time) const;
    double itemStart() const { return itemPos_; }
    double itemEnd() const { return itemPos_ + itemLen_; }
    double playrate() const { return rate_; }

private:
    struct Pair { double src, pos; };  // pos counts from the item start
    std::vector<Pair> pairs_;
    double itemPos_ = 0, itemLen_ = 0, offset_ = 0, rate_ = 1;
};

// Direct REAPER API action calls for beat detection results. Every function that
// changes the project does so in ONE undo block, and validates its input before
// touching anything. No UI code here; see ActionRunner for option handling.
class ReaperActions
{
public:
    // REAPER's tempo range
    static constexpr double kMinBpm = 1.0;
    static constexpr double kMaxBpm = 960.0;

    enum Quantize { kOff = 1, kStraight = 2, kBars = 3, kProjectGrid = 4 };
    enum TempoMapMode { kConstant = 1, kVariableBars = 2, kVariableBeats = 3 };

    struct StretchParams
    {
        int quantize = kOff;
        int stretchFlag = 1;        // 1=balanced, 2=tonal, 4=transient, 0=no override
        double bpm = 0;             // BPM shown to the user
        double strength = 1.0;      // 0=no change, 1=full quantize
        bool downbeatsOnly = false;
        // Project grid only: the beat at source time anchorSrc goes to project
        // time anchorTime (on a grid line). anchorTime < 0: the first audible
        // downbeat goes to its nearest bar line, and the item with it.
        double anchorSrc = 0;
        double anchorTime = -1;
        double* moved = nullptr;    // gets how far the item was moved, in seconds
        double* lost = nullptr;     // gets how much of its start had no room before 0
        bool* unstretched = nullptr;    // gets whether older markers that moved something were removed
        double* cutOff = nullptr;   // gets how much of its end had no room before the next item
        std::vector<MediaItem*> companions;     // get the same timing, see Companions.h
        double* companionLost = nullptr;        // gets the most that one of them lost for want of room
    };

    // Replace the take's stretch markers with markers at the detected beats.
    // Returns the number of markers inserted (0 = nothing changed).
    static int insertStretchMarkers(MediaItem_Take* take, MediaItem* item,
                                    const BeatData& data, const StretchParams& params);

    // Make the project grid follow the audio. bpm is the BPM shown to the user;
    // it sets the tempo in constant mode and only the octave in variable modes.
    // Returns the number of tempo markers inserted (0 = nothing changed,
    // -1 = the beats give a tempo REAPER cannot use). midi: what happens to MIDI items,
    // gets how many of them did what. drifts: the audio leaves the constant grid.
    struct MidiResult { MidiMode mode = MidiMode::kAuto; int follows = 0, keeps = 0, loops = 0; };
    static int insertTempoMap(MediaItem_Take* take, MediaItem* item,
                              const BeatData& data, TempoMapMode mode, double bpm, MidiResult& midi,
                              bool* drifts = nullptr);

    // Set the item's playrate so that bpm (beats) plays at targetQuarterBpm.
    // alignDownbeat moves the item so its bars are on bar lines (lineToAlign).
    struct Aligned
    {
        std::optional<int> bar;     // that of the first downbeat, as REAPER's ruler shows it
        double off = 0;             // or how far the first downbeat is from a bar line, in seconds
        bool drifts = false;        // its beats do not stay on an even grid
        double lost = 0;            // the most that one of the companions lost for want of room
    };
    static bool matchTempo(MediaItem_Take* take, MediaItem* item, const BeatData& data,
                           double bpm, double targetQuarterBpm, bool alignDownbeat,
                           Aligned* aligned = nullptr, const std::vector<MediaItem*>& companions = {});

    // Reference defines the grid; both items get stretch markers on it, and so do their
    // companions. Returns the number of stretch markers on the slave.
    // laterBar: gets the bar of the reference (from 1) a short part starts on, 0 = both start together
    static int syncToReference(MediaItem_Take* refTake, MediaItem* refItem, const BeatData& ref,
                               MediaItem_Take* take, MediaItem* item, const BeatData& data,
                               double bpm, MidiResult& midi,
                               const std::vector<MediaItem*>& refCompanions = {},
                               const std::vector<MediaItem*>& companions = {}, int* laterBar = nullptr,
                               double* companionLost = nullptr);

    // Track below the item's track with one MIDI note per beat. A click track that is there
    // already is used again: its instrument stays, notes at the place of the item are replaced.
    // Returns the number of notes.
    static int insertClickTrack(MediaItem_Take* take, MediaItem* item, const BeatData& data, bool* again = nullptr);

    // Set the project tempo without stretching recorded audio. What is programmed to the grid
    // goes along: MIDI, loops cut to the old tempo, and markers and regions on its beat lines
    // (loops, markers and regions only with REAPER's timebase "beats"). Refused (false) when
    // the project has a tempo map. take, item, data: the recording, for the MIDI played along with it.
    static bool setSessionTempo(double quarterBpm, MediaItem_Take* take, MediaItem* item,
                                const BeatData& data, MidiResult& midi);
    static bool hasTempoMap();

    // Seconds between the first downbeat the item plays and the nearest bar line
    static double firstDownbeatOff(MediaItem_Take* take, MediaItem* item, const BeatData& data);

    // Project times of the beats the item plays
    static std::vector<double> beatTimes(MediaItem_Take* take, MediaItem* item, const BeatData& data);

    // Project tempo from the project settings (does not reflect a tempo map).
    static double getProjectBpm();

    // Project tempo where the item plays: the median under its audible beats. It is the
    // target of "Match to: Project", its UI label, and what Project grid compares the item
    // with. Never read it at one point: on a map made from an item every beat or bar has a
    // tempo of its own, and a constant map may start just behind the first beat.
    static double projectBpmForItem(MediaItem_Take* take, MediaItem* item, const BeatData& data);

    // The item is in time with the project already: at its tempo (or an octave of it), with
    // its downbeats on bar lines. Match to Project has nothing to do then; always so on a
    // tempo map made from the item.
    static bool followsProject(MediaItem_Take* take, MediaItem* item, const BeatData& data, double bpm);

    // --- Single stretch marker operations (marker edit mode) ---
    // companions: those whose markers are the same, see Companions::inStep

    // Add one stretch marker. Returns REAPER marker index, or -1 on failure.
    static int addOneStretchMarker(MediaItem_Take* take, MediaItem* item,
                                    double src, double dst, const std::vector<MediaItem*>& companions = {});

    // Move one stretch marker by source position. Returns true on success.
    static bool moveOneStretchMarker(MediaItem_Take* take, MediaItem* item,
                                      double oldSrc, double newSrc, const std::vector<MediaItem*>& companions = {});

    // Delete one stretch marker by source position. Returns true on success.
    static bool deleteOneStretchMarker(MediaItem_Take* take, MediaItem* item,
                                        double src, const std::vector<MediaItem*>& companions = {});

    // Compute REAPER's marker pos (item-relative, see insertStretchMarkers)
    // for a new marker by interpolating adjacent markers.
    static double interpolateDst(MediaItem_Take* take, double newSrc);

    // Lets the item end at the same place of its source as before its timing was changed, or
    // at the next item of its track. Returns the seconds there was no room for.
    // together: pieces that change with it, a crossfade into one of them stays.
    static double keepEnd(MediaItem_Take* take, MediaItem* item, double sourceEnd,
                          const std::vector<MediaItem*>& together = {});

    // The part of its source file the item plays (of a looped item the first pass).
    static SourceRange audibleSource(MediaItem_Take* take, MediaItem* item);

    // --- Item identity ---

    // Both pointers still exist in the current project.
    static bool isValid(MediaItem* item, MediaItem_Take* take);

    // Identity of an analysed take: item GUID + take GUID. Two takes of one item
    // hold different audio, so detection results are keyed by both.
    static std::string itemKey(MediaItem* item, MediaItem_Take* take);
};
