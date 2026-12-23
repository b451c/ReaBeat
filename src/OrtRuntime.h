#pragma once

// Loading and checking the ONNX Runtime shared library.
//
// macOS/Linux: a normal dynamic link, the library sits next to the plugin.
// Windows: onnxruntime.dll is delay-loaded (see CMakeLists.txt) and preload()
// picks the copy next to the plugin, because System32 may hold an older one.

namespace OrtRuntime
{
    // Call once at plugin load, before anything touches ORT. Never fails
    // loudly: the plugin still loads and the window reports error().
    void preload();

    // True when ORT calls are safe. Must be checked before the first one.
    bool isUsable();

    // Why isUsable() is false, as a one-line message for the status bar;
    // empty when the runtime is fine.
    const char* error();
}
