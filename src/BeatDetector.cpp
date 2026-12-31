#include "BeatDetector.h"
#include "MelSpectrogram.h"
#include "Postprocessor.h"
#include "TempoEstimator.h"
#include "DownbeatCleaner.h"
#include "TimeSigDetector.h"
#include "BeatInterpolator.h"
#include "BeatConsistency.h"
#include "LevelPath.h"
#include "MetricalLevel.h"
#include "PulseBridge.h"
#include "IntervalStats.h"
#include "Resampler.h"

#if REABEAT_HAS_ONNX
#include "InferenceProcessor.h"
#include "OrtRuntime.h"
#include "InferenceThreads.h"
#endif

#include "ReaperApi.h"  // REAPER API (minimal function set)

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <stdexcept>
#include <utility>

BeatDetector::BeatDetector() = default;
BeatDetector::~BeatDetector() = default;

bool BeatDetector::loadModel(const std::string& modelPath)
{
#if REABEAT_HAS_ONNX
    // Loads ONNX Runtime on the first call. Without it every ORT call would
    // go through a null pointer.
    if (!OrtRuntime::isUsable())
    {
        modelLoaded_ = false;
        return false;
    }

    try
    {
        env_ = std::make_unique<Ort::Env>(ORT_LOGGING_LEVEL_WARNING, "ReaBeat");

        Ort::SessionOptions opts;
        opts.SetIntraOpNumThreads(inferenceThreadCount());
        opts.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
        // The arena keeps its ~1.4 GB of working buffers allocated for as long
        // as the session lives, i.e. until REAPER quits. Without it they are
        // freed after every chunk (what the system allocator then caches is
        // the system's to reclaim).
        opts.DisableCpuMemArena();

#ifdef _WIN32
        // ONNX Runtime on Windows requires wide string path.
        // modelPath is UTF-8 (JUCE convention) - a byte-for-byte copy into
        // wchar_t corrupts any non-ASCII path (e.g. Cyrillic/CJK/Polish
        // Windows usernames), so convert properly.
        std::wstring widePath;
        int wlen = MultiByteToWideChar(CP_UTF8, 0, modelPath.c_str(), -1, nullptr, 0);
        if (wlen > 1)
        {
            widePath.resize(static_cast<size_t>(wlen - 1));
            MultiByteToWideChar(CP_UTF8, 0, modelPath.c_str(), -1, widePath.data(), wlen);
        }
        session_ = std::make_unique<Ort::Session>(*env_, widePath.c_str(), opts);
#else
        session_ = std::make_unique<Ort::Session>(*env_, modelPath.c_str(), opts);
#endif
        modelLoaded_ = true;
        return true;
    }
    catch (const std::exception&)
    {
        // Ort::Exception derives from std::exception; also covers bad_alloc
        // while mapping the 79 MB model on a memory-starved system.
        modelLoaded_ = false;
        return false;
    }
    catch (...)
    {
        modelLoaded_ = false;
        return false;
    }
#else
    (void)modelPath;
    return false;
#endif
}

bool BeatDetector::isReady() const
{
    return modelLoaded_;
}

namespace
{
    // Internal control flow; every one of these ends up in
    // DetectionResult::error, none leaves this file.
    struct DetectionCancelled {};
    struct DetectionError : std::runtime_error { using std::runtime_error::runtime_error; };

    // Runs a detection body and turns anything it throws into an error
    // result. The body runs on a background thread inside REAPER, where an
    // escaped exception would terminate the host.
    template <typename Body>
    DetectionResult guarded(Body&& body)
    {
        std::string error;
        try
        {
            return body();
        }
        catch (const DetectionCancelled&)
        {
            error = BeatDetector::kCancelledError;
        }
        catch (const DetectionError& e)
        {
            error = e.what();
        }
        catch (const std::bad_alloc&)
        {
            error = "Not enough memory for an item this long. Split it and detect the parts.";
        }
        catch (const std::exception& e)
        {
            error = std::string("Detection failed: ") + e.what();
        }
        catch (...)
        {
            error = "Detection failed: unknown error";
        }

        DetectionResult result;
        result.error = std::move(error);
        return result;
    }
}

