#include "TestApi.h"
#include "ActionRunner.h"
#include "BeatDetector.h"
#include "Companions.h"
#include "ModelManager.h"
#include "OrtRuntime.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <locale>
#include <map>
#include <sstream>
#include <string>
#include <unordered_map>

// Test hook: lets a ReaScript drive the detection and ActionRunner in a real
// REAPER with the ReaBeat window closed. No JUCE initialisation is needed: the
// model lookup uses juce::File and juce::String only.

namespace
{

std::unordered_map<std::string, BeatData> g_results;  // by ReaperActions::itemKey
std::string g_status;

int error(const std::string& message)
{
    g_status = message;
    return -1;
}

// Independent of the C locale; rejects "nan", "inf", overflow and trailing text.
bool parseNumber(const std::string& text, double& value)
{
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    return (in >> value) && (in >> std::ws).eof() && std::isfinite(static_cast<float>(value));
}

bool parseCsv(const char* csv, std::vector<float>& out)
{
    std::istringstream in(csv ? csv : "");
    for (std::string token; std::getline(in, token, ',');)
    {
        double value = 0;
        if (!parseNumber(token, value))
            return false;
        out.push_back(static_cast<float>(value));
    }
    return true;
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

// Leaves value alone if the key is absent; false = not a number.
bool number(const std::map<std::string, std::string>& spec, const char* key, double& value)
{
    const auto it = spec.find(key);
    return it == spec.end() || parseNumber(it->second, value);
}

// --- ReaBeat_Test_SetBeats ---

int setBeats(MediaItem* item, const char* beatsCsv, const char* downbeatsCsv,
             double bpm, int timeSigNum, int timeSigDenom)
{
    auto* take = item && ValidatePtr2(nullptr, item, "MediaItem*") ? GetActiveTake(item) : nullptr;
    if (!take)
        return error("SetBeats: invalid item");
    BeatData data;
    if (!parseCsv(beatsCsv, data.beats) || !parseCsv(downbeatsCsv, data.downbeats)
        || !std::isfinite(bpm) || bpm < 0)
        return error("SetBeats: not a number");
    data.tempo = bpm;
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
    ok &= choose<MidiMode>(spec, "midi",
        {{"auto", MidiMode::kAuto}, {"grid", MidiMode::kFollowGrid}, {"keep", MidiMode::kKeepTiming}}, o.midi);
    if (!ok)
        return error("Apply: unknown action or option in spec");
    double strength = 100, downbeatsOnly = 0, align = 0;
    if (!number(spec, "strength", strength) || !number(spec, "downbeatsOnly", downbeatsOnly)
        || !number(spec, "align", align) || !number(spec, "target", o.targetBpm)
        || !number(spec, "userBpm", o.userBpm))
        return error("Apply: not a number in spec");
    o.strength = strength / 100.0;
    o.downbeatsOnly = downbeatsOnly != 0;
    o.alignDownbeat = align != 0;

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

    const auto windows = Companions::setTempoSource([](MediaItem* i)
    {
        const auto found = g_results.find(ReaperActions::itemKey(i, GetActiveTake(i)));
        return found == g_results.end() ? 0.0 : found->second.tempo;
    });
    const auto result = run(item, take, stored->second, o, ref.item ? &ref : nullptr);
    Companions::setTempoSource(windows);
    g_status = result.message;
    if (result.count > 0)
        return result.count;
    return result.level == Level::kSuccess ? 0 : -1;  // 0 = there was nothing to change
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
    "ReaBeat test hook: run an action like the Apply button. spec is key=value;key=value. "
    "Returns what the action made (markers, notes or 1), 0 = nothing to change, -1 = refused or failed.\0";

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

// --- ReaBeat_Test_Detect ---

enum DetectError
{
    kNoAudioItem = -1,      // invalid item, no active take, no audio file
    kModelMissing = -2,
    kModelLoadFailed = -3,
    kDetectionFailed = -4,
    kBufferTooSmall = -5,   // the result is stored, but the strings are cut
    kRuntimeUnusable = -6,  // ONNX Runtime missing or too old
};

bool (*g_reallocBuffer)(char** ptr, int* size, int newSize) = nullptr;

bool writeString(const std::string& text, char* buffer, int size)
{
    const int needed = static_cast<int>(text.size()) + 1;
    if (buffer && needed > size && g_reallocBuffer)
        g_reallocBuffer(&buffer, &size, needed);
    if (!buffer || size < 1)
        return false;
    snprintf(buffer, static_cast<size_t>(size), "%s", text.c_str());
    return needed <= size;
}

// Comma-separated seconds with six decimals. Integer formatting: a system
// locale with a decimal comma must not leak into the list.
std::string toCsv(const std::vector<float>& times)
{
    std::string out;
    char text[32];
    for (float t : times)
    {
        const auto micros = static_cast<long long>(static_cast<double>(t) * 1e6 + 0.5);
        snprintf(text, sizeof(text), "%s%lld.%06lld", out.empty() ? "" : ",",
                 micros / 1000000, micros % 1000000);
        out += text;
    }
    return out;
}

int detect(MediaItem* item, char* beatsOut, int beatsSize, char* downbeatsOut, int downbeatsSize,
           double* bpmOut, int* timeSigNumOut, int* timeSigDenomOut, double* confidenceOut)
{
    if (bpmOut) *bpmOut = 0.0;
    if (timeSigNumOut) *timeSigNumOut = 0;
    if (timeSigDenomOut) *timeSigDenomOut = 0;
    if (confidenceOut) *confidenceOut = 0.0;
    writeString({}, downbeatsOut, downbeatsSize);

    auto fail = [&](DetectError code, const std::string& reason)
    {
        error("Detect: " + reason);
        writeString(reason, beatsOut, beatsSize);
        return static_cast<int>(code);
    };

    auto* take = item && ValidatePtr2(nullptr, item, "MediaItem*") ? GetActiveTake(item) : nullptr;
    auto* source = take ? GetMediaItemTake_Source(take) : nullptr;
    char path[4096] = {};
    if (source)
        GetMediaSourceFileName(source, path, sizeof(path));
    if (!path[0])
        return fail(kNoAudioItem, "item has no audio file");

    // An old result must not survive a failed detection
    const auto key = ReaperActions::itemKey(item, take);
    g_results.erase(key);

    if (!OrtRuntime::isUsable())
        return fail(kRuntimeUnusable, OrtRuntime::error());
    const auto models = ModelManager::findModels();
    if (models.empty())
        return fail(kModelMissing, "model file not found");
    const auto& modelPath = models.front();

    BeatDetector detector;
    if (!detector.loadModel(modelPath))
        return fail(kModelLoadFailed, "model failed to load: " + modelPath);
    const double loop = ActionRunner::loopLength(item, take);
    const auto result = detector.detectFile(path, nullptr, nullptr,
                                            loop > 0 ? SourceRange{0, loop} : ReaperActions::audibleSource(take, item));
    if (!result.error.empty())
        return fail(kDetectionFailed, result.error);

    BeatData data;
    data.beats = result.beats;
    data.downbeats = result.downbeats;
    data.tempo = result.tempo;
    data.timeSigNum = result.timeSigNum;
    data.timeSigDenom = result.timeSigDenom;
    g_results[key] = std::move(data);

    if (bpmOut) *bpmOut = result.tempo;
    if (timeSigNumOut) *timeSigNumOut = result.timeSigNum;
    if (timeSigDenomOut) *timeSigDenomOut = result.timeSigDenom;
    if (confidenceOut) *confidenceOut = result.confidence;

    const bool beatsFit = writeString(toCsv(result.beats), beatsOut, beatsSize);
    const bool downbeatsFit = writeString(toCsv(result.downbeats), downbeatsOut, downbeatsSize);
    if (!beatsFit || !downbeatsFit)
    {
        error("Detect: output buffer too small");
        return kBufferTooSmall;
    }
    g_status = "Detect: " + std::to_string(result.beats.size()) + " beats"
             + (result.warning.empty() ? "" : " - " + result.warning);
    return static_cast<int>(result.beats.size());
}

void* detectVararg(void** a, int n)
{
    if (n < 9)
        return reinterpret_cast<void*>(static_cast<intptr_t>(error("Detect: bad arguments")));
    return reinterpret_cast<void*>(static_cast<intptr_t>(detect(
        static_cast<MediaItem*>(a[0]),
        static_cast<char*>(a[1]), static_cast<int>(reinterpret_cast<intptr_t>(a[2])),
        static_cast<char*>(a[3]), static_cast<int>(reinterpret_cast<intptr_t>(a[4])),
        static_cast<double*>(a[5]), static_cast<int*>(a[6]), static_cast<int*>(a[7]),
        static_cast<double*>(a[8]))));
}

// "NeedBig" in the names makes REAPER pass a growable buffer; a plain
// "...Out" string is cut at 1024 characters.
const char kDetectDef[] =
    "int\0MediaItem*,char*,int,char*,int,double*,int*,int*,double*\0"
    "item,beatsOutNeedBig,beatsOutNeedBig_sz,downbeatsOutNeedBig,downbeatsOutNeedBig_sz,"
    "bpmOut,timeSigNumOut,timeSigDenomOut,confidenceOut\0"
    "ReaBeat test hook: detect beats of the item's active take, wait for the result and store it for "
    "ReaBeat_Test_Apply. Returns the number of beats, or a negative error code with the reason in beatsOut. "
    "Times are comma-separated source-absolute seconds.\0";

} // namespace

void registerTestApi(reaper_plugin_info_t* rec)
{
    const char* enabled = std::getenv("REABEAT_TEST_API");
    if (!rec || !enabled || std::strcmp(enabled, "1") != 0)
        return;

    rec->Register("API_ReaBeat_Test_SetBeats", reinterpret_cast<void*>(setBeats));
    rec->Register("APIdef_ReaBeat_Test_SetBeats", const_cast<char*>(kSetBeatsDef));
    rec->Register("APIvararg_ReaBeat_Test_SetBeats", reinterpret_cast<void*>(setBeatsVararg));

    g_reallocBuffer = reinterpret_cast<decltype(g_reallocBuffer)>(rec->GetFunc("realloc_cmd_ptr"));
    rec->Register("API_ReaBeat_Test_Detect", reinterpret_cast<void*>(detect));
    rec->Register("APIdef_ReaBeat_Test_Detect", const_cast<char*>(kDetectDef));
    rec->Register("APIvararg_ReaBeat_Test_Detect", reinterpret_cast<void*>(detectVararg));

    rec->Register("API_ReaBeat_Test_Apply", reinterpret_cast<void*>(apply));
    rec->Register("APIdef_ReaBeat_Test_Apply", const_cast<char*>(kApplyDef));
    rec->Register("APIvararg_ReaBeat_Test_Apply", reinterpret_cast<void*>(applyVararg));

    rec->Register("API_ReaBeat_Test_GetStatus", reinterpret_cast<void*>(getStatus));
    rec->Register("APIdef_ReaBeat_Test_GetStatus", const_cast<char*>(kGetStatusDef));
    rec->Register("APIvararg_ReaBeat_Test_GetStatus", reinterpret_cast<void*>(getStatusVararg));
}
