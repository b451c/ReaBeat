// Needs ONNX Runtime and the model (skipped by run.sh when either is missing).
#include "check.h"
#include "signal.h"
#include "BeatDetector.h"
#include "OrtRuntime.h"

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