namespace
{
    // First sample and end of what is read for a part of a source. A part that is not in the
    // file, or is all of it, becomes the whole file
    std::pair<int64_t, int64_t> samplesToRead(SourceRange& part, int sampleRate, int64_t numSamples)
    {
        const double length = static_cast<double>(numSamples) / sampleRate;
        part.from = std::max(0.0, part.from);
        part.to = std::min(part.to, length);
        if (part.empty() || (part.from <= 0.0 && part.to >= length - 0.001))
        {
            part = {};
            return {0, numSamples};
        }
        const auto range = BeatDetector::withContext(part, length);
        return {static_cast<int64_t>(range.from * sampleRate),
                std::min(numSamples, static_cast<int64_t>(std::ceil(range.to * sampleRate)))};
    }
}

void BeatDetector::Callbacks::throwIfCancelled() const
{
    if (shouldCancel && shouldCancel())
        throw DetectionCancelled{};
}

// --- Audio intake: level, waveform peaks, 22050 Hz signal ---

class BeatDetector::AudioIntake
{
public:
    // start: position of the first sample in the source, in seconds
    AudioIntake(int sampleRate, size_t expectedSamples, double start)
        : start_(start),
          sampleRate_(sampleRate),
          peakHop_(std::max(1, sampleRate / kPeaksPerSec)),
          resampler_(sampleRate)
    {
        audio22k_.reserve(resampler_.outputLength(expectedSamples) + 1);
        peaks_.reserve(expectedSamples / static_cast<size_t>(peakHop_) + 1);
    }

    // Takes a block of mono samples; cleans non-finite values in place
    // (one NaN would otherwise wipe out a whole 30 s inference chunk).
    void push(float* samples, size_t count, const Callbacks& callbacks)
    {
        for (size_t i = 0; i < count; ++i)
        {
            float& s = samples[i];
            if (!std::isfinite(s))
                s = 0.0f;

            const float square = s * s;
            sumSquares_ += square;
            peakSum_ += square;
            if (++peakFill_ == peakHop_)
            {
                peaks_.push_back(std::sqrt(peakSum_ / static_cast<float>(peakHop_)));
                peakSum_ = 0.0f;
                peakFill_ = 0;
            }
        }
        count_ += count;

        constexpr size_t kSlice = 1 << 20;  // cancellation granularity
        for (size_t done = 0; done < count; done += kSlice)
        {
            callbacks.throwIfCancelled();
            resampler_.push(samples + done, std::min(kSlice, count - done), audio22k_);
        }
    }

    double start() const { return start_; }
    double seconds() const { return static_cast<double>(count_) / sampleRate_; }
    double rms() const { return count_ > 0 ? std::sqrt(sumSquares_ / static_cast<double>(count_)) : 0.0; }

    // Waveform peaks of a part (source seconds), 1 = the loudest place. A click far louder
    // than the loud seconds of the piece does not make all of it small: it is cut off
    std::vector<float> takePeaks(SourceRange part)
    {
        const double perSec = static_cast<double>(sampleRate_) / peakHop_;
        const auto index = [&](double time)
        {
            const double i = std::round((time - start_) * perSec);
            return static_cast<std::ptrdiff_t>(std::clamp(i, 0.0, static_cast<double>(peaks_.size())));
        };
        if (!part.empty())
        {
            peaks_.erase(peaks_.begin() + index(part.to), peaks_.end());
            peaks_.erase(peaks_.begin(), peaks_.begin() + index(part.from));
        }
        if (!peaks_.empty())
        {
            constexpr float kMostAbove = 2.0f;  // 6 dB
            std::vector<float> seconds;         // the loudest place of each
            for (size_t i = 0; i < peaks_.size(); i += kPeaksPerSec)
                seconds.push_back(*std::max_element(peaks_.begin() + static_cast<std::ptrdiff_t>(i),
                    peaks_.begin() + static_cast<std::ptrdiff_t>(std::min(peaks_.size(), i + kPeaksPerSec))));
            std::sort(seconds.begin(), seconds.end());
            const float loud = seconds[static_cast<size_t>(static_cast<double>(seconds.size()) * 0.98)];
            const float full = loud > 0.0f ? std::min(seconds.back(), kMostAbove * loud) : seconds.back();
            if (full > 0.0f)
                for (auto& p : peaks_)
                    p = std::min(1.0f, p / full);
        }
        return std::move(peaks_);
    }

