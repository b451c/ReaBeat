#pragma once
#include <vector>

// Downbeats for a manually chosen time signature (the dropdown next to BPM).

struct TimeSignature
{
    int num = 4;
    int denom = 4;

    // Beats per bar as the model taps them: in compound meters it marks
    // dotted quarters, so 6/8 = 2, 9/8 = 3, 12/8 = 4.
    int beatsPerBar() const
    {
        return denom == 8 && num > 3 && num % 3 == 0 ? num / 3 : num;
    }

    bool operator==(const TimeSignature& o) const { return num == o.num && denom == o.denom; }
};

class MeterOverride
{
public:
    // beats:         current beat list (including manual edits)
    // autoDownbeats: downbeats belonging to autoMeter (neural, or as edited)
    // autoMeter:     detected meter
    // chosen:        meter picked by the user
    // Every returned downbeat is one of the beats, except when the detected
    // meter itself is chosen: then autoDownbeats comes back unchanged.
    static std::vector<float> downbeats(const std::vector<float>& beats,
                                        const std::vector<float>& autoDownbeats,
                                        TimeSignature autoMeter,
                                        TimeSignature chosen);
};
