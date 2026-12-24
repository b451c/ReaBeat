#pragma once

// Loading and checking the ONNX Runtime shared library.
//
// ReaBeat does not link against ONNX Runtime. It loads its own copy, by full
// path from the plugin's directory, the first time detection needs it:
//  - a copy brought into REAPER by another extension is never used instead
//    (by name, Windows and Linux both hand out whichever copy came first);
//  - a missing or unusable file costs beat detection, not the whole plugin.

namespace OrtRuntime
{
    // Loads the library now instead of on the first isUsable() call. Optional.
    void preload();

    // Loads the library on the first call (thread-safe). True when ORT calls
    // are safe; must be checked before the first one.
    bool isUsable();

    // Why isUsable() is false, as a one-line message for the status bar;
    // empty when the runtime is fine.
    const char* error();
}
