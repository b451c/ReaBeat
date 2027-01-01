#include "SavedResults.h"
#include "ReaperActions.h"

#include <cstring>

// The project file holds, for every item with a result:
//   <REABEAT {item GUID}{take GUID}
//     lines of SavedResults::encode
//   >
// REAPER without ReaBeat skips the block.
namespace
{

SavedResults::Results g_loaded;     // of the open projects, for a window that is not there yet
std::map<std::string, ReaProject*> g_fresh;     // not yet taken by the window, and the project they came with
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

void save(ProjectStateContext* ctx, bool isUndo, project_config_extension_t*)
{
    if (isUndo || !ctx)
        return;
    if (g_source)
        for (auto& [key, result] : g_source())
            if (!g_fresh.count(key))    // else what the window has is from before the project was opened
                g_loaded[key] = std::move(result);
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
                result.peaksOf = earlier->first;
        if (result.peaksOf.empty())
            written.push_back(&entry);
        ctx->AddLine("<REABEAT %s", key.c_str());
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
        if (const auto earlier = g_loaded.find(result.peaksOf); earlier != g_loaded.end())
            result.detection.peaks = earlier->second.detection.peaks;
        g_loaded[key] = std::move(result);
        g_fresh[key] = GetCurrentProjectInLoadSave();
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

SavedResults::Results SavedResults::takeLoaded(std::set<std::string>& inOthers)
{
    Results fresh;
    if (g_fresh.empty())
        return fresh;
    std::map<ReaProject*, std::set<std::string>> open;
    for (int i = 0; auto* project = EnumProjects(i, nullptr, 0); ++i)
        open[project] = keysOf(project);
    for (const auto& [key, from] : g_fresh)
        if (const auto it = g_loaded.find(key); it != g_loaded.end())
        {
            fresh.insert(*it);
            for (const auto& [project, keys] : open)
                if (project != from && keys.count(key))
                    inOthers.insert(key);
        }
    g_fresh.clear();
    return fresh;
}
