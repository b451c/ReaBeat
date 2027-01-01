#pragma once

#include "BeatDetector.h"

#include <array>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

struct reaper_plugin_info_t;

// A detection result with the user's corrections, as it is kept in the project file. Beats
// that were put right by hand are work, and closing REAPER must not throw it away.
struct SavedResult
{
    DetectionResult detection;
    std::string name;               // file name
    double sourceLength = 0;        // tells whether the take still plays the same recording
    double tempo = 0;               // incl. the user's correction
    int meterId = 1;
    std::vector<float> autoDownbeats;
    int autoTimeSigNum = 4, autoTimeSigDenom = 4;
    bool edited = false;
    double shownFrom = 0, shownTo = 0;
    std::array<double, 3> shownFor{};
    std::string peaksOf;            // key of an earlier result in the file with the same peaks
};

namespace SavedResults
{
    // As lines of text, without line ends. Numbers are written so that they come back exactly;
    // the peaks, which are only drawn, with 8 bits each, and of very long files fewer.
    // With peaksOf set they are not written again: every piece of a cut recording has the same.
    std::vector<std::string> encode(const SavedResult& result);
    // false: damaged, or written by a later version
    bool decode(const std::vector<std::string>& lines, SavedResult& result);

    // Saves and loads them with the project. Keys are ReaperActions::itemKey
    void registerWith(reaper_plugin_info_t* rec);
    // The window's results, newer than the loaded ones. Empty function = there is no window
    using Results = std::map<std::string, SavedResult>;
    void setSource(std::function<Results()> source);
    // Results that came with a project since the last call. inOthers: gets the keys of those whose
    // item is in another open project too (a copy of the project file)
    Results takeLoaded(std::set<std::string>& inOthers);
    // One that the window does not keep any more, and the way back (nullptr = none)
    void keep(const std::string& key, SavedResult result);
    const SavedResult* find(const std::string& key);
}
