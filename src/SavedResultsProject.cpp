#include "SavedResults.h"
#include "ReaperActions.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <set>

// The project file holds, for every item with a result:
//   <REABEAT {item GUID}{take GUID}
//     lines of SavedResults::encode
//   >
// REAPER without ReaBeat skips the block.
namespace
{

SavedResults::Results g_loaded;     // of the open projects, for a window that is not there yet
std::set<std::string> g_fresh;      // just read from a file, not yet taken by the window
std::function<SavedResults::Results()> g_source;

std::set<std::string> keysOf(ReaProject* project)
{
    std::set<std::string> keys;
    for (int i = 0; i < CountMediaItems(project); ++i)
    {
        auto* item = GetMediaItem(project, i);
        for (int t = 0; item && t < CountTakes(item); ++t)
            if (auto* take = GetTake(item, t))
                keys.insert(ReaperActions::itemKey(item, take));
    }
    return keys;
}

// What the window has, unless it is from before the project was opened
void takeFromWindow()
{
    if (g_source)
        for (auto& [key, result] : g_source())
            if (!g_fresh.count(key))
                g_loaded[key] = std::move(result);
}

// ReaperActions::itemKey begins with the project, which means nothing in a file
std::string inFile(const std::string& key) { return key.substr(std::min(key.find('{'), key.size())); }

std::string inSession(ReaProject* project, const std::string& key)
{
    char text[32] = {};
    std::snprintf(text, sizeof(text), "%p", static_cast<void*>(project));
    return text + key;
}

// Results of projects that were closed
void forgetClosed()
{
    std::set<std::string> open;
    for (int i = 0; auto* project = EnumProjects(i, nullptr, 0); ++i)
        open.insert(inSession(project, {}));
    std::erase_if(g_loaded, [&](const auto& entry) { return open.count(entry.first.substr(0, entry.first.find('{'))) == 0; });
}

void save(ProjectStateContext* ctx, bool isUndo, project_config_extension_t*)
{
    if (isUndo || !ctx)
        return;
    takeFromWindow();
    forgetClosed();
    if (g_loaded.empty())
        return;
    const auto keys = keysOf(GetCurrentProjectInLoadSave());
    std::vector<const std::pair<const std::string, SavedResult>*> written;
    for (auto& entry : g_loaded)
    {
        auto& [key, result] = entry;
        if (!keys.count(key))
            continue;
        result.peaksOf.clear();
        for (const auto* earlier : written)
            if (!result.detection.peaks.empty() && earlier->second.detection.peaks == result.detection.peaks)
                result.peaksOf = inFile(earlier->first);
        if (result.peaksOf.empty())
            written.push_back(&entry);
        ctx->AddLine("<REABEAT %s", inFile(key).c_str());
        for (const auto& line : SavedResults::encode(result))
            ctx->AddLine("%s", line.c_str());
        ctx->AddLine(">");
    }
}

bool load(const char* line, ProjectStateContext* ctx, bool isUndo, project_config_extension_t*)
{
    constexpr char kHead[] = "<REABEAT ";
    while (line && (*line == ' ' || *line == '\t'))
        ++line;
    if (!line || !ctx || std::strncmp(line, kHead, sizeof(kHead) - 1) != 0)
        return false;
    std::string key = line + sizeof(kHead) - 1;
    while (!key.empty() && static_cast<unsigned char>(key.back()) <= ' ')
        key.pop_back();
    std::vector<std::string> lines;
    char buf[4096];
    for (int depth = 1; depth > 0 && ctx->GetLine(buf, sizeof(buf)) == 0;)
    {
        const char* text = buf;
        while (*text == ' ' || *text == '\t')
            ++text;
        if (*text == '<')
            ++depth;    // of a later version
        else if (*text == '>')
            --depth;
        else if (depth == 1)
            lines.emplace_back(text);
    }
    SavedResult result;
    if (!isUndo && SavedResults::decode(lines, result))
    {
        auto* project = GetCurrentProjectInLoadSave();
        if (const auto earlier = g_loaded.find(inSession(project, result.peaksOf)); !result.peaksOf.empty() && earlier != g_loaded.end())
            result.detection.peaks = earlier->second.detection.peaks;
        key = inSession(project, key);
        g_loaded[key] = std::move(result);
        g_fresh.insert(key);
    }
    return true;
}

} // namespace

void SavedResults::registerWith(reaper_plugin_info_t* rec)
{
    static project_config_extension_t extension = {load, save, nullptr, nullptr};
    rec->Register("projectconfig", &extension);
}

void SavedResults::setSource(std::function<Results()> source) { g_source = std::move(source); }

void SavedResults::keep(const std::string& key, SavedResult result) { g_loaded[key] = std::move(result); }

const SavedResult* SavedResults::find(const std::string& key)
{
    const auto it = g_loaded.find(key);
    return it == g_loaded.end() ? nullptr : &it->second;
}

SavedResults::Results SavedResults::takeLoaded()
{
    Results fresh;
    for (const auto& key : g_fresh)
        if (const auto it = g_loaded.find(key); it != g_loaded.end())
            fresh.insert(*it);
    g_fresh.clear();
    return fresh;
}
