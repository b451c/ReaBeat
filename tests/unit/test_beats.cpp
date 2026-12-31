// Logits -> beats -> tempo -> downbeats. Each test names the v2.0.3
// behaviour it guards against.
#include "check.h"
#include "signal.h"
#include "BeatConsistency.h"
#include "BeatDetector.h"
#include "BeatGaps.h"
#include "BeatInterpolator.h"
#include "DownbeatCleaner.h"
#include "Postprocessor.h"
#include "TempoEstimator.h"

#include <limits>

// v2.0.3: beats were rounded to whole 20 ms frames (up to 10 ms off).
TEST(subFrame, "Postprocessor: beats land between frames")
{
    const std::vector<float> beats = {1.004f, 1.507f, 1.993f, 2.5f};
    const auto r = Postprocessor(50.0f).process(logitsWithPeaks(beats, 4.0), std::vector<float>(200, -8.0f));
    CHECK(r.beatTimes.size() == beats.size());
    for (size_t i = 0; i < std::min(beats.size(), r.beatTimes.size()); ++i)
        CHECK_NEAR(r.beatTimes[i], beats[i], 0.0005);
}

// v2.0.3: the midpoint of two equal neighbouring peaks was rounded to a whole
// frame, 10 ms off.
TEST(plateau, "Postprocessor: two equal frames give their midpoint")
{
    std::vector<float> logits(100, -8.0f);
    logits[50] = logits[51] = 3.0f;
    const auto r = Postprocessor(50.0f).process(logits, std::vector<float>(100, -8.0f));
    CHECK(r.beatTimes.size() == 1);
    if (!r.beatTimes.empty())
        CHECK_NEAR(r.beatTimes[0], 50.5 / 50.0, 0.0001);
}

// v2.0.3: one attack could give two beats 0.08 s apart.
TEST(doublePeak, "Postprocessor: of two peaks 0.08 s apart the stronger one stays")
{
    auto logits = logitsWithPeaks({1.0f, 2.0f, 3.0f, 3.16f}, 4.0, 2.0f);
    const auto stronger = logitsWithPeaks({1.08f, 1.92f}, 4.0, 3.0f);
    for (size_t i = 0; i < logits.size(); ++i)
        logits[i] = std::max(logits[i], stronger[i]);
    const auto r = Postprocessor(50.0f).process(logits, logitsWithPeaks({1.0f}, 4.0));
    const std::vector<float> expected = {1.08f, 1.92f, 3.0f, 3.16f};
    CHECK(r.beatTimes.size() == expected.size());
    for (size_t i = 0; i < std::min(expected.size(), r.beatTimes.size()); ++i)
        CHECK_NEAR(r.beatTimes[i], expected[i], 0.002);
    CHECK(r.downbeatTimes.size() == 1 && r.downbeatTimes[0] == r.beatTimes[0]);
}

TEST(downbeatsOnBeats, "Postprocessor: downbeats are exactly equal to beats")
{
    const std::vector<float> beats = {1.004f, 1.507f, 1.993f, 2.5f, 3.011f};
    const auto r = Postprocessor(50.0f).process(logitsWithPeaks(beats, 4.0), logitsWithPeaks({1.012f, 2.991f}, 4.0));
    CHECK(r.downbeatTimes.size() == 2);
    for (float d : r.downbeatTimes)
        CHECK(std::find(r.beatTimes.begin(), r.beatTimes.end(), d) != r.beatTimes.end());
}

// v2.0.3: every beat of the slower section deviates from the median of the
// whole file, so the whole section was deleted.
TEST(twoTempi, "Consistency: a section in another tempo survives")
{
    auto beats = steadyBeats(0.5, 0.40, 200);
    const auto slow = steadyBeats(beats.back() + 0.60, 0.60, 60);
    beats.insert(beats.end(), slow.begin(), slow.end());
    const auto kept = BeatConsistency::removeOutliers(beats);
    CHECK(kept.size() >= beats.size() - 1);
    CHECK(longestGap(kept) < 0.9);
}

// v2.0.3: a short passage at half or double spacing left a hole seconds long.
TEST(noHoles, "Consistency: removing beats never opens a hole")
{
    auto beats = steadyBeats(0.5, 0.80, 40);
    const auto fast = steadyBeats(beats.back() + 0.40, 0.40, 6);
    const auto after = steadyBeats(fast.back() + 0.80, 0.80, 40);
    beats.insert(beats.end(), fast.begin(), fast.end());
    beats.insert(beats.end(), after.begin(), after.end());
    CHECK(longestGap(BeatConsistency::removeOutliers(beats)) <= 0.80 * 1.25 + 0.001);
}

