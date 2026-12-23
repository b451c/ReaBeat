#pragma once

// UI test hooks: ReaScript functions that let an automated test drive the
// ReaBeat window inside a real REAPER without OS-level input or screen capture.
// Registered ONLY when the environment variable REABEAT_TEST_API=1 is set when
// the plugin loads, so the functions do not exist in a normal installation.

class DockableWindow;
struct reaper_plugin_info_t;

// Defined in main.cpp: the current window, or nullptr when none was opened yet.
DockableWindow* getReaBeatWindow();

bool uiTestHooksRequested();
void registerUiTestHooks(reaper_plugin_info_t* rec);
void shutdownUiTestHooks();  // before shutdownJuce_GUI
