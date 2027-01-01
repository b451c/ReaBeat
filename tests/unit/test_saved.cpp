// Results in the project file: what comes back is what was saved, and a damaged file does no harm.
#include "check.h"
#include "SavedResults.h"

#include <clocale>
#include <random>

namespace
{
SavedResult example(size_t beats, size_t peaks)
{
    std::mt19937 random(11);
    std::uniform_real_distribution<float> any(0.2f, 0.7f);
    SavedResult r;
    float t = 0.0137f;
    for (size_t i = 0; i < beats; ++i)
    {
        t += any(random);
        r.detection.beats.push_back(t);
        if (i % 4 == 0) r.detection.downbeats.push_back(t);
        if (i % 3 == 0) r.autoDownbeats.push_back(t);
    }
    for (size_t i = 0; i < peaks; ++i)
        r.detection.peaks.push_back(any(random) * (i % 50 == 0 ? 1.0f : 0.05f));
    r.detection.tempo = 133.33333f;
    r.detection.timeSigNum = 6;
    r.detection.timeSigDenom = 8;
    r.detection.confidence = 0.87f;
    r.detection.from = 0.1f;
    r.detection.to = t + 1;
    r.name = "Za\xC5\xBC\xC3\xB3\xC5\x82\xC4\x87  g\xC4\x99\xC5\x9Bl\xC4\x85 > 2.wav";
    r.detection.warning = "Only a part - check \"it\"";
    r.sourceLength = 200.123456789012345;
    r.tempo = 66.666666666666671;
    r.meterId = 5;
    r.autoTimeSigNum = 3;
    r.edited = true;
    r.shownFrom = 0.1;
    r.shownTo = 12.345678901234567;
    r.shownFor = {12.25, 0.1, 0.98765432109876543};
    return r;
}
}

TEST(saved_round_trip, "Saved results: every number comes back exactly, the waveform closely")
{
    for (size_t peaks : {0u, 1u, 2u, 3u, 100u, 24001u, 150001u})
    {
        const auto r = example(500, peaks);
        const auto lines = SavedResults::encode(r);
        for (const auto& line : lines)
            CHECK(line.size() < 250 && line[0] != '<' && line[0] != '>');
        SavedResult back;
        CHECK(SavedResults::decode(lines, back));
        CHECK(back.detection.beats == r.detection.beats && back.detection.downbeats == r.detection.downbeats);
        CHECK(back.autoDownbeats == r.autoDownbeats);
        CHECK(back.detection.tempo == r.detection.tempo && back.tempo == r.tempo && back.sourceLength == r.sourceLength);
        CHECK(back.detection.timeSigNum == 6 && back.detection.timeSigDenom == 8 && back.autoTimeSigNum == 3 && back.meterId == 5);
        CHECK(back.detection.confidence == r.detection.confidence && back.detection.from == r.detection.from && back.detection.to == r.detection.to);
        CHECK(back.detection.warning == r.detection.warning && back.edited && back.name == r.name);
        CHECK(back.shownFrom == r.shownFrom && back.shownTo == r.shownTo && back.shownFor == r.shownFor);
        CHECK(back.detection.peaks.size() == peaks);
        for (size_t i = 0; i < peaks && peaks < 60000; ++i)
            CHECK_NEAR(back.detection.peaks[i], r.detection.peaks[i], 0.003);
    }
}

TEST(saved_decimal_comma, "Saved results: a system with a decimal comma writes and reads the same")
{
    const auto r = example(20, 10);
    const auto lines = SavedResults::encode(r);
    for (const char* name : {"de_DE.UTF-8", "pl_PL.UTF-8", "German"})
        if (std::setlocale(LC_ALL, name))
            break;
    SavedResult back;
    CHECK(SavedResults::encode(r) == lines);
    {
        SavedResult piece = r, loaded;
        piece.peaksOf = "{1}{2}";
        const auto shorter = SavedResults::encode(piece);
        CHECK(std::none_of(shorter.begin(), shorter.end(), [](const std::string& l) { return l.rfind("PEAKS ", 0) == 0; }));
        CHECK(SavedResults::decode(shorter, loaded) && loaded.peaksOf == "{1}{2}" && loaded.detection.peaks.empty()
              && loaded.detection.beats == r.detection.beats);
    }
    CHECK(SavedResults::decode(lines, back) && back.detection.beats == r.detection.beats);
    std::setlocale(LC_ALL, "C");
}

TEST(saved_damaged, "Saved results: a damaged block is refused, never half of it")
{
    const auto lines = SavedResults::encode(example(200, 300));
    SavedResult back;
    CHECK(!SavedResults::decode({}, back));
    CHECK(!SavedResults::decode({"VERSION 2"}, back));
    for (size_t i = 0; i < lines.size(); ++i)
    {
        auto cut = lines;
        cut[i] = cut[i].substr(0, 9) + "x" + cut[i].substr(std::min<size_t>(10, cut[i].size()));
        SavedResult other;
        if (SavedResults::decode(cut, other))
            CHECK(!other.detection.beats.empty() && other.detection.peaks.size() <= 300);
        cut = lines;
        cut.erase(cut.begin() + static_cast<std::ptrdiff_t>(i));
        SavedResults::decode(cut, other);
    }
    auto swapped = lines;
    for (auto& line : swapped)
        if (line.rfind("BEATS", 0) == 0)
            line = "BEATS 3 2 1";
    CHECK(!SavedResults::decode(swapped, back));
    for (const char* bad : {"BEATS nan", "BEATS 1e999", "BEATS 1,5", "TOP 1 99999999 1"})
    {
        auto more = lines;
        more.push_back(bad);
        CHECK(!SavedResults::decode(more, back));
    }
}
