/* Test extension that stands for any other REAPER extension with its own ONNX Runtime.
 *
 * It loads the library named by the environment variable REABEAT_ORTCLASH_LIB by full path,
 * as such extensions do, when REAPER starts.
 * Linux then answers every later request for that SONAME with this copy, Windows every request
 * for that file name. For Lua it adds OrtClash_Info(): version of its library and load order.
 * Build: build.sh / build.bat. Used by the runners in the parent folder.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#define EXPORT __declspec(dllexport)
#else
#include <dlfcn.h>
#define EXPORT __attribute__((visibility("default")))
#endif

/* The beginning of reaper_plugin_info_t (reaper_plugin.h) and OrtApiBase (onnxruntime_c_api.h) */
typedef struct { int version; void* mainWindow; int (*Register)(const char*, void*); void* (*GetFunc)(const char*); } PluginInfo;
typedef struct { const void* (*GetApi)(unsigned); const char* (*GetVersionString)(void); } ApiBase;

static char g_info[2048] = "not loaded";
static const char* info(void) { return g_info; }
static void* infoVararg(void** args, int count) { (void)args; (void)count; return g_info; }

static const ApiBase* loadLibrary(const char* path)
{
    const ApiBase* (*getBase)(void) = NULL;
#ifdef _WIN32
    HMODULE lib = LoadLibraryA(path);
    if (lib) *(FARPROC*)&getBase = GetProcAddress(lib, "OrtGetApiBase");
#else
    void* lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (lib) *(void**)&getBase = dlsym(lib, "OrtGetApiBase");
    else snprintf(g_info, sizeof(g_info), "not loaded: %s", dlerror());
#endif
    return getBase ? getBase() : NULL;
}

EXPORT int ReaperPluginEntry(void* instance, PluginInfo* rec)
{
    const char* path = getenv("REABEAT_ORTCLASH_LIB");
    const ApiBase* base;
    (void)instance;
    if (!rec || !path)
        return 0;
    base = loadLibrary(path);
    if (base)
        snprintf(g_info, sizeof(g_info), "ONNX Runtime %s loaded %s ReaBeat", base->GetVersionString(),
                 rec->GetFunc("ReaBeat_Test_Apply") ? "after" : "before");
    rec->Register("API_OrtClash_Info", (void*)info);
    rec->Register("APIdef_OrtClash_Info", (void*)"const char*\0\0\0Test extension: its ONNX Runtime.\0");
    rec->Register("APIvararg_OrtClash_Info", (void*)infoVararg);
    return 1;
}
