#include "TestApi.h"
#include "ActionRunner.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>

// Test hook: lets a ReaScript drive ActionRunner in a real REAPER with the
// ReaBeat window closed. No JUCE here on purpose.

namespace
{

std::unordered_map<std::string, BeatData> g_results;  // by ReaperActions::itemKey
std::string g_status;

int error(const std::string& message)
{
    g_status = message;
    return -1;
}

std::vector<float> parseCsv(const char* csv)
{
    std::vector<float> out;
    for (const char* p = csv ? csv : ""; *p;)
    {
        char* end = nullptr;
        const double v = std::strtod(p, &end);
        if (end == p) { ++p; continue; }  // separator
        out.push_back(static_cast<float>(v));
        p = end;
    }
    return out;
}

std::map<std::string, std::string> parseSpec(const char* spec)
{
    std::map<std::string, std::string> out;
    const std::string s = spec ? spec : "";
    for (size_t pos = 0; pos < s.size();)
    {
        size_t end = s.find(';', pos);
        if (end == std::string::npos) end = s.size();
        const std::string pair = s.substr(pos, end - pos);
        const size_t eq = pair.find('=');
        if (eq != std::string::npos)
            out[pair.substr(0, eq)] = pair.substr(eq + 1);
        pos = end + 1;
    }
    return out;
}

// Reads one spec entry through a name table; false = unknown value.
template <typename T>
bool choose(const std::map<std::string, std::string>& spec, const char* key,
            const std::map<std::string, T>& names, T& value)
{
    const auto it = spec.find(key);
    if (it == spec.end())
        return true;
    const auto named = names.find(it->second);
    if (named == names.end())
        return false;
    value = named->second;
    return true;
}

double number(const std::map<std::string, std::string>& spec, const char* key, double fallback)
{
    const auto it = spec.find(key);
    return it == spec.end() ? fallback : std::atof(it->second.c_str());
}

// --- ReaBeat_Test_SetBeats ---

int setBeats(MediaItem* item, const char* beatsCsv, const char* downbeatsCsv,
             double bpm, int timeSigNum, int timeSigDenom)
{
    auto* take = item && ValidatePtr2(nullptr, item, "MediaItem*") ? GetActiveTake(item) : nullptr;
    if (!take)
        return error("SetBeats: invalid item");
    BeatData data;
    data.beats = parseCsv(beatsCsv);
    data.downbeats = parseCsv(downbeatsCsv);
    data.tempo = static_cast<float>(bpm);
    data.timeSigNum = timeSigNum > 0 ? timeSigNum : 4;
    data.timeSigDenom = timeSigDenom > 0 ? timeSigDenom : 4;
    const int count = static_cast<int>(data.beats.size());
    g_results[ReaperActions::itemKey(item, take)] = std::move(data);
    g_status = "SetBeats: " + std::to_string(count) + " beats";
    return count;
}

void* setBeatsVararg(void** a, int n)
{
    if (n < 6 || !a[3])
        return reinterpret_cast<void*>(static_cast<intptr_t>(error("SetBeats: bad arguments")));
    return reinterpret_cast<void*>(static_cast<intptr_t>(setBeats(
        static_cast<MediaItem*>(a[0]), static_cast<const char*>(a[1]), static_cast<const char*>(a[2]),
        *static_cast<double*>(a[3]),
        static_cast<int>(reinterpret_cast<intptr_t>(a[4])),
        static_cast<int>(reinterpret_cast<intptr_t>(a[5])))));
}

const char kSetBeatsDef[] =
    "int\0MediaItem*,const char*,const char*,double,int,int\0"
    "item,beatsCsv,downbeatsCsv,bpm,timeSigNum,timeSigDenom\0"
    "ReaBeat test hook: store a detection result (source-absolute seconds) for the item's active take.\0";

// --- ReaBeat_Test_Apply ---

int apply(MediaItem* item, const char* specText)
{
    using namespace ActionRunner;

    auto* take = item && ValidatePtr2(nullptr, item, "MediaItem*") ? GetActiveTake(item) : nullptr;
    if (!take)
        return error("Apply: invalid item");
    const auto stored = g_results.find(ReaperActions::itemKey(item, take));
    if (stored == g_results.end())
        return error("Apply: no detection result for this take");

    const auto spec = parseSpec(specText);
    Options o;
    bool ok = spec.count("action") == 1;
    ok &= choose<Action>(spec, "action",
        {{"stretch", Action::kStretchMarkers}, {"tempomap", Action::kTempoMap},
         {"match", Action::kMatchTempo}, {"sync", Action::kSync},
         {"click", Action::kClickTrack}, {"setsession", Action::kSetSession}}, o.action);
    ok &= choose<int>(spec, "quantize",
        {{"off", ReaperActions::kOff}, {"straight", ReaperActions::kStraight},
         {"bars", ReaperActions::kBars}, {"grid", ReaperActions::kProjectGrid}}, o.quantize);
    ok &= choose<ReaperActions::TempoMapMode>(spec, "tempomode",
        {{"constant", ReaperActions::kConstant}, {"bars", ReaperActions::kVariableBars},
         {"beats", ReaperActions::kVariableBeats}}, o.tempoMode);
    if (!ok)
        return error("Apply: unknown action or option in spec");
    o.strength = number(spec, "strength", 100) / 100.0;
    o.downbeatsOnly = number(spec, "downbeatsOnly", 0) != 0;
    o.alignDownbeat = number(spec, "align", 0) != 0;
    o.targetBpm = number(spec, "target", 0);
    o.userBpm = number(spec, "userBpm", 0);

    Reference ref;
    if (o.action == Action::kSync)
    {
        // ref is a plain item GUID: use that item's active take
        const auto it = spec.find("ref");
        for (int i = 0; it != spec.end() && i < CountMediaItems(nullptr); ++i)
        {
            auto* candidate = GetMediaItem(nullptr, i);
            char guid[64] = {};
            GetSetMediaItemInfo_String(candidate, "GUID", guid, false);
            if (it->second == guid)
            {
                ref.item = candidate;
                ref.take = GetActiveTake(candidate);
            }
        }
        const auto refData = ref.take ? g_results.find(ReaperActions::itemKey(ref.item, ref.take))
                                      : g_results.end();
        if (refData != g_results.end())
            ref.data = refData->second;
    }

    const auto result = run(item, take, stored->second, o, ref.item ? &ref : nullptr);
    g_status = result.message;
    return result.count > 0 ? result.count : -1;
}

void* applyVararg(void** a, int n)
{
    if (n < 2)
        return reinterpret_cast<void*>(static_cast<intptr_t>(error("Apply: bad arguments")));
    return reinterpret_cast<void*>(static_cast<intptr_t>(
        apply(static_cast<MediaItem*>(a[0]), static_cast<const char*>(a[1]))));
}

const char kApplyDef[] =
    "int\0MediaItem*,const char*\0item,spec\0"
    "ReaBeat test hook: run an action like the Apply button. spec is key=value;key=value.\0";

// --- ReaBeat_Test_GetStatus ---

void getStatus(char* buf, int size)
{
    if (buf && size > 0)
        snprintf(buf, static_cast<size_t>(size), "%s", g_status.c_str());
}

void* getStatusVararg(void** a, int n)
{
    if (n >= 2)
        getStatus(static_cast<char*>(a[0]), static_cast<int>(reinterpret_cast<intptr_t>(a[1])));
    return nullptr;
}

const char kGetStatusDef[] =
    "void\0char*,int\0bufOut,bufOut_sz\0ReaBeat test hook: last status or error text.\0";

// --- Synchronous detection ---
// PLACE FOR ReaBeat_Test_Detect(MediaItem* item): run BeatDetector on the item,
// store the result in g_results under ReaperActions::itemKey(item, take), set
// g_status, and register it below like the others.

} // namespace

void registerTestApi(reaper_plugin_info_t* rec)
{
    const char* enabled = std::getenv("REABEAT_TEST_API");
    if (!rec || !enabled || std::strcmp(enabled, "1") != 0)
        return;

    rec->Register("API_ReaBeat_Test_SetBeats", reinterpret_cast<void*>(setBeats));
    rec->Register("APIdef_ReaBeat_Test_SetBeats", const_cast<char*>(kSetBeatsDef));
    rec->Register("APIvararg_ReaBeat_Test_SetBeats", reinterpret_cast<void*>(setBeatsVararg));

    rec->Register("API_ReaBeat_Test_Apply", reinterpret_cast<void*>(apply));
    rec->Register("APIdef_ReaBeat_Test_Apply", const_cast<char*>(kApplyDef));
    rec->Register("APIvararg_ReaBeat_Test_Apply", reinterpret_cast<void*>(applyVararg));

    rec->Register("API_ReaBeat_Test_GetStatus", reinterpret_cast<void*>(getStatus));
    rec->Register("APIdef_ReaBeat_Test_GetStatus", const_cast<char*>(kGetStatusDef));
    rec->Register("APIvararg_ReaBeat_Test_GetStatus", reinterpret_cast<void*>(getStatusVararg));
}
