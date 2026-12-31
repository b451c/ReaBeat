// The network taps one pulse in one 30 s chunk and another in the next. Beats
// must come out at one metrical level; real changes of tempo must survive.
// All tests go through BeatDetector::analyseLogits, from logits to result.
#include "check.h"
#include "signal.h"
#include "BeatDetector.h"
#include "DownbeatCleaner.h"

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

    // Tap those of the given beats from `first` to `last` (indices, exclusive) that are `every`
    // apart, a downbeat on every perBar-th tap
    Track& tapBeats(const std::vector<float>& all, size_t first, size_t last, size_t every, int perBar, float height = 4.0f)
    {
        std::vector<float> taps;
        for (size_t i = first; i < last; i += every)
        {
            if (taps.size() % static_cast<size_t>(perBar) == 0)
                downbeats.push_back(all[i]);
            taps.push_back(all[i]);
        }
        beats.insert(beats.end(), taps.begin(), taps.end());
        const auto added = logitsWithPeaks(taps, kLength, height);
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

// Beats whose interval goes from `slow` to `fast` seconds between beat 40 and beat 140
std::vector<float> speedingUp(double slow, double fast)
{
    std::vector<float> beats;
    double t = 0.2;
    for (int i = 0; t < 117.0; ++i)
    {
        beats.push_back(static_cast<float>(t));
        t += slow + (fast - slow) * std::clamp((i - 40) / 100.0, 0.0, 1.0);
    }
    return beats;
}

// The same backwards: the piece slows down
std::vector<float> slowingDown(double fast, double slow)
{
    auto beats = speedingUp(slow, fast);
    std::reverse(beats.begin(), beats.end());
    for (float& beat : beats)
        beat = 117.4f - beat;
    return beats;
}

// Exactly these beats, and bars of four from the first one
void checkAll(const DetectionResult& r, const std::vector<float>& all, size_t firstDownbeat = 0)
{
    CHECK(r.beats.size() == all.size());
    for (size_t i = 0; i < std::min(r.beats.size(), all.size()); ++i)
        CHECK_NEAR(r.beats[i], all[i], 0.015);
    CHECK(r.timeSigNum == 4);
    CHECK(r.downbeats.size() == (all.size() - firstDownbeat + 3) / 4);
    for (size_t i = 0; i < r.downbeats.size() && firstDownbeat + 4 * i < all.size(); ++i)
        CHECK_NEAR(r.downbeats[i], all[firstDownbeat + 4 * i], 0.015);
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

// --- Tempo that drifts a long way ---

TEST(driftAlone, "Path: a piece that speeds up is left alone")
{
    const auto all = speedingUp(0.62, 0.33);
    checkAll(Track().tapBeats(all, 0, all.size(), 1, 4).analyse(), all);
}

TEST(driftToHalf, "Path: half time after a long accelerando is filled")
{
    // Grieg, In the Hall of the Mountain King: from 180 BPM on only beats 2 and 4 are
    // tapped, so the bars there begin on beats the network never saw
    const auto all = speedingUp(0.62, 0.33);
    const auto r = Track().tapBeats(all, 0, 170, 1, 4).tapBeats(all, 171, all.size() - 1, 2, 2).analyse();
    checkAll(r, {all.begin(), all.begin() + static_cast<long>(170 + 2 * ((all.size() - 172) / 2) + 2)});
}

TEST(driftFromHalf, "Path: half time before a long ritardando is filled")
{
    const auto all = slowingDown(0.33, 0.62);
    const size_t change = all.size() - 170 - all.size() % 2;
    const auto r = Track().tapBeats(all, 0, change, 2, 4).tapBeats(all, change, all.size(), 1, 4).analyse();
    checkAll(r, all, change % 4);
}

TEST(driftHalfAndBack, "Path: half time in the fast part, then every beat again")
{
    const auto all = speedingUp(0.62, 0.33);
    const auto r = Track().tapBeats(all, 0, 152, 1, 4).tapBeats(all, 152, 192, 2, 4).tapBeats(all, 192, all.size(), 1, 4).analyse();
    checkAll(r, all);
}

TEST(smallDriftHalf, "Path: half time in a piece that speeds up a little")
{
    // Half of the new tempo is 1.8 usual intervals: BeatInterpolator does not take it for half time
    std::vector<float> all;
    for (double t = 0.2, interval = 0.36; t < 117.0; t += interval)
    {
        all.push_back(static_cast<float>(t));
        interval = t < 60.0 ? 0.36 : std::max(0.32, 0.36 - 0.002 * (t - 60.0));
    }
    const auto r = Track().tapBeats(all, 0, 196, 1, 4).tapBeats(all, 196, all.size(), 2, 4).analyse();
    CHECK(r.beats.size() + 1 >= all.size() && r.beats.size() <= all.size());
    for (size_t i = 0; i < r.beats.size(); ++i)
        CHECK_NEAR(r.beats[i], all[i], 0.015);
}

TEST(fastIntro, "Path: a fast, unsure start does not double the whole piece")
{
    const auto r = Track().tap(0.0, 6.0, 0.26, 4, 1.0f).tap(6.1, 118.0, 0.45, 4).analyse();
    CHECK(countBetween(r.beats, 10.0, 110.0) <= 223);
}

TEST(driftBreak, "Path: a long unclear passage does not end the path")
{
    // 14 beats without any tap in the middle of the accelerando
    const auto all = speedingUp(0.62, 0.33);
    const auto r = Track().tapBeats(all, 0, 100, 1, 4).tapBeats(all, 113, 173, 1, 4).tapBeats(all, 173, all.size(), 2, 4).analyse();
    const auto from = [](const std::vector<float>& beats, float time) { return std::lower_bound(beats.begin(), beats.end(), time); };
    const float again = all[113] - 0.02f;
    CHECK(std::distance(from(r.beats, again), r.beats.end()) + 1 >= std::distance(from(all, again), all.end()));
    for (auto beat = from(r.beats, again); beat != r.beats.end(); ++beat)
        CHECK_NEAR(*beat, *(from(all, *beat - 0.02f)), 0.015);
    for (size_t i = 0; i + 1 < r.beats.size(); ++i)
        CHECK(r.beats[i + 1] - r.beats[i] > 0.3f);
}

TEST(driftDouble, "Path: of double time the beats stay that go on with the pulse")
{
    // Every half beat for a while, beginning and ending between two beats
    const auto all = speedingUp(0.62, 0.40);
    std::vector<float> doubled;
    for (size_t i = 60; i < 75; ++i)
    {
        doubled.push_back(0.5f * (all[i] + all[i + 1]));
        if (i < 74)
            doubled.push_back(all[i + 1]);
    }
    const auto r = Track().tapBeats(all, 0, 60, 1, 4).tapBeats(doubled, 0, doubled.size(), 1, 8).tapBeats(all, 76, all.size(), 1, 4).analyse();
    size_t onBeat = 0;
    for (float beat : r.beats)
        onBeat += std::any_of(all.begin(), all.end(), [&](float t) { return std::abs(t - beat) < 0.015f; }) ? 1 : 0;
    CHECK(onBeat == r.beats.size());
    CHECK(r.beats.size() == all.size());
}

// 2.1.1 folded the BPM of these pieces into 78-185 as well: 185.4 was shown as 92.7
void checkTempoOfBeats(const DetectionResult& r, double interval)
{
    CHECK_NEAR(r.tempo, 60.0 / interval, 0.03 * 60.0 / interval);
    CHECK(r.timeSigNum == 4);
}

TEST(driftTempo, "Path: the BPM is that of the beats, also above 185")
{
    const auto up = speedingUp(0.62, 0.30);
    checkTempoOfBeats(Track().tapBeats(up, 0, up.size(), 1, 4).analyse(), 0.30);
    const auto down = slowingDown(0.30, 0.62);
    checkTempoOfBeats(Track().tapBeats(down, 0, down.size(), 1, 4).analyse(), 0.30);
}

TEST(filledTempo, "Path: the BPM after half time was filled in a piece that speeds up a little")
{
    std::vector<float> all;
    for (double t = 0.2, interval = 0.37; t < 117.0; t += interval)
    {
        all.push_back(static_cast<float>(t));
        interval = t < 30.0 ? 0.37 : std::max(0.31, 0.37 - 0.002 * (t - 30.0));
    }
    const size_t change = 230;
    const auto r = Track().tapBeats(all, 0, change, 1, 4).tapBeats(all, change, all.size(), 2, 4).analyse();
    CHECK(r.beats.size() + 1 >= all.size() && r.beats.size() <= all.size());
    checkTempoOfBeats(r, 0.31);
}

TEST(driftHalfBars, "Path: half bars from the network do not become bars")
{
    // As in the whole recording of the Mountain King: a downbeat on every other beat of the
    // slow part. The usual distance of the downbeats (1.3 s) is then no bar at the usual tempo
    auto all = speedingUp(0.62, 0.33);
    all.resize(170);
    std::vector<float> marked, bars;
    for (size_t i = 0; i < all.size(); ++i)
    {
        if (i % (i >= 4 && i < 60 ? 2 : 4) == 0)
            marked.push_back(all[i]);
        if (i % 4 == 0)
            bars.push_back(all[i]);
    }
    CHECK(DownbeatCleaner::clean(marked, all, 122.0f, 4, true) == bars);
}

TEST(driftFirstBar, "Path: one wrong downbeat at the start does not shift the first bars")
{
    // The Mountain King from 0:56: the network marks beat 1 and then every other beat from
    // beat 3 on. Counted from the first one, the piece began with two bars of three
    const auto all = speedingUp(0.55, 0.33);
    std::vector<float> marked{all[1], all[3], all[4], all[5]}, bars;
    for (size_t i = 7; i < all.size(); i += i < 27 ? 2 : 4)
        marked.push_back(all[i]);
    for (size_t i = 3; i < all.size(); i += 4)
        bars.push_back(all[i]);
    CHECK(DownbeatCleaner::clean(marked, all, 150.0f, 4, true) == bars);
}

TEST(driftIrregularBar, "Path: a bar of two or five beats stays when the bars after it agree")
{
    const auto all = speedingUp(0.62, 0.33);
    for (const size_t odd : {2u, 5u})
    {
        std::vector<float> bars;
        for (size_t i = 0, k = 0; i < all.size(); i += ++k == 20 ? odd : 4)
            bars.push_back(all[i]);
        const auto found = DownbeatCleaner::clean(bars, all, 122.0f, 4, true);
        CHECK(found == bars);
    }
}
