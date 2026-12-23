#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

// Find, download and verify the ONNX model file.
//
// Search order: next to the plugin, <plugin dir>/ReaBeat/models (both are
// portable copies placed by the user and are never modified or deleted), then
// ~/.reabeat/models, where the automatic download goes.

class ModelManager
{
public:
    // Existing files with a plausible size, best first (UTF-8 paths).
    static std::vector<std::string> findModels();

    // True for the file the automatic download manages (~/.reabeat/models).
    static bool isManagedCopy(const std::string& path);

    // Exact size and SHA-256 of the released model. Reads the whole file.
    static bool isIntact(const std::string& path);

    static std::string getModelDir();

    static constexpr const char* kModelFilename = "beat_this_final0.onnx";

    // The asset of the v2.0.0-model GitHub release
    static constexpr juce::int64 kModelSize = 83'077'779;
    static constexpr const char* kModelSha256 =
        "552dfc2b0d705e8eba77f75d8e4635de121d1884bf8bb6f1e4ad6c882ff5e384";

    // On a normal start only the size range is checked: a user may keep an own
    // export of the model next to the plugin, and hashing 79 MB takes time.
    static constexpr juce::int64 kPlausibleSizeMin = 70'000'000;
    static constexpr juce::int64 kPlausibleSizeMax = 100'000'000;
};

// One download attempt. run() blocks (call it on a worker thread); cancel() may
// be called from any thread and also interrupts a connection that hangs.
class ModelDownload
{
public:
    enum class Result { ok, cancelled, networkError, diskError, corrupt };

    Result run(const std::function<void(float)>& onProgress);
    void cancel();

private:
    std::atomic<bool> cancelled_ { false };
    std::mutex streamLock_;
    std::unique_ptr<juce::WebInputStream> stream_;
};
