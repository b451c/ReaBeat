// The displayed BPM can be half or twice the beat rate. The meter the window shows, the
// signature the tempo map writes and the beats per bar have to agree at any of them.
#include "check.h"
#include "Meter.h"
#include "MeterOverride.h"

namespace
{
const double kFactors[] = {0.25, 0.5, 2.0 / 3, 0.75, 1.0, 4.0 / 3, 1.5, 2.0, 4.0};
const TimeSignature kMeters[] = {{2, 4}, {3, 4}, {4, 4}, {5, 4}, {6, 4}, {7, 4}, {6, 8}, {9, 8}, {12, 8}};

std::string text(int num, int denom, double factor)
{
    return std::to_string(num) + "/" + std::to_string(denom) + " at " + std::to_string(factor);
}

bool isWhole(double x) { return x > 0.5 && std::abs(x - std::round(x)) < 1e-6; }
bool isOctave(double f) { return f == 0.25 || f == 0.5 || f == 1.0 || f == 2.0 || f == 4.0; }

void checkWritten(int num, int denom, double factor, int expectedNum, int expectedDenom)
{
    const auto s = Meter::writtenSignature(num, denom, factor);
    if (s.num != expectedNum || s.denom != expectedDenom)
        reportFailure(__FILE__, __LINE__, text(num, denom, factor) + " is written "
                      + std::to_string(s.num) + "/" + std::to_string(s.denom));
}
}

TEST(meter_written_examples, "Meter: a longer bar keeps its meter, a shorter one gets its own")
{
    for (const auto& m : kMeters)
        for (double f : {1.0, 2.0, 4.0})
            checkWritten(m.num, m.denom, f, m.num, m.denom);
    checkWritten(4, 4, 0.5, 2, 4);
    checkWritten(6, 4, 0.5, 3, 4);
    checkWritten(3, 4, 0.5, 3, 8);
    checkWritten(4, 4, 0.25, 1, 4);
    checkWritten(12, 8, 0.5, 6, 8);
    checkWritten(3, 4, 4.0 / 3, 4, 4);
    checkWritten(4, 4, 0.0, 4, 4);  // the BPM does not fit the beats
}

TEST(meter_written_downbeats, "Meter: every downbeat is on a bar line of the written signature")
{
    for (const auto& m : kMeters)
        for (double f : kFactors)
        {
            const double quarters = Meter::quartersPerBar(m.num, m.denom) * f;
            if (Meter::signatureFor(quarters, m.denom).num == 0)
                continue;   // no signature at all: barFactor is 0 there
            const auto s = Meter::writtenSignature(m.num, m.denom, f);
            if (!isWhole(quarters / Meter::quartersPerBar(s.num, s.denom)))
                reportFailure(__FILE__, __LINE__, text(m.num, m.denom, f));
        }
}

TEST(meter_picked, "Meter: a meter picked by hand is written as picked at half and twice the BPM")
{
    for (const auto& m : kMeters)
        for (double f : kFactors)
        {
            if (!isOctave(f))
                continue;
            const int counted = Meter::countedNumerator(m.num, m.denom, f);
            const auto s = Meter::writtenSignature(counted, m.denom, f);
            if (s.num != m.num || s.denom != m.denom)
                reportFailure(__FILE__, __LINE__, text(m.num, m.denom, f) + " comes back as "
                              + std::to_string(s.num) + "/" + std::to_string(s.denom));
        }
    CHECK(Meter::countedNumerator(4, 4, 0.5) == 8);
    CHECK(Meter::countedNumerator(6, 8, 0.5) == 12);
    CHECK(Meter::countedNumerator(4, 4, 2.0) == 4);
}

TEST(meter_factor, "Meter: grid beats per detected beat from the displayed BPM")
{
    std::vector<float> beats;
    for (int i = 0; i < 40; ++i)
        beats.push_back(0.5f * static_cast<float>(i));  // 120 BPM
    for (double f : kFactors)
        CHECK_NEAR(Meter::beatFactor(120 * f, beats), f, 1e-9);
    CHECK_NEAR(Meter::beatFactor(143, beats), 0, 0);
    CHECK_NEAR(Meter::barFactor(240, beats, 4, 4), 2, 1e-9);
    CHECK_NEAR(Meter::barFactor(160, beats, 4, 4), 0, 0);   // 5 1/3 quarters
}
