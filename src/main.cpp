// ReaBeat Native - Neural beat detection for REAPER
// REAPER extension entry point (JUCE + WDL/SWELL)

#define REAPERAPI_IMPLEMENT
#include "ReaperApi.h"  // REAPER API (minimal function set)

#include <juce_gui_basics/juce_gui_basics.h>
#include "DockableWindow.h"
#include "ReaperOptional.h"
#include "SavedResults.h"
#include "TestApi.h"
#include "TestUiHooks.h"


#include <cstring>
#include <memory>

// --- Globals ---

static std::unique_ptr<DockableWindow> g_window;
static int g_cmdToggle = 0;
static bool g_juceInitialised = false;

DockableWindow* getReaBeatWindow() { return g_window.get(); }

// --- JUCE message pump (Linux only) ---
// On Windows and macOS JUCE posts its messages to a hidden window / the main
// run loop, so REAPER's own loop delivers them. Pumping there as well is not
// just unnecessary: runDispatchLoopUntil pulls messages of the whole thread,
// including REAPER's keyboard events, and dispatches them past REAPER's
// accelerator handling (Space/Esc/F3 needed several presses).
// On Linux nobody else reads JUCE's X11 connection and message queue, and the
// pump touches nothing of REAPER's.
#if defined(__linux__) || defined(__FreeBSD__)
#define REABEAT_NEEDS_JUCE_PUMP 1
#include <juce_events/native/juce_EventLoopInternal_linux.h>

static void juceMessagePump()
{
    // Only while the window is visible, and once more after that: a menu that was
    // open has to leave the screen. Later messages wait for the next open.
    static bool wasVisible = false;
    if (!g_juceInitialised) return;
    const bool visible = g_window && g_window->isVisible();
    if (visible || wasVisible)
    {
        // JUCE reads X11 events only when new bytes arrive on the connection. An
        // event that came along with the answer to some query (focus, geometry)
        // is already in Xlib's queue: without this it waits for the next event.
        for (int fd : juce::LinuxEventLoopInternal::getRegisteredFds())
            juce::LinuxEventLoopInternal::invokeEventLoopCallbackForFd(fd);
        if (g_window && g_window->isVisible()) g_window->keepFocusAfterClick();
        juce::MessageManager::getInstance()->runDispatchLoopUntil(2);
    }
    wasVisible = visible;
}
#endif

// --- Action handler ---

static bool onAction(int command, int)
{
    if (command != g_cmdToggle)
        return false;

    if (!g_juceInitialised)
    {
        juce::initialiseJuce_GUI();
        g_juceInitialised = true;
    }

    if (!g_window)
    {
        g_window = std::make_unique<DockableWindow>();
        g_window->create();

        if (auto* content = g_window->getContent())
        {
            content->onToggleDock = []() { if (g_window) g_window->toggleDock(); };
            content->onIsDocked = []() -> bool { return g_window && g_window->isDocked(); };
            content->onUiScaleChanged = []() { if (g_window) g_window->relayoutContent(); };
        }
        return true;
    }
    g_window->toggleVisibility();

    return true;
}

// --- Toggle state callback ---

static int toggleActionState(int command)
{
    if (command == g_cmdToggle)
    {
        if (g_window && g_window->isVisible())
            return 1;
        return 0;
    }
    return -1;
}

// --- Extensions menu ---

static void onCustomMenu(const char* menuId, void* menu, int flag)
{
    // flag 0 = REAPER builds the default menu; the entry then belongs to it and
    // the user can move or remove it (Options > Customize menus/toolbars)
    if (flag != 0 || !menuId || std::strcmp(menuId, "Main extensions") != 0)
        return;

    char label[] = "ReaBeat: Show/Hide Window";
    MENUITEMINFO mi{};
    mi.cbSize = sizeof(mi);
    mi.fMask = MIIM_TYPE | MIIM_ID;
    mi.fType = MFT_STRING;
    mi.wID = static_cast<UINT>(g_cmdToggle);
    mi.dwTypeData = label;

    auto h = static_cast<HMENU>(menu);
    InsertMenuItem(h, GetMenuItemCount(h), TRUE, &mi);
}