TEST(falsePositive, "Consistency: an extra beat between two beats is removed")
{
    auto beats = steadyBeats(0.5, 0.5, 40);
    beats.insert(beats.begin() + 20, beats[19] + 0.22f);
    CHECK(BeatConsistency::removeOutliers(beats).size() == 40);
}

TEST(extraAtEnd, "Consistency: a tap right after the last beat is removed")
{
    auto beats = steadyBeats(0.5, 0.375, 40);
    beats.push_back(beats.back() + 0.14f);
    CHECK(BeatConsistency::removeOutliers(beats).size() == 40);
    beats.back() = beats[39] + 0.28f;  // early, but it can be a beat
    CHECK(BeatConsistency::removeOutliers(beats).size() == 41);
}

TEST(duplicates, "Consistency: identical beat times do not break it")
{
    const auto kept = BeatConsistency::removeOutliers(std::vector<float>(10, 1.0f));
    CHECK(!kept.empty());
}

// v2.0.3: gaps were measured against the median of the whole file, so a
// slower section was filled with beats that were never played.
TEST(slowSection, "Interpolator: a slower section is not filled")
{
    auto beats = steadyBeats(0.5, 0.40, 100);
    const auto slow = steadyBeats(beats.back() + 0.60, 0.60, 40);
    beats.insert(beats.end(), slow.begin(), slow.end());
    CHECK(BeatInterpolator::interpolate(beats).size() <= beats.size() + 8);
}

TEST(missedBeats, "Interpolator: missing beats are filled evenly")
{
    auto beats = steadyBeats(0.5, 0.5, 40);
    beats.erase(beats.begin() + 20, beats.begin() + 23);
    const auto filled = BeatInterpolator::interpolate(beats);
    CHECK(filled.size() == 40);
    CHECK_NEAR(longestGap(filled), 0.5, 0.001);
}

// v2.0.3: the tolerance was 20% of the whole gap. In a gap of 8 beats a weak
// peak 1.5 beats away from its slot was accepted as a hint.
TEST(hintTolerance, "Interpolator: hints far from their slot are rejected")
{
    auto beats = steadyBeats(1.0, 0.5, 30);
    beats.erase(beats.begin() + 11, beats.begin() + 18);  // 8-beat gap, 7 missing
    std::vector<float> logits(1000, -8.0f);
    for (int j = 1; j <= 7; ++j)  // every hint 40% of a beat late
        logits[static_cast<size_t>(std::lround((beats[10] + 0.5 * j + 0.2) * 50.0))] = -1.0f;
    const auto filled = BeatInterpolator::interpolate(beats, logits, 50.0f);
    CHECK(filled.size() == 30);
    CHECK_NEAR(longestGap(filled), 0.5, 0.05);
}

// v2.0.3: float sums lost 0.01-0.04 BPM on a 90 minute file, i.e. more than
// a second of drift at the end of a constant tempo map.
TEST(longFile, "Tempo: exact on a 90 minute file")
{
    for (double bpm : {90.0, 120.3, 128.0, 174.0})
    {
        const auto beats = steadyBeats(0.7, 60.0 / bpm, static_cast<int>(90 * bpm));
        const double found = TempoEstimator::compute(beats);
        CHECK_NEAR(5400.0 * (bpm / found - 1.0), 0.0, 0.01);  // seconds of drift at the end
    }
}

TEST(phaseJump, "Tempo: a break that comes back off the grid does not bend it")
{
    auto beats = steadyBeats(0.5, 0.5, 200);
    const auto rest = steadyBeats(beats.back() + 2.23, 0.5, 200);
    beats.insert(beats.end(), rest.begin(), rest.end());
    CHECK_NEAR(TempoEstimator::compute(beats), 120.0, 0.005);
}

TEST(jitteredTempo, "Tempo: zero-mean jitter averages out")
{
    auto beats = steadyBeats(0.5, 60.0 / 97.0, 400);
    for (size_t i = 0; i < beats.size(); ++i)
        beats[i] += 0.012f * static_cast<float>(std::sin(2.39996 * static_cast<double>(i)));
    CHECK_NEAR(TempoEstimator::compute(beats), 97.0, 0.01);
}

// v2.0.3: gap filling produced downbeats that sat between two beats.
TEST(filledDownbeats, "Downbeats: every one sits on a beat, gaps are filled")
{
    auto beats = steadyBeats(0.5, 0.5, 80);
    for (size_t i = 0; i < beats.size(); ++i)
        beats[i] += 0.03f * std::sin(0.3f * static_cast<float>(i));  // human timing
    std::vector<float> downbeats;
    for (size_t i = 0; i < beats.size(); i += 4)
        if (i < 24 || i > 40)
            downbeats.push_back(beats[i]);
    const auto cleaned = DownbeatCleaner::clean(downbeats, beats, 120.0f, 4);
    CHECK(cleaned.size() == 20);
    for (float d : cleaned)
        CHECK(std::find(beats.begin(), beats.end(), d) != beats.end());
}

