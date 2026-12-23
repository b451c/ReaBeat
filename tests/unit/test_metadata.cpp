// Manual time signature and file name hints.
#include "check.h"
#include "signal.h"
#include "FilenameParser.h"
#include "MeterOverride.h"

static std::vector<float> every(const std::vector<float>& beats, size_t first, size_t step)
{
    std::vector<float> out;
    for (size_t i = first; i < beats.size(); i += step)
        out.push_back(beats[i]);
    return out;
}

// v2.0.3: picking the meter that was detected anyway replaced the detected
// downbeats with a plain count.
TEST(sameMeter, "Meter: choosing the detected meter restores its downbeats")
{
    const auto beats = steadyBeats(0.5, 0.5, 40);
    const std::vector<float> detected = {beats[1], beats[5], beats[9], beats[14], beats[18]};
    CHECK(MeterOverride::downbeats(beats, detected, {4, 4}, {4, 4}) == detected);
}

// v2.0.3: one extra beat shifted every later bar.
TEST(reanchor, "Meter: an extra beat does not shift the bars after it")
{
    const auto beats = steadyBeats(0.5, 0.5, 80);
    auto detected = every(beats, 0, 4);
    detected.resize(10);                          // bars 1-10 regular (beats 0..36)
    const auto rest = every(beats, 41, 4);        // one extra beat, then regular again
    detected.insert(detected.end(), rest.begin(), rest.end());

    const auto twoFour = MeterOverride::downbeats(beats, detected, {4, 4}, {2, 4});
    for (float d : detected)
        CHECK(std::find(twoFour.begin(), twoFour.end(), d) != twoFour.end());
}

TEST(waltz, "Meter: 4/4 detected, 3/4 chosen counts from the first downbeat")
{
    const auto beats = steadyBeats(0.5, 0.5, 40);
    CHECK(MeterOverride::downbeats(beats, every(beats, 1, 4), {4, 4}, {3, 4}) == every(beats, 1, 3));
}

TEST(compound, "Meter: compound bars count dotted quarters")
{
    const auto beats = steadyBeats(0.5, 0.5, 48);
    const auto detected = every(beats, 0, 4);
    CHECK(MeterOverride::downbeats(beats, detected, {4, 4}, {6, 8}) == every(beats, 0, 2));
    CHECK(MeterOverride::downbeats(beats, detected, {4, 4}, {9, 8}) == every(beats, 0, 3));
    CHECK(MeterOverride::downbeats(beats, detected, {4, 4}, {12, 8}) == every(beats, 0, 4));
}

TEST(emptyMeter, "Meter: no beats, no downbeats")
{
    CHECK(MeterOverride::downbeats({}, {}, {4, 4}, {3, 4}).empty());
    CHECK(MeterOverride::downbeats({1.0f, 2.0f, 3.0f, 4.0f}, {}, {4, 4}, {3, 4}).size() == 2);
}

// v2.0.3: "128.5 bpm" was read as 5 BPM or not at all.
TEST(decimalBpm, "File name: decimal BPM")
{
    CHECK_NEAR(FilenameParser::parse("Loop 128.5 bpm.wav").bpm, 128.5, 0.001);
    CHECK_NEAR(FilenameParser::parse("loop_92.75bpm.wav").bpm, 92.75, 0.001);
    CHECK_NEAR(FilenameParser::parse("BPM 174.25 drums.wav").bpm, 174.25, 0.001);
}

TEST(wholeBpm, "File name: whole BPM and names without one")
{
    CHECK_NEAR(FilenameParser::parse("groove_120bpm.wav").bpm, 120.0, 0.001);
    CHECK_NEAR(FilenameParser::parse("BPM95 funk.wav").bpm, 95.0, 0.001);
    CHECK_NEAR(FilenameParser::parse("01 - Intro.wav").bpm, 0.0, 0.001);
}
