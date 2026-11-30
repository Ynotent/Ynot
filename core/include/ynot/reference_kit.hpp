// Your original's real sounds: cuts drum hits (kick, snare, closed and open hat), an
// instrument tone and a bass tone out of a song, so a new idea can play with them instead
// of Ynot's synths. Each sound is a short piece of the original audio; the tones are pitched
// across the keyboard from the note they were found on.
#pragma once

#include <string>
#include <vector>

#include "ynot/inspire.hpp"
#include "ynot/media.hpp"
#include "ynot/model.hpp"

namespace ynot {

struct ReferenceKit {
    AudioBuffer kick, snare, hat, openHat;  // empty when not found
    AudioBuffer tone, bass;
    int toneRoot = 60, bassRoot = 36;  // MIDI note each tone was found on
    bool valid() const { return kick.frames() > 0 || tone.frames() > 0; }
};
ReferenceKit extractReferenceKit(const AudioBuffer& original);

// Like addIdeaTracks, but every part is a Ynot Sampler playing the kit's sounds. The sounds
// are stored as project media in `packageDir`. Parts with no sound fall back to Ynot's own.
std::vector<std::string> addIdeaTracksWithKit(Project& p, const std::string& packageDir, const InspiredIdea& idea,
                                              const ReferenceKit& kit, int64_t atTick, bool setTempo);
// The idea played with the kit, exactly `bars` long.
AudioBuffer renderIdeaWithKit(const InspiredIdea& idea, const ReferenceKit& kit, double sampleRate);

}  // namespace ynot