// v2.0.3: the first neural downbeat was trusted unconditionally; it anchors
// the tempo map and the alignment of items.
TEST(wrongFirst, "Downbeats: a wrong first one yields to the bar phase that follows")
{
    const auto beats = steadyBeats(0.5, 0.5, 64);
    std::vector<float> downbeats = {beats[2]};
    for (size_t i = 5; i < beats.size(); i += 4)
        downbeats.push_back(beats[i]);
    const auto cleaned = DownbeatCleaner::clean(downbeats, beats, 120.0f, 4);
    CHECK(!cleaned.empty());
    for (float d : cleaned)
        CHECK_NEAR(std::fmod((d - beats[1]) / 0.5 + 0.001, 4.0), 0.0, 0.01);
}

static DetectionResult analyse(const std::vector<float>& beats, double seconds)
{
    std::vector<float> downbeats;
    for (size_t i = 0; i < beats.size(); i += 4)
        downbeats.push_back(beats[i]);
    DetectionResult result;
    BeatDetector::analyseLogits(logitsWithPeaks(beats, seconds), logitsWithPeaks(downbeats, seconds), result);
    return result;
}

// A bare metronome: the network calls (nearly) every beat a downbeat. Was one
// bar per beat, shown as 4/4.
TEST(everyBeatDown, "Analysis: a downbeat on every beat is no bar line")
{
    const auto beats = steadyBeats(0.5, 0.5, 61);
    auto run = [&](const std::vector<float>& downbeats)
    {
        DetectionResult r;
        BeatDetector::analyseLogits(logitsWithPeaks(beats, 32.0), logitsWithPeaks(downbeats, 32.0), r);
        return r;
    };
    auto some = beats;                   // the first beat and one in the middle not marked
    some.erase(some.begin() + 30);
    some.erase(some.begin());
    const auto all = run(beats), most = run(some);
    CHECK(all.timeSigNum == 4 && most.timeSigNum == 4);
    CHECK(all.downbeats.size() == 16);
    CHECK(most.downbeats.size() == 15);
    for (size_t i = 0; i < all.downbeats.size(); ++i)
        CHECK_NEAR(all.downbeats[i], beats[4 * i], 0.001);
    for (size_t i = 0; i < most.downbeats.size(); ++i)
        CHECK_NEAR(most.downbeats[i], beats[4 * i + 1], 0.001);
}

// The other side: extra downbeats here and there leave the bars alone
TEST(someExtraDown, "Analysis: bars survive extra downbeats")
{
    const auto beats = steadyBeats(0.5, 0.5, 60);
    std::vector<float> downbeats;
    for (size_t i = 0; i < beats.size(); ++i)
        if (i % 4 == 0 || (i % 4 == 1 && i < 16))
            downbeats.push_back(beats[i]);
    DetectionResult r;
    BeatDetector::analyseLogits(logitsWithPeaks(beats, 32.0), logitsWithPeaks(downbeats, 32.0), r);
    CHECK(r.timeSigNum == 4);
    CHECK(r.downbeats.size() == 15);
}

// A slower section where every other beat is missing for a while: its own tempo is
// no multiple of the song's, so only the filled gaps around show what is missing.
TEST(missingInSlowPart, "Analysis: every other beat missing in a slower section is filled")
{
    auto beats = steadyBeats(0.5, 0.375, 120);
    std::vector<float> heard = beats;
    // Beats from one heard beat to the next
    for (int steps : {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 1, 2, 2, 2, 1, 2, 2, 1, 2, 2, 2, 1, 2, 2,
                      1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1})
    {
        for (int k = 0; k < steps; ++k)
            beats.push_back(beats.back() + 0.475f);
        heard.push_back(beats.back());
    }
    DetectionResult r;
    BeatDetector::analyseLogits(logitsWithPeaks(heard, 80.0),
                                std::vector<float>(static_cast<size_t>(80 * 50), -8.0f), r);
    CHECK(r.beats.size() == beats.size());
    CHECK(longestGap(r.beats) < 0.6);
}

