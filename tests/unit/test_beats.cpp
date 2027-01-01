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

// --- An item that plays a part of its file ---

// What a part of a piece gives. The beats have the time of the whole piece.
static DetectionResult partOf(const std::vector<float>& beats, double seconds, SourceRange part, int perBar = 4)
{
    std::vector<float> downbeats;
    for (size_t i = 0; i < beats.size(); i += static_cast<size_t>(perBar))
        downbeats.push_back(beats[i]);
    DetectionResult r;
    BeatDetector::analyseLogits(logitsWithPeaks(beats, seconds), logitsWithPeaks(downbeats, seconds), r, part);
    return r;
}

TEST(partContext, "Part: a song is read as a whole, of a long recording only what is around the part")
{
    auto reads = [](SourceRange part, double length, double from, double to)
    {
        const auto r = BeatDetector::withContext(part, length);
        CHECK_NEAR(r.from, from, 1e-9);
        CHECK_NEAR(r.to, to, 1e-9);
    };
    reads({}, 5400, 0, 5400);
    reads({10, 20}, 300, 0, 300);
    reads({1000, 1240}, 5400, 994, 1246);
    reads({1000, 1004}, 5400, 942, 1062);
    reads({2, 10}, 5400, 0, 120);           // at the ends the rest comes from the other side
    reads({5395, 5400}, 5400, 5280, 5400);
    reads({3, 5398}, 5400, 0, 5400);
}

// Up to 2.1.3 an item that was cut without Glue got the BPM of the whole file.
TEST(partTempo, "Part: the BPM is that of the part, not of the whole piece")
{
    auto beats = steadyBeats(0.5, 0.6, 100);                      // 100 BPM up to 60 s
    for (float b : steadyBeats(60.5, 60.0 / 130.0, 130))          // then 130 BPM
        beats.push_back(b);
    const SourceRange slow{20.1, 44.1}, fast{70.1, 94.1};
    const auto first = partOf(beats, 121.0, slow), second = partOf(beats, 121.0, fast);
    CHECK_NEAR(first.tempo, 100.0, 0.1);
    CHECK_NEAR(second.tempo, 130.0, 0.1);
    CHECK(first.beats.size() == 40 && second.beats.size() == 52);
    CHECK(first.beats.front() >= slow.from && first.beats.back() <= slow.to);
    CHECK(second.beats.front() >= fast.from && second.beats.back() <= fast.to);
    CHECK(first.confidence > 0.95 && second.confidence > 0.95);
}

// Four beats alone give a BPM that is off by up to one; the song around them does not.
TEST(partExact, "Part: a bar cut out of a steady song keeps the exact BPM of the song")
{
    std::vector<float> beats;
    for (int i = 0; i < 120; ++i)  // 6 ms early and late in turns, as the network places them
        beats.push_back(static_cast<float>(0.5 + i * 60.0 / 123.4 + (i % 4 < 2 ? 0.006 : -0.006)));
    const auto r = partOf(beats, 60.0, {beats[40] - 0.002, beats[44] - 0.05});
    CHECK(r.beats.size() == 4);
    CHECK(r.downbeats.size() == 1);
    CHECK_NEAR(r.tempo, 123.4, 0.1);
}

// Seen in 53 songs: a few beats read wrongly in a steady song are no other tempo.
TEST(partMisread, "Part: a passage read wrongly keeps the BPM of a steady song")
{
    auto beats = steadyBeats(0.5, 0.4, 400);                       // 150 BPM
    beats.erase(beats.begin() + 100, beats.begin() + 110);
    for (int i = 0; i < 8; ++i)                                    // 8 beats where 10 are
        beats.insert(beats.begin() + 100 + i, static_cast<float>(40.5 + i * 0.5));
    const std::vector<float> passage(beats.begin() + 100, beats.begin() + 108);
    CHECK_NEAR(TempoEstimator::ofPart(passage, beats, 150.0f), 150.0, 0.001);
}

// 2.1.4 kept 118.6 for a part of an accelerando that has 117.7: too little to be another tempo.
TEST(partBreathes, "Part: in a piece without one tempo a small difference counts too")
{
    std::vector<float> beats;
    double t = 0.4;
    for (int i = 0; i < 48; ++i)                                   // 112 BPM at first, 124 at the end
    {
        beats.push_back(static_cast<float>(t));
        t += 60.0 / (112.0 + 12.0 * i / 47.0);
    }
    const float all = TempoEstimator::compute(beats);
    for (const auto& [from, to] : {std::pair(3, 36), std::pair(10, 44)})
    {
        const std::vector<float> part(beats.begin() + from, beats.begin() + to);
        const double average = 60.0 * static_cast<double>(part.size() - 1) / (part.back() - part.front());
        CHECK(std::abs(all - average) > 0.5);
        CHECK_NEAR(TempoEstimator::ofPart(part, beats, all), average, 0.35);
    }
}