    std::vector<float> takeAudio22k()
    {
        resampler_.finish(audio22k_);
        return std::move(audio22k_);
    }

private:
    static constexpr int kPeaksPerSec = 100;

    double start_;
    int sampleRate_;
    int peakHop_;
    Resampler resampler_;
    std::vector<float> audio22k_;
    std::vector<float> peaks_;
    double sumSquares_ = 0.0;
    float peakSum_ = 0.0f;
    int peakFill_ = 0;
    size_t count_ = 0;
};

// --- After inference: logits -> beats, downbeats, tempo, meter ---

float BeatDetector::computeConfidence(const std::vector<float>& neuralBeats, size_t finalCount)
{
    if (neuralBeats.size() < 4 || finalCount == 0)
        return 0.5f;

    // Interval consistency against the LOCAL median inter-beat interval, NOT
    // against 60/tempo: the reported tempo is octave-corrected into 78-185
    // BPM, so a steady 70 BPM track would score 0%. Local, so that a piece
    // with several (steady) tempi is not mistaken for a bad detection.
    const auto intervals = intervalsOf(neuralBeats);
    size_t regular = 0;
    for (size_t i = 0; i < intervals.size(); ++i)
    {
        const float expected = localMedian(intervals, i);
        if (expected > 0.0f && std::abs(intervals[i] - expected) < 0.10f * expected)
            ++regular;
    }

    const float consistency = static_cast<float>(regular) / static_cast<float>(intervals.size());
    const float detectedShare = std::min(1.0f, static_cast<float>(neuralBeats.size())
                                             / static_cast<float>(finalCount));
    return consistency * detectedShare;
}

SourceRange BeatDetector::withContext(SourceRange part, double length)
{
    constexpr double kOneSong = 600.0;  // seconds; a file up to this length is read as a whole
    constexpr double kAround = 6.0;     // before and after the part of a longer one
    constexpr double kAtLeast = 120.0;  // in all

    if (part.empty() || length <= kOneSong)
        return {0.0, length};
    const double around = std::max(kAround, 0.5 * (kAtLeast - (part.to - part.from)));
    double from = part.from - around, to = part.to + around;
    // At one end of the file: the rest comes from the other side
    if (from < 0.0) to = std::max(to, std::min(kAtLeast, length));
    if (to > length) from = std::min(from, std::max(0.0, length - kAtLeast));
    return {std::max(0.0, from), std::min(to, length)};
}

void BeatDetector::keepPart(DetectionResult& result, const std::vector<float>& tapped,
                            SourceRange part, bool levelIsDecided)
{
    constexpr double kSameTime = 0.001;  // as in ReaperActions: a beat on the edge is audible
    constexpr size_t kEnough = 4;        // beats for a confidence of their own

    const auto inside = [&](const std::vector<float>& all)
    {
        return std::pair(std::lower_bound(all.begin(), all.end(), static_cast<float>(part.from - kSameTime)),
                         std::upper_bound(all.begin(), all.end(), static_cast<float>(part.to + kSameTime)));
    };

    auto [first, last] = inside(result.beats);
    if (first == last)
        throw DetectionError("No steady beat found in this item");

    const std::vector<float> beats(first, last);
    result.tempo = TempoEstimator::ofPart(beats, result.beats, result.tempo, levelIsDecided);
    if (beats.size() >= kEnough)
    {
        const auto [tap, tapEnd] = inside(tapped);
        result.confidence = computeConfidence({tap, tapEnd}, beats.size());
    }

    auto [down, downEnd] = inside(result.downbeats);
    if (down == downEnd && !result.downbeats.empty())
    {
        // Less than a bar: keep the nearest downbeat, the actions count from it
        if (down != result.downbeats.begin())
        {
            --down;
            first = std::lower_bound(result.beats.begin(), result.beats.end(), *down);
        }
        else
        {
            ++downEnd;
            last = std::upper_bound(result.beats.begin(), result.beats.end(), *down);
        }
    }
    result.downbeats = std::vector<float>(down, downEnd);
    result.beats = std::vector<float>(first, last);
}