// A passage read with one beat too many bends a line through all beats. The rest of
// the piece is on one grid, and that is its tempo.
TEST(tempoOfTheGrid, "Tempo: one wrong passage does not bend the tempo of the grid")
{
    const double interval = 60.0 / 123.0;
    auto beats = steadyBeats(0.5, interval, 160);
    const double from = 0.5 + 159 * interval;
    for (int i = 1; i <= 41; ++i)       // 41 beats in the time of 40
        beats.push_back(static_cast<float>(from + i * interval * 40 / 41));
    for (int i = 1; i <= 120; ++i)
        beats.push_back(static_cast<float>(from + (40 + i) * interval));
    CHECK_NEAR(TempoEstimator::compute(beats), 123.0, 0.05);
}

// Two tempos of equal weight: neither has a clear majority, nothing is preferred
TEST(tempoOfTwoHalves, "Tempo: without a common grid the fit stands")
{
    auto beats = steadyBeats(0.5, 0.5, 100);
    for (int i = 0; i < 100; ++i)
        beats.push_back(beats.back() + 0.504f);
    const float bpm = TempoEstimator::compute(beats);
    CHECK(bpm > 119.1f && bpm < 119.9f);
}

TEST(wholeChain, "Analysis: steady track end to end")
{
    const auto beats = steadyBeats(0.507, 60.0 / 123.0, 120);
    const auto r = analyse(beats, 62.0);
    CHECK(r.beats.size() == beats.size());
    for (size_t i = 0; i < std::min(beats.size(), r.beats.size()); ++i)
        CHECK_NEAR(r.beats[i], beats[i], 0.001);
    CHECK_NEAR(r.tempo, 123.0, 0.01);
    CHECK(r.timeSigNum == 4);
    CHECK(r.downbeats.size() == 30);
    CHECK_NEAR(r.confidence, 1.0, 0.001);
}

// v2.0.3: confidence was computed after gap filling, so a minute of silence
// filled with invented beats still scored 99%.
TEST(honestConfidence, "Analysis: interpolated beats lower the confidence")
{
    auto beats = steadyBeats(0.5, 0.5, 60);
    const auto rest = steadyBeats(60.5, 0.5, 60);  // 30 s without any beat
    beats.insert(beats.end(), rest.begin(), rest.end());
    CHECK_NEAR(analyse(beats, 92.0).confidence, 120.0 / 180.0, 0.02);
}

TEST(badLogits, "Analysis: NaN logits and too few beats raise an error")
{
    auto expectError = [](std::vector<float> logits)
    {
        DetectionResult r;
        const std::vector<float> none(logits.size(), -8.0f);
        try { BeatDetector::analyseLogits(std::move(logits), none, r); }
        catch (const std::exception&) { return true; }
        return false;
    };
    std::vector<float> logits(500, -8.0f);
    CHECK(expectError(logits));
    logits[7] = std::numeric_limits<float>::quiet_NaN();
    CHECK(expectError(logits));
}

// --- Red places in the waveform ---

// 2.1.1 compared every interval with the median of the piece: a piece that speeds up got
// 50 "gaps" in its slow part, where no beat was missing
TEST(gapsInDrift, "Gaps: none in a piece that speeds up or slows down")
{
    std::vector<float> up{0.5f};
    for (int i = 0; i < 260; ++i)
        up.push_back(up.back() + 0.62f - 0.29f * std::clamp((i - 40) / 100.0f, 0.0f, 1.0f));
    CHECK(findBeatGaps(up).empty());
    std::vector<float> down;
    for (auto t = up.rbegin(); t != up.rend(); ++t)
        down.push_back(up.back() + 0.5f - *t);
    CHECK(findBeatGaps(down).empty());

    // A beat that is missing in the slow part is one
    up.erase(up.begin() + 20);
    const auto found = findBeatGaps(up);
    CHECK(found.size() == 1 && found[0].endBeat == 20);
    if (!found.empty())
        CHECK_NEAR(found[0].usual, 0.62, 0.001);
}

TEST(gapsInSteady, "Gaps: missing beats in a steady piece, one or many in a row")
{
    auto beats = steadyBeats(0.5, 0.5, 120);
    CHECK(findBeatGaps(beats).empty());
    for (int i = 0; i < 20; ++i)  // every other beat of forty
        beats.erase(beats.begin() + 41 + i);
    CHECK(findBeatGaps(beats).size() == 20);
    beats.erase(beats.begin(), beats.begin() + 41);  // the piece begins with them
    CHECK(findBeatGaps(beats).size() == 19);
    CHECK(findBeatGaps({}).empty() && findBeatGaps({1.0f, 1.5f}).empty());
}

TEST(gapsInSection, "Gaps: none in a slower section")
{
    auto beats = steadyBeats(0.5, 0.45, 80);
    for (int i = 0; i < 30; ++i)
        beats.push_back(beats.back() + 0.63f);
    CHECK(findBeatGaps(beats).empty());
}
