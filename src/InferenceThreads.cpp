#include "InferenceThreads.h"
#include <algorithm>
#include <thread>

#if defined(__APPLE__)
  #include <sys/sysctl.h>
#elif __has_include(<juce_core/juce_core.h>)
  #include <juce_core/juce_core.h>
#endif

// Cores worth putting inference on: performance cores on Apple Silicon
// (one efficiency core would hold back every parallel section), physical
// cores elsewhere (hyper-threads share the same vector units).
static int fastCoreCount()
{
#if defined(__APPLE__)
    for (const char* key : {"hw.perflevel0.physicalcpu", "hw.physicalcpu"})
    {
        int n = 0;
        size_t size = sizeof(n);
        if (sysctlbyname(key, &n, &size, nullptr, 0) == 0 && n > 0)
            return n;
    }
#elif __has_include(<juce_core/juce_core.h>)
    if (int n = juce::SystemStats::getNumPhysicalCpus(); n > 0)
        return n;
#endif
    return static_cast<int>(std::thread::hardware_concurrency()) / 2;
}

int inferenceThreadCount()
{
    // Two fast cores stay free for REAPER's audio and UI threads, which keep
    // running during detection. Never fewer than the 4 threads every version
    // so far has used (capped at the logical core count), never more than 8.
    const int logical = std::max(1, static_cast<int>(std::thread::hardware_concurrency()));
    return std::min(logical, std::clamp(fastCoreCount() - 2, 4, 8));
}
