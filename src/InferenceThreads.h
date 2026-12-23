#pragma once

// Number of ONNX Runtime intra-op threads for this machine.
// Isolated here so the detection core itself does not depend on JUCE.
int inferenceThreadCount();
