#include "ModelManager.h"
#include <juce_core/juce_core.h>
#include <juce_cryptography/juce_cryptography.h>

#ifdef _WIN32
  #include <windows.h>
#else
  #include <dlfcn.h>
#endif

#ifndef REABEAT_MODEL_URL
#define REABEAT_MODEL_URL \
    "https://github.com/b451c/ReaBeat/releases/download/v2.0.0-model/beat_this_final0.onnx"
#endif

// Resolve the directory containing this plugin binary. Used to look for
// a portable model file next to the plugin (UserPlugins / portable REAPER).
static juce::File getPluginDirectory()
{
#ifdef _WIN32
    HMODULE hSelf = nullptr;
    GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        (LPCWSTR)&getPluginDirectory, &hSelf);
    if (!hSelf) return {};
    wchar_t buf[MAX_PATH] = {};
    if (GetModuleFileNameW(hSelf, buf, MAX_PATH) == 0) return {};
    return juce::File(juce::String(buf)).getParentDirectory();
#else
    Dl_info info{};
    if (dladdr((void*)&getPluginDirectory, &info) && info.dli_fname)
        return juce::File(juce::String::fromUTF8(info.dli_fname)).getParentDirectory();
    return {};
#endif
}

std::string ModelManager::getModelDir()
{
    auto home = juce::File::getSpecialLocation(juce::File::userHomeDirectory);
    return home.getChildFile(".reabeat").getChildFile("models").getFullPathName().toStdString();
}

// A truncated portable file must not shadow a good downloaded one
static bool hasPlausibleSize(const juce::File& f)
{
    if (!f.existsAsFile())
        return false;
    const auto size = f.getSize();
    return size >= ModelManager::kPlausibleSizeMin && size <= ModelManager::kPlausibleSizeMax;
}

static juce::File managedModelFile()
{
    return juce::File(juce::String::fromUTF8(ModelManager::getModelDir().c_str()))
        .getChildFile(ModelManager::kModelFilename);
}

static bool isIntactFile(const juce::File& f)
{
    if (f.getSize() != ModelManager::kModelSize)
        return false;
    juce::FileInputStream file(f);
    if (!file.openedOk())
        return false;
    juce::BufferedInputStream buffered(file, 1 << 20);  // the hash reads 64 bytes at a time
    return juce::SHA256(buffered).toHexString() == ModelManager::kModelSha256;
}

std::vector<std::string> ModelManager::findModels()
{
    std::vector<juce::File> places;
    const auto pluginDir = getPluginDirectory();
    if (pluginDir != juce::File())
    {
        places.push_back(pluginDir.getChildFile(kModelFilename));
        places.push_back(pluginDir.getChildFile("ReaBeat").getChildFile("models").getChildFile(kModelFilename));
    }
    places.push_back(managedModelFile());

    std::vector<std::string> found;
    for (auto& f : places)
        if (hasPlausibleSize(f))
            found.push_back(f.getFullPathName().toStdString());
    return found;
}

bool ModelManager::isManagedCopy(const std::string& path)
{
    return juce::File(juce::String::fromUTF8(path.c_str())) == managedModelFile();
}

bool ModelManager::isIntact(const std::string& path)
{
    return isIntactFile(juce::File(juce::String::fromUTF8(path.c_str())));
}

// --- Download ---

void ModelDownload::cancel()
{
    cancelled_ = true;
    const std::lock_guard<std::mutex> lock(streamLock_);
    if (stream_)
        stream_->cancel();
}

// Linux: JUCE loads libcurl on first use (JUCE_LOAD_CURL_SYMBOLS_LAZILY) and
// calls through a null pointer when there is none, which would crash REAPER.
// Same library names as juce_Network_curl.cpp.
static bool isNetworkAvailable()
{
#if JUCE_LINUX || JUCE_BSD
    for (auto* name : { "libcurl.so", "libcurl.so.4", "libcurl.so.3",
                        "libcurl-gnutls.so.4", "libcurl-gnutls.so.3" })
    {
        juce::DynamicLibrary lib;
        if (lib.open(name))
            return lib.getFunction("curl_multi_init") != nullptr;
    }
    return false;
#else
    return true;
#endif
}

ModelDownload::Result ModelDownload::run(const std::function<void(float)>& onProgress)
{
    if (!isNetworkAvailable())
        return Result::networkError;

    const auto destFile = managedModelFile();
    const auto dir = destFile.getParentDirectory();
    if (!dir.isDirectory() && dir.createDirectory().failed())
        return Result::diskError;

    // Left behind by a killed process. The age keeps a download that another
    // REAPER instance is running right now.
    for (auto& old : dir.findChildFiles(juce::File::findFiles, false,
                                        juce::String(ModelManager::kModelFilename) + "*.part"))
        if (old.getLastModificationTime() < juce::Time::getCurrentTime() - juce::RelativeTime::days(1))
            old.deleteFile();

    // The final name only ever holds a complete, verified file. The temporary
    // name is unique: two REAPER instances may download at the same time.
    const auto tempFile = dir.getChildFile(juce::String(ModelManager::kModelFilename) + "."
                                           + juce::Uuid().toString() + ".part");
    struct TempCleanup
    {
        const juce::File& file;
        ~TempCleanup() { file.deleteFile(); }
    } cleanup{tempFile};

    juce::WebInputStream* stream = nullptr;
    {
        const std::lock_guard<std::mutex> lock(streamLock_);
        stream_ = std::make_unique<juce::WebInputStream>(juce::URL(REABEAT_MODEL_URL), false);
        stream_->withConnectionTimeout(30000);
        stream = stream_.get();
    }
    if (cancelled_) return Result::cancelled;
    if (!stream->connect(nullptr) || stream->isError() || stream->getStatusCode() != 200)
        return cancelled_ ? Result::cancelled : Result::networkError;

    juce::int64 received = 0;
    {
        juce::FileOutputStream out(tempFile);
        if (out.failedToOpen())
            return Result::diskError;

        constexpr int kBufferSize = 65536;
        juce::HeapBlock<char> buffer(kBufferSize);
        int lastPercent = -1;
        while (!cancelled_)
        {
            const int n = stream->read(buffer.getData(), kBufferSize);
            if (n <= 0) break;
            received += n;
            if (received > ModelManager::kModelSize) break;  // not our file
            if (!out.write(buffer.getData(), static_cast<size_t>(n)))
                return Result::diskError;

            const int percent = static_cast<int>(received * 100 / ModelManager::kModelSize);
            if (onProgress && percent != lastPercent)
                onProgress(static_cast<float>(received) / static_cast<float>(ModelManager::kModelSize));
            lastPercent = percent;
        }
        out.flush();
        if (out.getStatus().failed())
            return Result::diskError;
    }
    if (cancelled_) return Result::cancelled;
    if (received < ModelManager::kModelSize) return Result::networkError;  // connection dropped
    if (!isIntactFile(tempFile)) return Result::corrupt;

    // Another instance may have finished first; on Windows its copy is then
    // open in ONNX Runtime and cannot be replaced - and need not be
    if (destFile.getSize() == ModelManager::kModelSize && isIntactFile(destFile))
        return Result::ok;
    return tempFile.replaceFileIn(destFile) ? Result::ok : Result::diskError;
}
