#include "OrtRuntime.h"

#if REABEAT_HAS_ONNX
#include <onnxruntime_cxx_api.h>
#include <string>

#ifdef _WIN32
#include <windows.h>
#else
#include <cstdio>
#include <dlfcn.h>
#include <unistd.h>
#endif

#ifndef ORT_API_MANUAL_INIT
#error "Build with ORT_API_MANUAL_INIT: the ORT headers would otherwise call the library during static initialisation"
#endif

// Accepted file names; the first one present is used.
//  1. The installed name (ReaPack, REAPER package, local build). Unique, so that
//     neither a package manager nor the system loader takes another extension's
//     copy for ours. The same name is in CMakeLists.txt, build.yml and index.xml.
//  2. The name on the release page, for people who copy the files by hand.
//  3. The name ReaBeat 2.0.3 and older used.
static const char* const kNames[] = {
#if defined(_WIN32)
    "reabeat_onnxruntime-x64.dll", "onnxruntime.dll",
#elif defined(__APPLE__) && defined(__aarch64__)
    "libreabeat_onnxruntime-arm64.dylib", "libonnxruntime-macOS-arm64.dylib", "libonnxruntime.1.24.4.dylib",
#elif defined(__APPLE__)
    "libreabeat_onnxruntime-x86_64.dylib", "libonnxruntime-macOS-x86_64.dylib", "libonnxruntime.1.16.3.dylib",
#elif defined(__aarch64__)
    "libreabeat_onnxruntime-aarch64.so", "libonnxruntime.so.1-Linux-aarch64", "libonnxruntime.so.1",
#else
    "libreabeat_onnxruntime-x86_64.so", "libonnxruntime.so.1-Linux-x86_64", "libonnxruntime.so.1",
#endif
};

using GetApiBaseFn = const OrtApiBase* (ORT_API_CALL*)();

enum class Open { ok, missing, damaged, noVcRuntime };

#ifdef _WIN32

static std::wstring ownDirectory()
{
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
                                | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&ownDirectory), &self))
        return {};  // never fall back to REAPER's own directory
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(self, &path[0], static_cast<DWORD>(path.size())));
    return path.substr(0, path.find_last_of(L"\\/") + 1);
}

static Open openFile(const std::wstring& dir, const char* name, GetApiBaseFn& getApiBase)
{
    const std::wstring path = dir + std::wstring(name, name + strlen(name));
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES)
        return Open::missing;

    // Windows would otherwise show a modal error box for a damaged file; the
    // status bar reports it instead
    DWORD oldMode = 0;
    SetThreadErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX, &oldMode);
    // Dependencies (the Visual C++ runtime) are looked up next to the DLL and
    // in the standard system directories
    const HMODULE lib = LoadLibraryExW(path.c_str(), nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    const DWORD code = GetLastError();
    SetThreadErrorMode(oldMode, nullptr);

    if (!lib)
        return code == ERROR_BAD_EXE_FORMAT ? Open::damaged : Open::noVcRuntime;
    getApiBase = reinterpret_cast<GetApiBaseFn>(GetProcAddress(lib, "OrtGetApiBase"));
    return getApiBase ? Open::ok : Open::damaged;
}

#else

static std::string ownDirectory()
{
    Dl_info self{};
    if (!dladdr(reinterpret_cast<void*>(&ownDirectory), &self) || !self.dli_fname)
        return {};
    const std::string path = self.dli_fname;
    return path.substr(0, path.find_last_of('/') + 1);
}

static Open openFile(const std::string& dir, const char* name, GetApiBaseFn& getApiBase)
{
    const std::string path = dir + name;
    if (access(path.c_str(), F_OK) != 0)
        return Open::missing;

    // RTLD_LOCAL: our copy's symbols stay invisible to other libraries
    if (void* lib = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL))
        getApiBase = reinterpret_cast<GetApiBaseFn>(dlsym(lib, "OrtGetApiBase"));
    if (getApiBase)
        return Open::ok;
    const char* detail = dlerror();
    fprintf(stderr, "ReaBeat: %s\n", detail ? detail : path.c_str());
    return Open::damaged;
}

#endif

// Returns the message for error(), empty on success. The library is never
// unloaded: ORT keeps global state and threads.
static std::string load()
{
    const auto dir = ownDirectory();
    if (dir.empty())
        return "Cannot find the ReaBeat plugin folder - reinstall ReaBeat";

    for (const char* name : kNames)
    {
        GetApiBaseFn getApiBase = nullptr;
        switch (openFile(dir, name, getApiBase))
        {
        case Open::missing:
            continue;
        case Open::damaged:
#ifdef __APPLE__
            return std::string(name) + " is damaged or blocked by macOS - see the README";
#else
            return std::string(name) + " is damaged or not made for this system - reinstall ReaBeat";
#endif
        case Open::noVcRuntime:
            return std::string(name) + " did not load - install the Visual C++ 2015-2022 x64 runtime";
        case Open::ok:
            break;
        }
        // Null when the library is older than the headers; the C++ API would
        // dereference it
        const OrtApi* api = getApiBase()->GetApi(ORT_API_VERSION);
        if (!api)
            return std::string(name) + " is too old - reinstall ReaBeat (both files)";
        Ort::InitApi(api);
        return {};
    }
    return std::string(kNames[0]) + " is missing from UserPlugins - reinstall ReaBeat (both files)";
}

const char* OrtRuntime::error()
{
    static const std::string message = load();
    return message.c_str();
}

#else

const char* OrtRuntime::error() { return "This build of ReaBeat has no ONNX Runtime"; }

#endif

bool OrtRuntime::isUsable()
{
    return error()[0] == '\0';
}

void OrtRuntime::preload()
{
    error();
}
