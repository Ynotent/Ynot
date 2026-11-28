// Loudness metering to ITU-R BS.1770 / EBU R128 (what streaming services normalise by):
// K-weighted, gated integrated loudness in LUFS, maximum short-term loudness, loudness range,
// sample peak and true peak (4x oversampled), in dBTP.
#pragma once

#include "ynot/media.hpp"

namespace ynot {

struct LoudnessReport {
    double integratedLufs = -70;  // whole programme (gated)
    double shortTermMaxLufs = -70;  // loudest 3 s
    double loudnessRange = 0;     // LU, how much the loudness varies (10th..95th percentile)
    double samplePeakDb = -100;
    double truePeakDb = -100;     // including peaks between samples
};

LoudnessReport measureLoudness(const AudioBuffer& audio);

}  // namespace ynot
