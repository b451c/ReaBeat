// Needs ONNX Runtime and the model (skipped by run.sh when either is missing).
#include "check.h"
#include "signal.h"
#include "BeatDetector.h"
#include "OrtRuntime.h"

#include <algorithm>
#include <cstdlib>
#include <limits>

static BeatDetector& detector()
{
    // Never destroyed: a static session would outlive ONNX Runtime's own statics
    static auto* d = new BeatDetector;
    OrtRuntime::preload();  // takes the library from the folder of the test
    static const bool loaded = d->loadModel(std::getenv("REABEAT_MODEL"));
    CHECK(loaded);
    return *d;
}

// 30 s of clicks (decaying 1 kHz bursts) at 120 BPM
static std::vector<float> clicks()
{
    std::vector<float> x(44100 * 30, 0.0f);
    for (double t = 0.5; t < 29.5; t += 0.5)
        for (int i = 0; i < 4000; ++i)
            x[static_cast<size_t>(t * 44100) + static_cast<size_t>(i)] =
                static_cast<float>(0.8 * std::exp(-i / 500.0) * std::sin(2 * kPi * 1000 * i / 44100.0));
    return x;
}

TEST(clickTrack, "Detector: click track at 120 BPM")
{
    const auto r = detector().detect(clicks(), 44100);
    CHECK(r.error.empty());
    CHECK_NEAR(r.tempo, 120.0, 0.2);
    CHECK(r.beats.size() > 50);
    CHECK(r.timeSigNum == 4);
    CHECK(r.downbeats.size() >= r.beats.size() / 4 && r.downbeats.size() <= r.beats.size() / 4 + 1);
}

// v2.0.3: one NaN sample made every logit of its 30 s chunk NaN.
TEST(nanSample, "Detector: one NaN or Inf sample changes nothing")
{
    auto x = clicks();
    const auto clean = detector().detect(x, 44100);
    x[600001] = std::numeric_limits<float>::quiet_NaN();
    x[700001] = std::numeric_limits<float>::infinity();
    const auto dirty = detector().detect(x, 44100);
    CHECK(dirty.error.empty());
    CHECK(dirty.beats.size() == clean.beats.size());
}

TEST(errors, "Detector: bad input gives an error result, never an exception")
{
    CHECK(!detector().detect(clicks(), 0).error.empty());
    CHECK(!detector().detect({}, 44100).error.empty());
    CHECK(!detector().detect(std::vector<float>(44100 * 10, 0.0f), 44100).error.empty());
    CHECK(!BeatDetector().detect(clicks(), 44100).error.empty());
    const auto thrown = detector().detect(clicks(), 44100,
        [](const std::string&, float) { throw std::length_error("test"); });
    CHECK(thrown.error.find("test") != std::string::npos);
}

TEST(cancel, "Detector: cancellation is reported as such")
{
    const auto r = detector().detect(clicks(), 44100, nullptr, [] { return true; });
    CHECK(r.error == BeatDetector::kCancelledError);
}

// The item plays a part of the file: the same beats, at the same places in the file, and only
// the waveform of that part.
TEST(partOfFile, "Detector: a part of a file gives the beats of that part")
{
    const auto x = clicks();
    const auto whole = detector().detect(x, 44100);
    const auto part = detector().detect(x, 44100, nullptr, nullptr, {10.2, 18.2});
    CHECK(part.error.empty());
    CHECK_NEAR(part.from, 10.2, 1e-4);
    CHECK_NEAR(part.to, 18.2, 1e-4);
    CHECK(part.beats.size() == 16);
    CHECK_NEAR(part.beats.front(), 10.5, 0.02);
    CHECK_NEAR(part.tempo, whole.tempo, 0.01);
    CHECK_NEAR(static_cast<double>(part.peaks.size()), 800.0, 1.0);
    CHECK_NEAR(static_cast<double>(std::max_element(part.peaks.begin(), part.peaks.begin() + 40) - part.peaks.begin()), 30.0, 2.0);

    const auto all = detector().detect(x, 44100, nullptr, nullptr, {0.0, 30.0});
    CHECK(all.beats == whole.beats && all.tempo == whole.tempo && all.peaks == whole.peaks);
    CHECK(detector().detect(x, 44100, nullptr, nullptr, {40.0, 50.0}).beats == whole.beats);  // not in the file
}

// Up to 2.1.3 everything above the 98th percentile was cut off: it looked like clipping.
TEST(peaksOnTop, "Detector: the loudest places of the waveform are not flat")
{
    auto x = clicks();
    for (size_t i = 0; i < x.size(); ++i)  // louder and louder
        x[i] *= 0.3f + 0.7f * static_cast<float>(i) / static_cast<float>(x.size());
    auto top = [](const DetectionResult& r) { return std::count(r.peaks.begin(), r.peaks.end(), 1.0f); };
    CHECK(top(detector().detect(x, 44100)) == 1);

    // One click far above everything else does not make the rest small
    for (int i = 0; i < 100; ++i)
        x[44100 * 15 + static_cast<size_t>(i)] = 20.0f;
    std::vector<float> longer;  // 90 s, so that one second is a rare one
    for (int i = 0; i < 3; ++i)
        longer.insert(longer.end(), x.begin(), x.end());
    for (size_t i = 44100 * 45; i < 44100 * 45 + 100; ++i) longer[i] = longer[i + 44100 * 30] = 0.0f;
    const auto r = detector().detect(longer, 44100);
    CHECK(top(r) <= 2);
    CHECK(*std::max_element(r.peaks.begin(), r.peaks.begin() + 1400) > 0.2f);
}
