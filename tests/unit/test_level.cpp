// The network taps one pulse in one 30 s chunk and another in the next. Beats
// must come out at one metrical level; real changes of tempo must survive.
// All tests go through BeatDetector::analyseLogits, from logits to result.
#include "check.h"
#include "signal.h"
#include "BeatDetector.h"

namespace
{
constexpr double kSeam = 29.76;  // chunk k takes over at k * kSeam seconds
constexpr double kLength = 119.0;

struct Track
{
    std::vector<float> beats, downbeats;
    std::vector<float> beatLogits = logitsWithPeaks({}, kLength);

    // Tap from `start` up to `end` (exclusive), a downbeat on every perBar-th tap.
    // height: how sure the network is of these beats
    Track& tap(double start, double end, double interval, int perBar, float height = 4.0f)
    {
        const size_t old = beats.size();
        for (int i = 0; start + i * interval < end - 0.01; ++i)
        {
            beats.push_back(static_cast<float>(start + i * interval));
            if (i % perBar == 0)
                downbeats.push_back(beats.back());
        }
        const auto added = logitsWithPeaks({beats.begin() + static_cast<long>(old), beats.end()}, kLength, height);
        for (size_t i = 0; i < beatLogits.size(); ++i)
            beatLogits[i] = std::max(beatLogits[i], added[i]);
        return *this;
    }

    DetectionResult analyse() const
    {
        DetectionResult result;
        BeatDetector::analyseLogits(beatLogits, logitsWithPeaks(downbeats, kLength), result);
        return result;
    }
};

// Every beat and downbeat on the grid start + k * interval, none missing
void checkSteady(const DetectionResult& r, double start, double end, double interval, int perBar)
{
    CHECK(static_cast<int>(r.beats.size()) == static_cast<int>(std::ceil((end - 0.01 - start) / interval)));
    for (size_t i = 0; i < r.beats.size(); ++i)
        CHECK_NEAR(r.beats[i], start + static_cast<double>(i) * interval, 0.011);
    CHECK(r.timeSigNum == perBar);
    for (size_t i = 0; i < r.downbeats.size(); ++i)
        CHECK_NEAR(r.downbeats[i], start + static_cast<double>(i) * interval * perBar, 0.011);
}

int countBetween(const std::vector<float>& times, double from, double to)
{
    return static_cast<int>(std::count_if(times.begin(), times.end(), [=](float t) { return t > from && t < to; }));
}
} // namespace

TEST(doubleChunk, "Level: a chunk in double time comes back to the pulse")
{
    // 0.6 s beats, bars of 2.4 s; eighths with bars of 1.2 s from 31.2 to 60.0
    const auto r = Track().tap(0.0, 31.2, 0.6, 4).tap(31.2, 60.0, 0.3, 4).tap(60.0, 118.0, 0.6, 4).analyse();
    checkSteady(r, 0.0, 118.0, 0.6, 4);
    CHECK_NEAR(r.tempo, 100.0, 0.01);
}

TEST(doubleOffbeat, "Level: double time that begins on an offbeat keeps the other phase")
{
    // The chunk starts between two beats, so its 2nd, 4th... beat is the pulse
    const auto r = Track().tap(0.0, 28.9, 0.6, 4).tap(29.1, 59.3, 0.3, 4).tap(60.0 - 0.6, 118.0, 0.6, 4).analyse();
    CHECK(r.beats.size() == 197);
    for (size_t i = 0; i < r.beats.size(); ++i)
        CHECK_NEAR(r.beats[i], static_cast<double>(i) * 0.6, 0.011);
}

TEST(doubleStart, "Level: double time at the start of the piece")
{
    const auto r = Track().tap(0.3, 28.8, 0.3, 4).tap(28.8, 118.0, 0.6, 4).analyse();
    CHECK(countBetween(r.beats, 0.0, 28.7) == 47);
    for (float beat : r.beats)
        CHECK_NEAR(std::abs(std::remainder(static_cast<double>(beat), 0.6)), 0.0, 0.011);
    CHECK_NEAR(r.downbeats.front(), 2.4, 0.011);
    for (float d : r.downbeats)  // counted back from 28.8
        CHECK_NEAR(std::abs(std::remainder(d - 28.8, 2.4)), 0.0, 0.011);
}

