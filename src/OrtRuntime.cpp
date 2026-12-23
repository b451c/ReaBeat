#include "OrtRuntime.h"

#if REABEAT_HAS_ONNX
#include <onnxruntime_cxx_api.h>
#endif

#ifdef _WIN32
#include <windows.h>
#include <delayimp.h>
#include <shlwapi.h>

static HMODULE g_ortModule = nullptr;
static DWORD g_ortLoadError = 0;

void OrtRuntime::preload()
{
    HMODULE hSelf = nullptr;
    GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        (LPCWSTR)&g_ortModule, &hSelf);
    // Without a valid module handle GetModuleFileNameW would return
    // REAPER.exe's path and we'd silently preload from the wrong directory
    // (reintroducing the System32 DLL problem)
    if (!hSelf)
        return;

    wchar_t dllDir[MAX_PATH] = {};
    if (GetModuleFileNameW(hSelf, dllDir, MAX_PATH) == 0)
        return;
    PathRemoveFileSpecW(dllDir);

    wchar_t ortPath[MAX_PATH] = {};
    PathCombineW(ortPath, dllDir, L"onnxruntime.dll");

    if (!PathFileExistsW(ortPath))
    {
        g_ortLoadError = ERROR_FILE_NOT_FOUND;
        return;
    }

    // Dependencies (the Visual C++ runtime) are looked up next to the DLL and
    // in the standard system directories
    // Windows would otherwise show a modal error box during REAPER's startup
    // for a damaged file; the ReaBeat window reports it instead
    DWORD oldMode = 0;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &oldMode);
    g_ortModule = LoadLibraryExW(ortPath, nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!g_ortModule)
        g_ortLoadError = GetLastError();
    SetThreadErrorMode(oldMode, nullptr);
}

// Delay-load resolves by bare name, so it could pick another onnxruntime.dll
// already loaded into REAPER by some other plugin. Hand it our module instead.
static FARPROC WINAPI ortDelayLoadHook(unsigned notify, PDelayLoadInfo info)
{
    if (notify == dliNotePreLoadLibrary && g_ortModule
        && lstrcmpiA(info->szDll, "onnxruntime.dll") == 0)
        return reinterpret_cast<FARPROC>(g_ortModule);
    return nullptr;
}

extern "C" const PfnDliHook __pfnDliNotifyHook2 = ortDelayLoadHook;

#else
void OrtRuntime::preload() {}
#endif

const char* OrtRuntime::error()
{
#if REABEAT_HAS_ONNX
#ifdef _WIN32
    if (!g_ortModule)
    {
        if (g_ortLoadError == ERROR_FILE_NOT_FOUND)
            return "onnxruntime.dll is missing - copy it next to the ReaBeat DLL in UserPlugins";
        if (g_ortLoadError == ERROR_BAD_EXE_FORMAT)
            return "onnxruntime.dll is damaged or not 64-bit - reinstall ReaBeat";
        return "onnxruntime.dll did not load - install the Visual C++ 2015-2022 x64 runtime";
    }
#endif
    // A runtime older than the headers returns null here, and the C++ API
    // would dereference it
    static const bool versionOk = OrtGetApiBase()->GetApi(ORT_API_VERSION) != nullptr;
    return versionOk ? "" : "The ONNX Runtime next to the plugin is too old - reinstall ReaBeat (both files)";
#else
    return "This build of ReaBeat has no ONNX Runtime";
#endif
}

bool OrtRuntime::isUsable()
{
    return error()[0] == '\0';
}
