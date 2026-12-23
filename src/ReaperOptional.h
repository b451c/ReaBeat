#pragma once

#include "ReaperApi.h"

// REAPER functions ReaBeat can live without. They are NOT in the mandatory list
// in ReaperApi.h, because a missing mandatory function stops the extension from
// loading. Every pointer here may be null: check before use.
struct ReaperOptionalApi
{
    // REAPER 7.19+. flag: &1 = sets time signature, &4 = allow a partial measure before
    int (*GetSetTempoTimeSigMarkerFlag)(ReaProject*, int idx, int flag, bool set) = nullptr;
    // Ruler lanes exist only in newer versions
    double (*GetSetProjectInfo)(ReaProject*, const char* desc, double value, bool set) = nullptr;
    // Access to project settings by name (C++ API only, not in ReaScript)
    int (*projectconfig_var_getoffs)(const char* name, int* szOut) = nullptr;
    void* (*projectconfig_var_addr)(ReaProject*, int idx) = nullptr;
};

extern ReaperOptionalApi g_reaperOptional;

// Called once from ReaperPluginEntry.
void loadReaperOptionalApi(void* (*getFunc)(const char*));