void BeatDetector::analyseLogits(std::vector<float> beatLogits,
                                 const std::vector<float>& downbeatLogits,
                                 DetectionResult& result,
                                 SourceRange part)
{
    constexpr float kFps = 50.0f;

    const auto isFinite = [](float v) { return std::isfinite(v); };
    if (!std::all_of(beatLogits.begin(), beatLogits.end(), isFinite)
        || !std::all_of(downbeatLogits.begin(), downbeatLogits.end(), isFinite))
        throw DetectionError("Detection failed (internal error: invalid output)");

    const auto neural = Postprocessor(kFps).process(std::move(beatLogits), downbeatLogits);
    if (neural.beatTimes.size() < 2)
        throw DetectionError("No steady beat found in this item");

    // One pulse for the whole piece, then fill gaps in quiet sections and drop
    // isolated false positives
    const auto path = LevelPath::follow(neural.beatTimes);
    auto level = MetricalLevel::normalise(path.beats, neural.downbeatTimes, neural.beatLogits, kFps, path.settled);
    PulseBridge::apply(level, neural.beatLogits, kFps);
    // Twice: where every other beat is missing for a while, the usual gap shows
    // only after the first ones are filled. Then only gaps of whole beats count.
    // Where the tempo drifts far, twice the usual interval can be the tempo there
    const float usual = path.settled.empty() ? level.interval : path.slowest;
    auto filled = BeatInterpolator::interpolate(level.beats, neural.beatLogits, kFps, usual);
    filled = BeatInterpolator::interpolate(filled, neural.beatLogits, kFps, usual, 0.1f);
    const auto rest = LevelPath::fillRest(filled);
    result.beats = BeatConsistency::removeOutliers(rest.beats);
    for (const auto* found : {&path, &rest})
        level.sections.insert(level.sections.end(), found->sections.begin(), found->sections.end());
    std::sort(level.sections.begin(), level.sections.end(), [](const auto& a, const auto& b) { return a.from < b.from; });

    std::vector<float> downbeats;  // those on the beats that were kept
    std::set_intersection(neural.downbeatTimes.begin(), neural.downbeatTimes.end(),
                          level.beats.begin(), level.beats.end(), std::back_inserter(downbeats));

    const bool drifting = !path.settled.empty() || !rest.settled.empty();
    result.tempo = TempoEstimator::compute(result.beats, drifting);

    result.timeSigNum = 4;
    result.timeSigDenom = 4;
    result.downbeats.clear();
    if (DownbeatCleaner::showBars(downbeats, result.beats))
    {
        const auto usual = MetricalLevel::outside(level.sections, downbeats);
        result.timeSigNum = TimeSigDetector::detect(result.beats, usual.size() >= 4 ? usual : downbeats);
        downbeats = MetricalLevel::continueBars(level.sections, downbeats, result.beats, result.timeSigNum);
        result.downbeats = DownbeatCleaner::clean(downbeats, result.beats, result.tempo, result.timeSigNum, drifting);
    }
    else
    {
        // Fallback: every Nth beat from the first downbeat, if there is one
        const auto first = downbeats.empty() ? result.beats.begin()
            : std::lower_bound(result.beats.begin(), result.beats.end(), downbeats.front());
        for (auto i = static_cast<size_t>(first - result.beats.begin()); i < result.beats.size(); i += static_cast<size_t>(result.timeSigNum))
            result.downbeats.push_back(result.beats[i]);
    }

    std::vector<float> tapped;  // by the network, and kept
    std::set_intersection(neural.beatTimes.begin(), neural.beatTimes.end(),
                          level.beats.begin(), level.beats.end(), std::back_inserter(tapped));
    result.confidence = computeConfidence(tapped, result.beats.size());

    if (!part.empty())
        keepPart(result, tapped, part, drifting);
}

