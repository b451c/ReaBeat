#pragma once

struct reaper_plugin_info_t;

// Registers the ReaBeat_Test_* ReaScript functions used by tests/e2e. Does
// nothing unless the environment variable REABEAT_TEST_API is 1 at load time.
void registerTestApi(reaper_plugin_info_t* rec);
