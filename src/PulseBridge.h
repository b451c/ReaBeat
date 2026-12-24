#pragma once
#include "MetricalLevel.h"

// Carry the pulse across short passages where the network lost it.
//
// In a break or a fill the network is unsure: it taps irregularly, or on the
// offbeat until it finds back. When the pulse before the passage and the pulse
// after it are one and the same (a whole number of beats apart), the beats in
// between are on it too. Beats of the passage that are not are removed;
// BeatInterpolator fills the places without one.
//
// Left alone: passages the network is sure about (an added half bar, a real
// change of tempo) and passages with a steady tempo of their own.

class PulseBridge
{
public:
    // level: changed in place; every bridged passage is added as a normalised section
    // beatLogits: the network output the beats were picked from
    static void apply(MetricalLevel::Result& level, const std::vector<float>& beatLogits, float fps = 50.0f);

private:
    static constexpr size_t kTrustedGaps = 8;     // so many usual intervals in a row on both sides
    static constexpr double kLongest = 20.0;      // beats
    static constexpr double kOnLevel = 0.12;      // of a beat
    static constexpr double kOffPhase = 0.15;     // of a beat, over the whole passage
    static constexpr double kWeak = 0.85;         // beats inside against the beats around
    static constexpr size_t kOwnTempoGaps = 4;    // so many equal intervals are a tempo
};