// --- Detection ---

DetectionResult BeatDetector::run(AudioIntake& intake, SourceRange part, const Callbacks& callbacks)
{
    DetectionResult result;

    const double start = intake.start(), end = start + intake.seconds();
    if (!part.empty() && part.from >= end)
        throw DetectionError("Failed to read audio samples");  // the file ends before the item
    result.from = static_cast<float>(part.empty() ? start : std::max(start, part.from));
    result.to = static_cast<float>(part.empty() ? end : std::min(end, part.to));
    if (intake.seconds() < 2.0)
        throw DetectionError("Audio too short (minimum 2 seconds)");
    if (intake.rms() < 0.001)
        throw DetectionError("Audio is silent");

    result.peaks = intake.takePeaks(part);

    callbacks.report("Analysing audio...", 0.1f);
    MelFrames spectrogram;
    {
        const auto audio22k = intake.takeAudio22k();
        spectrogram = MelSpectrogram().compute(audio22k, callbacks.shouldCancel);
        callbacks.throwIfCancelled();
    }  // the 22050 Hz audio is not needed any more: free it before inference
    if (spectrogram.empty())
        throw DetectionError("Detection failed (internal error: spectrogram)");

#if REABEAT_HAS_ONNX
    callbacks.report("Finding beats...", 0.2f);
    auto [beatLogits, downbeatLogits] = InferenceProcessor(*session_).process(spectrogram,
        [&](float fraction)
        {
            // Between chunks, never inside Ort::Run: ~30 s of audio granularity
            callbacks.throwIfCancelled();
            callbacks.report("Finding beats...", 0.2f + fraction * 0.6f);
        });

    callbacks.report("Working out the tempo...", 0.85f);
    analyseLogits(std::move(beatLogits), downbeatLogits, result,
                  part.empty() ? part : SourceRange{part.from - start, part.to - start});
    if (start > 0.0)
        for (auto* times : {&result.beats, &result.downbeats})
            for (float& t : *times)
                t = static_cast<float>(t + start);
    return result;
#else
    throw DetectionError("ONNX Runtime not available");
#endif
}

DetectionResult BeatDetector::detect(const std::vector<float>& audioMono,
                                     int sampleRate,
                                     std::function<void(const std::string&, float)> progressCb,
                                     std::function<bool()> shouldCancel,
                                     SourceRange part)
{
    const Callbacks callbacks{std::move(progressCb), std::move(shouldCancel)};
    const auto t0 = std::chrono::steady_clock::now();

    return guarded([&]
    {
        if (!modelLoaded_)
            throw DetectionError("Model not loaded");
        if (sampleRate < 1)
            throw DetectionError("Invalid sample rate");

        callbacks.report("Preparing audio...", 0.0f);
        const auto [first, end] = samplesToRead(part, sampleRate, static_cast<int64_t>(audioMono.size()));
        AudioIntake intake(sampleRate, static_cast<size_t>(end - first), static_cast<double>(first) / sampleRate);
        std::vector<float> block;
        constexpr int64_t kBlock = 1 << 20;
        for (int64_t done = first; done < end; done += kBlock)
        {
            block.assign(audioMono.begin() + done, audioMono.begin() + std::min(end, done + kBlock));
            intake.push(block.data(), block.size(), callbacks);
        }

        auto result = run(intake, part, callbacks);
        result.detectionTime = std::chrono::duration<float>(std::chrono::steady_clock::now() - t0).count();
        callbacks.report("Done", 1.0f);
        return result;
    });
}