TEST(doubleEnd, "Level: double time up to the end of the piece")
{
    const auto r = Track().tap(0.0, 88.8, 0.6, 4).tap(88.8, 118.0, 0.3, 4).analyse();
    checkSteady(r, 0.0, 118.0, 0.6, 4);
}

TEST(quadruple, "Level: a chunk at four times the pulse")
{
    const auto r = Track().tap(0.0, 28.8, 0.18, 4).tap(28.8, 118.0, 0.72, 4).analyse();
    checkSteady(r, 0.0, 118.0, 0.72, 4);
}

TEST(halfBeatShift, "Level: when the pulse moves by half a beat, only the seam is uneven")
{
    // 13 eighths between beats: the beats before and after are half a beat apart
    const auto r = Track().tap(0.0, 60.0, 0.6, 4).tap(60.0, 63.9, 0.3, 4).tap(63.9, 118.0, 0.6, 4).analyse();
    CHECK(countBetween(r.beats, 59.9, 64.0) <= 9);
    int uneven = 0;
    for (size_t i = 1; i < r.beats.size(); ++i)
        uneven += std::abs(r.beats[i] - r.beats[i - 1] - 0.6) > 0.03 ? 1 : 0;
    CHECK(uneven <= 2);
}

TEST(halfTime, "Level: a chunk in half time is filled")
{
    const auto r = Track().tap(0.0, 28.8, 0.6, 4).tap(28.8, 60.0, 1.2, 2).tap(60.0, 118.0, 0.6, 4).analyse();
    checkSteady(r, 0.0, 118.0, 0.6, 4);
}

TEST(tripletChunk, "Level: 6 taps instead of 4 in bars of the same length")
{
    // Bars of 2 s throughout; the second chunk taps triplets
    const auto r = Track().tap(0.0, 30.0, 0.5, 4).tap(30.0, 60.0, 1.0 / 3.0, 6).tap(60.0, 118.0, 0.5, 4).analyse();
    checkSteady(r, 0.0, 118.0, 0.5, 4);
}

TEST(tripletEnds, "Level: triplets at the start and at the end of the piece")
{
    // They neither begin nor end on a beat that both levels share
    const auto r = Track().tap(0.0, 28.0, 1.0 / 3.0, 6).tap(28.0, 90.0, 0.5, 4).tap(90.0, 117.5, 1.0 / 3.0, 6).analyse();
    CHECK_NEAR(r.beats.back(), 117.0, 0.011);
    for (float beat : r.beats)
        CHECK_NEAR(std::abs(std::remainder(static_cast<double>(beat), 0.5)), 0.0, 0.011);
    for (float d : r.downbeats)
        CHECK_NEAR(std::abs(std::remainder(static_cast<double>(d), 2.0)), 0.0, 0.011);
}

TEST(dottedChunk, "Level: 4 taps instead of 6 in bars of the same length")
{
    const auto r = Track().tap(0.0, 28.8, 0.4, 6).tap(28.8, 60.0, 0.6, 4).tap(60.0, 118.0, 0.4, 6).analyse();
    checkSteady(r, 0.0, 118.0, 0.4, 6);
}

TEST(strongSide, "Level: of two eighths the one the network is sure of is the beat")
{
    // Before and after the chunk the beats are on the other side
    const auto r = Track().tap(0.0, 30.0, 0.6, 4).tap(30.3, 59.9, 0.6, 4, 9.0f).tap(30.0, 59.9, 0.6, 99, 1.0f)
                       .tap(60.0, 118.0, 0.6, 4).analyse();
    CHECK(countBetween(r.beats, 32.0, 58.0) >= 42);
    for (float beat : r.beats)
        if (beat > 32.0f && beat < 58.0f)
            CHECK_NEAR(std::abs(std::remainder(beat - 0.3, 0.6)), 0.0, 0.011);
}

TEST(extraBeats, "Level: extra beats around an unbroken pulse are dropped")
{
    // The end of a song: a second attack 0.14 s after every beat
    const auto r = Track().tap(0.0, 118.0, 0.68, 4).tap(110.3, 117.0, 0.68, 99, 1.0f).analyse();
    checkSteady(r, 0.0, 118.0, 0.68, 4);
}