// --- Cleanup ---

static void onExit()
{
    g_window.reset();

    if (g_juceInitialised)
    {
        shutdownUiTestHooks();
        juce::shutdownJuce_GUI();
        g_juceInitialised = false;
    }
}

// --- Unsupported REAPER: explain instead of silently not loading ---

static int g_cmdUnsupported = 0;

static bool onUnsupportedAction(int command, int /*flag*/)
{
    if (command != g_cmdUnsupported || g_cmdUnsupported == 0)
        return false;
    // Only functions that exist in every REAPER with the extension API are
    // used here; they are looked up by hand because the API table failed.
    if (MB)
        MB("ReaBeat cannot run in this REAPER version: it is missing functions "
           "that ReaBeat needs.\n\nPlease update REAPER (Help > Check for updates), "
           "then restart.", "ReaBeat", 0);
    return true;
}

static int registerUnsupportedStub(reaper_plugin_info_t* rec)
{
    // MB is part of the minimal set; if even that is absent there is nothing
    // useful to show and the load is refused as before.
    if (!MB)
        return 0;
    g_cmdUnsupported = rec->Register("command_id", (void*)"ReaBeat_ShowWindow");
    if (!g_cmdUnsupported)
        return 0;
    static gaccel_register_t accel = {{0, 0, 0}, "ReaBeat: Show/Hide Window"};
    accel.accel.cmd = static_cast<unsigned short>(g_cmdUnsupported);
    rec->Register("gaccel", &accel);
    rec->Register("hookcommand", (void*)onUnsupportedAction);
    return 1;
}

// --- Entry point ---

extern "C" {

REAPER_PLUGIN_DLL_EXPORT int ReaperPluginEntry(
    HINSTANCE hInstance, reaper_plugin_info_t* rec)
{
    // Cleanup path
    if (!rec)
    {
        onExit();
        return 0;
    }

    // Version check
    if (rec->caller_version != REAPER_PLUGIN_VERSION)
        return 0;

    // Resolve the REAPER API functions ReaBeat uses (minimal set, see ReaperApi.h).
    // On a REAPER too old to provide one of them, do NOT fail silently (users then
    // see "nothing happened" and cannot tell why): keep the action registered and
    // explain what is wrong when it is run.
    if (REAPERAPI_LoadAPI(rec->GetFunc) != 0)
        return registerUnsupportedStub(rec);
    loadReaperOptionalApi(rec->GetFunc);

    // Register toggle action FIRST - bailing out after a timer registration
    // would leave REAPER calling into a DLL that reported failed load
    g_cmdToggle = rec->Register("command_id", (void*)"ReaBeat_ShowWindow");
    if (!g_cmdToggle)
        return 0;

#if REABEAT_NEEDS_JUCE_PUMP
    rec->Register("timer", (void*)(void(*)())juceMessagePump);
#endif

    static gaccel_register_t accel = {{0, 0, 0}, "ReaBeat: Show/Hide Window"};
    accel.accel.cmd = static_cast<unsigned short>(g_cmdToggle);
    rec->Register("gaccel", &accel);

    rec->Register("hookcommand", (void*)onAction);
    rec->Register("toggleaction", (void*)toggleActionState);
    rec->Register("atexit", (void*)onExit);
    SavedResults::registerWith(rec);
    registerTestApi(rec);  // no-op unless REABEAT_TEST_API=1

    // Extensions > ReaBeat: Show/Hide Window
    rec->Register("hookcustommenu", (void*)onCustomMenu);
    AddExtensionsMainMenu();

    // Automated UI tests only (REABEAT_TEST_API=1 in REAPER's environment)
    if (uiTestHooksRequested())
        registerUiTestHooks(rec);

    return 1;
}

} // extern "C"
