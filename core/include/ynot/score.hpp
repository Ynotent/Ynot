// Score layout: a MIDI region as standard notation (grand staff), for the Score view.
// Notes are quantized to sixteenths, split between treble (middle C and up) and bass, grouped
// into chords, with rests between; durations are written as standard note values (dotted where
// it fits) and tied across bar lines. Accidentals follow the region's key (sharps or flats).
#pragma once

#include <vector>

#include "ynot/model.hpp"

namespace ynot {

struct ScoreNote {
    int pitch = 60;
    int step = 0;        // diatonic position: octave * 7 + letter (C=0 ... B=6); middle C = 35
    int accidental = 0;  // -1 flat, 0 none, +1 sharp
};

struct ScoreEvent {
    int64_t tick = 0;     // from the region start
    int sixteenths = 4;   // written length
    int value = 4;        // 1 whole, 2 half, 4 quarter, 8 eighth, 16 sixteenth
    bool dotted = false;
    bool rest = true;
    bool tiedToNext = false;
    int velocity = 0;
    std::vector<ScoreNote> notes;  // low to high
};

struct ScoreBar {
    int64_t startTick = 0;
    int sixteenths = 16;
    std::vector<ScoreEvent> treble, bass;
};

ScoreNote spellPitch(int pitch, bool flats);
// Whether a key is better written with flats (F major, Bb, Eb... and their relative minors).
bool keyUsesFlats(int tonic, bool minor);
std::vector<ScoreBar> layoutScore(const MidiClip& clip, const Project& p, bool flats = false);

}  // namespace ynot
