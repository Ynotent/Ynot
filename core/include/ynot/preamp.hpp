#pragma once
// Ynot Input Pre: a studio mic-preamp stage for each interface input, applied before the input
// is monitored and recorded (what you hear is what is recorded). Gain, -20 dB pad, polarity,
// a low-cut filter, a presence "sheen" lift and a warm drive stage, with a clip light.

#include <array>
#include <string>
#include <vector>

namespace ynot {

struct PreampSettings {
    bool on = false;
    float gainDb = 0.f;    // 0 .. +60 dB
    bool pad = false;      // -20 dB before the gain, for loud sources
    bool invert = false;   // polarity (phase) flip
    int lowCutHz = 0;      // 0 = off, else 40 .. 200 Hz, 12 dB/oct
    float sheen = 0.f;     // 0 .. 1: up to +6 dB of high-end lift (open, airy top)
    float drive = 0.f;     // 0 .. 1: clean to warm, then thick saturation
    bool operator==(const PreampSettings&) const = default;
};

// The low-cut frequencies offered in the menu (0 = off).
const std::vector<int>& preampLowCutChoices();

struct PreampPreset {
    std::string id, name;
    PreampSettings settings;
};
// Starting points: Vocal, Acoustic guitar, Kick / bass amp, Loud source, ...
const std::vector<PreampPreset>& preampPresets();

class Preamp {
public:
    void prepare(double sampleRate);
    void setSettings(const PreampSettings& s);
    const PreampSettings& settings() const { return s_; }
    // In place. Does nothing when off.
    void process(float* io, int frames);
    // Peak after the preamp since the last call; true when it reached 0 dBFS (clip light).
    float takePeak();
    bool takeClipped();

private:
    struct Biquad {
        float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        float run(float x) {
            const float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };
    void update();
    PreampSettings s_;
    double sr_ = 48000.0;
    float gain_ = 1.f;
    Biquad lowCut_, shelf_;
    bool lowCutOn_ = false, shelfOn_ = false;
    float peak_ = 0.f;
    bool clipped_ = false;
};

}  // namespace ynot
