#pragma once

#include "ReaperActions.h"

#include <string>

// Runs one user action: option translation, checks, the REAPER edit and the
// status text. The Apply button and the test API both call run(), so what is
// tested is what the user gets. No UI code here.
namespace ActionRunner
{
    enum class Action { kStretchMarkers, kTempoMap, kMatchTempo, kSync, kClickTrack, kSetSession };
    enum class Level { kSuccess, kWarning, kError };

    struct Options
    {
        Action action = Action::kStretchMarkers;
        double userBpm = 0;         // BPM shown to the user; 0 = detected tempo

        // Stretch markers
        int quantize = ReaperActions::kStraight;
        double strength = 1.0;
        bool downbeatsOnly = false;
        int stretchFlag = 1;

        // Tempo map
        ReaperActions::TempoMapMode tempoMode = ReaperActions::kConstant;
        MidiMode midi = MidiMode::kAuto;    // also for Sync and the project tempo

        // Match tempo
        double targetBpm = 0;       // quarter-note BPM; 0 = project tempo
        bool alignDownbeat = false;
    };

    struct Reference
    {
        MediaItem* item = nullptr;
        MediaItem_Take* take = nullptr;
        BeatData data;              // tempo = the BPM shown for the reference
    };

    struct Result
    {
        int count = 0;              // markers / notes / 1; 0 = nothing was changed (with kSuccess: nothing to change)
        Level level = Level::kError;
        std::string message;
    };

    Result run(MediaItem* item, MediaItem_Take* take, const BeatData& data,
               const Options& options, const Reference* reference = nullptr);

    // Find an item by ReaperActions::itemKey. The analysed take must be active.
    bool findByKey(const std::string& key, MediaItem*& item, MediaItem_Take*& take);

    // Length of the source of an item that repeats it, 0 for others. Beats are detected in one
    // pass; run() uses them in every pass
    double loopLength(MediaItem* item, MediaItem_Take* take);

    // Why beats of this take cannot be mapped to the project (reversed or
    // section source), or an empty string.
    std::string unsupportedSource(MediaItem_Take* take);
}
