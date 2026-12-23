#include "ReaperOptional.h"

ReaperOptionalApi g_reaperOptional;

template <typename Fn>
static void resolve(Fn& fn, void* (*getFunc)(const char*), const char* name)
{
    fn = reinterpret_cast<Fn>(getFunc(name));
}

void loadReaperOptionalApi(void* (*getFunc)(const char*))
{
    if (!getFunc)
        return;
    resolve(g_reaperOptional.GetSetTempoTimeSigMarkerFlag, getFunc, "GetSetTempoTimeSigMarkerFlag");
    resolve(g_reaperOptional.GetSetProjectInfo, getFunc, "GetSetProjectInfo");
    resolve(g_reaperOptional.projectconfig_var_getoffs, getFunc, "projectconfig_var_getoffs");
    resolve(g_reaperOptional.projectconfig_var_addr, getFunc, "projectconfig_var_addr");
}