DetectionResult BeatDetector::detectFile(const std::string& filePath,
                                         std::function<void(const std::string&, float)> progressCb,
                                         std::function<bool()> shouldCancel,
                                         SourceRange part)
{
    const Callbacks callbacks{std::move(progressCb), std::move(shouldCancel)};
    const auto t0 = std::chrono::steady_clock::now();

    return guarded([&]
    {
        if (!modelLoaded_)
            throw DetectionError("Model not loaded");

        std::unique_ptr<AudioIntake> intake;
        std::string warning;
        readFile(filePath, part, intake, warning, callbacks);

        auto result = run(*intake, part, callbacks);
        result.warning = std::move(warning);
        result.detectionTime = std::chrono::duration<float>(std::chrono::steady_clock::now() - t0).count();
        callbacks.report("Done", 1.0f);
        return result;
    });
}

void BeatDetector::readFile(const std::string& filePath, SourceRange& part, std::unique_ptr<AudioIntake>& intake,
                            std::string& warning, const Callbacks& callbacks)
{
    // Use REAPER API to read audio — supports ALL formats REAPER can open
    // (mp3, flac, ogg, opus, aac, wav, aiff, wma, etc.)
    if (!PCM_Source_CreateFromFile)
        throw DetectionError("REAPER API not available");

    const std::unique_ptr<PCM_source> source(PCM_Source_CreateFromFile(filePath.c_str()));
    if (!source)
        throw DetectionError("Cannot read audio file: " + filePath);

    const auto sampleRate = static_cast<int>(source->GetSampleRate());
    const int numChannels = source->GetNumChannels();
    // int64: an int would overflow past ~3.1 h at 192 kHz and report
    // "Invalid audio source" for a perfectly valid file
    const auto numSamples = static_cast<int64_t>(source->GetLength() * sampleRate);

    if (sampleRate < 1 || numChannels < 1 || numSamples < 1)
        throw DetectionError("Invalid audio source (MIDI or empty)");

    const auto [first, end] = samplesToRead(part, sampleRate, numSamples);
    intake = std::make_unique<AudioIntake>(sampleRate, static_cast<size_t>(end - first),
                                           static_cast<double>(first) / sampleRate);

    // Read, downmix and resample in short blocks. A monolithic GetSamples()
    // call would need ~7.6 GB for a 90-minute stereo file (ReaSample is
    // double, per channel); even mono float at the source rate is ~1 GB.
    constexpr int kBlockSec = 10;
    const int blockSamples = sampleRate * kBlockSec;
    std::vector<ReaSample> block(static_cast<size_t>(blockSamples) * static_cast<size_t>(numChannels));
    std::vector<float> mono(static_cast<size_t>(blockSamples));

    PCM_source_transfer_t transfer = {};
    transfer.samplerate = sampleRate;
    transfer.nch = numChannels;
    transfer.samples = block.data();

    int64_t position = first;
    while (position < end)
    {
        callbacks.throwIfCancelled();

        transfer.time_s = static_cast<double>(position) / sampleRate;
        transfer.length = static_cast<int>(std::min<int64_t>(blockSamples, end - position));
        transfer.samples_out = 0;
        source->GetSamples(&transfer);

        const int read = std::min(transfer.samples_out, transfer.length);
        if (read < 1)
            break;

        for (int i = 0; i < read; ++i)
        {
            double sum = 0.0;
            for (int ch = 0; ch < numChannels; ++ch)
                sum += block[static_cast<size_t>(i) * static_cast<size_t>(numChannels) + static_cast<size_t>(ch)];
            mono[static_cast<size_t>(i)] = static_cast<float>(sum / numChannels);
        }
        intake->push(mono.data(), static_cast<size_t>(read), callbacks);

        position += read;
        callbacks.report("Reading audio...",
                         0.1f * static_cast<float>(position - first) / static_cast<float>(end - first));
    }

    if (position == first)
        throw DetectionError("Failed to read audio samples");

    // A decoder that gives up early must not look like a complete analysis
    if (static_cast<double>(position - first) < 0.98 * static_cast<double>(end - first))
        warning = "Only the first " + std::to_string(position / sampleRate) + " s of "
                + std::to_string(end / sampleRate) + " s could be read - the file may be damaged";
}