TEST(weakTaps, "Level: weak taps between beats the network is sure of")
{
    // Every 3rd beat is clear, one weak tap wanders between them
    auto track = Track().tap(0.0, 59.4, 0.3, 6).tap(59.4, 90.0, 0.9, 2, 5.0f).tap(90.0, 118.0, 0.3, 6);
    for (int i = 0; i < 33; i += 2)
        track.tap(59.4 + i * 0.9 + (i % 4 == 0 ? 0.39 : 0.51), 59.4 + i * 0.9 + 0.6, 0.9, 99, 1.0f);
    checkSteady(track.analyse(), 0.0, 118.0, 0.3, 6);
}

TEST(offbeatBreak, "Bridge: a short break tapped on the offbeat gets the pulse around it")
{
    const auto r = Track().tap(0.0, 48.0, 0.6, 4, 8.0f).tap(48.3, 54.5, 0.6, 4, 3.0f).tap(55.2, 118.0, 0.6, 4, 8.0f).analyse();
    checkSteady(r, 0.0, 118.0, 0.6, 4);
}

TEST(confusedFill, "Bridge: irregular beats in a fill")
{
    auto track = Track().tap(0.0, 48.3, 0.6, 4, 6.0f).tap(52.8, 118.0, 0.6, 4, 6.0f);
    for (double t : {48.42, 48.83, 49.2, 49.66, 49.9, 50.4, 50.62, 51.15, 51.6, 51.87, 52.42})
        track.tap(t, t + 0.1, 0.6, 99, 1.0f);
    const auto r = track.analyse();
    CHECK(r.beats.size() == 197);
    for (float beat : r.beats)
        CHECK_NEAR(std::abs(std::remainder(static_cast<double>(beat), 0.6)), 0.0, 0.1);
}

// Everything below must stay as it was played

TEST(halfBars, "Bridge: two added half beats survive when the network is sure")
{
    const auto r = Track().tap(0.0, 48.0, 0.6, 4, 8.0f).tap(48.3, 54.5, 0.6, 4, 8.0f).tap(55.2, 118.0, 0.6, 4, 8.0f).analyse();
    CHECK(countBetween(r.beats, 48.2, 54.5) >= 10);
    for (float beat : r.beats)
        if (beat > 48.2f && beat < 54.0f)
            CHECK_NEAR(std::abs(std::remainder(beat - 0.3, 0.6)), 0.0, 0.011);
}

TEST(slowBreak, "Bridge: a quiet passage with a tempo of its own survives")
{
    const auto r = Track().tap(0.0, 48.3, 0.6, 4, 8.0f).tap(48.8, 55.5, 0.8, 4, 2.0f).tap(56.4, 118.0, 0.6, 4, 8.0f).analyse();
    CHECK(countBetween(r.beats, 48.7, 55.5) == 9);
}

TEST(tripletElsewhere, "Level: 3 against 2 away from the seams is left alone")
{
    const auto r = Track().tap(0.0, 40.0, 0.5, 4).tap(40.0, 52.0, 1.0 / 3.0, 6).tap(52.0, 118.0, 0.5, 4).analyse();
    CHECK(countBetween(r.beats, 39.9, 51.9) == 36);
}

TEST(tempoAtSeam, "Level: a change to 3/2 of the tempo survives on a seam")
{
    // The worst case: exactly at the seam, on a downbeat, pulse unbroken. Only
    // the bars tell: 4 beats before and after, so they are shorter now.
    const auto r = Track().tap(0.0, 60.0, 0.5, 4).tap(60.0, 118.0, 1.0 / 3.0, 4).analyse();
    CHECK(countBetween(r.beats, 59.9, 118.0) == 174);
}

TEST(tempoElsewhere, "Level: other tempo changes survive anywhere")
{
    for (double ratio : {0.7, 0.75, 1.3, 1.5})
        for (double cut : {2 * kSeam, 45.0})
        {
            const double interval = 0.6 / ratio, start = cut + 0.37;
            const auto r = Track().tap(0.0, cut, 0.6, 4).tap(start, 118.0, interval, 4).analyse();
            CHECK(std::abs(countBetween(r.beats, start - 0.01, 118.0) - std::ceil((118.0 - 0.01 - start) / interval)) <= 1);
        }
}
