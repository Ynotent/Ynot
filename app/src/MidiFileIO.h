// Standard MIDI files: read one into parts (one per track of the file, at 960 PPQ) and write
// a region out as a .mid (for dragging regions to Finder / other apps).
#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include "ynot/edit.hpp"

namespace ynotapp {

bool isMidiFile(const juce::File& f);
// Parts with notes; `bpm` gets the file's first tempo (0 if none). Empty + error on failure.
std::vector<ynot::MidiPart> readMidiFile(const juce::File& f, double& bpm, juce::String& error);
bool writeMidiFile(const ynot::MidiClip& clip, double bpm, const juce::File& out);

}  // namespace ynotapp