TEST(partCounts, "Part: the bar an item is cut at is not one of its bars")
{
    const auto beats = steadyBeats(1.0, 0.5, 60);
    std::vector<float> downbeats;
    for (size_t i = 0; i < beats.size(); i += 4)
        downbeats.push_back(beats[i]);
    const auto has = [&](SourceRange part, size_t n, size_t bars)
    {
        CHECK(part.count(beats) == n);
        CHECK(part.countBars(downbeats, beats) == bars);
    };
    has({5.0, 21.0}, 33, 8);     // eight bars to the sample
    has({4.99, 21.02}, 33, 8);   // cut by hand
    has({5.0, 21.3}, 33, 9);     // the ninth one has begun
    has({5.0, 20.9}, 32, 8);
    has({5.0, 5.0}, 1, 1);
    has({5.1, 5.4}, 0, 0);
    has({0.0, 40.0}, 60, 15);    // the whole piece
}

// 2.1.5 left out the bar an item was cut a few ms behind: 32 beats, 7 bars.
TEST(partJustBefore, "Part: a bar line just before the start is the first bar")
{
    const auto beats = steadyBeats(1.0, 0.5, 60);
    std::vector<float> downbeats;
    for (size_t i = 0; i < beats.size(); i += 4)
        downbeats.push_back(beats[i]);
    for (const double behind : {0.0, 0.002, 0.01, 0.029})
    {
        const SourceRange part{5.0 + behind, 21.0 + behind};
        CHECK(part.count(beats) == 33);
        CHECK(part.countBars(downbeats, beats) == 8);
        const auto r = partOf(beats, 31.0, {5.0 + behind, 21.0 + behind});
        CHECK(r.beats.size() == 33);
        CHECK(!r.downbeats.empty() && std::abs(r.downbeats.front() - r.beats.front()) < 0.001f);
    }
    const SourceRange later{5.05, 21.05};
    CHECK(later.count(beats) == 32);
    CHECK(later.countBars(downbeats, beats) == 7);
}

TEST(partOctave, "Part: the BPM shown can be an octave away from the beats")
{
    const auto fast = steadyBeats(0.5, 0.3, 300);                  // 200 BPM, shown as 100
    CHECK_NEAR(TempoEstimator::ofPart({fast.begin(), fast.begin() + 20}, fast, 100.0f), 100.0, 0.001);
    const auto slow = steadyBeats(0.5, 1.0, 100);                  // 60 BPM, shown as 120
    CHECK_NEAR(TempoEstimator::ofPart({slow.begin(), slow.begin() + 20}, slow, 120.0f), 120.0, 0.001);
}

TEST(partBar, "Part: without a downbeat inside, the nearest one stays")
{
    const auto beats = steadyBeats(0.5, 0.5, 60);
    const auto after = partOf(beats, 31.0, {beats[41] - 0.1, beats[43] + 0.1});  // beats 2, 3 and 4 of a bar
    CHECK(after.downbeats.size() == 1);
    CHECK_NEAR(after.downbeats.front(), beats[40], 0.005);
    CHECK(after.beats.size() == 4);
    const auto start = partOf(steadyBeats(0.5, 0.5, 60), 31.0, {0.0, 0.6});
    CHECK(start.beats.size() == 1 && start.downbeats.size() == 1);
}

TEST(partWhole, "Part: all of a piece gives what the piece gives")
{
    const auto beats = steadyBeats(0.5, 0.47, 100);
    const auto whole = partOf(beats, 48.0, {}), all = partOf(beats, 48.0, {0.0, 48.0});
    CHECK(whole.beats == all.beats);
    CHECK(whole.downbeats == all.downbeats);
    CHECK(whole.tempo == all.tempo);
    CHECK_NEAR(whole.confidence, all.confidence, 0.001);
}

TEST(partSilent, "Part: no beat inside is an error, not an empty result")
{
    bool failed = false;
    try { partOf(steadyBeats(0.5, 0.5, 60), 31.0, {10.6, 10.9}); }
    catch (const std::exception&) { failed = true; }
    CHECK(failed);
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
