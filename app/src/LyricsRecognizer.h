// Speech recognition for caption timing: OpenAI's Whisper model (MIT) through whisper.cpp,
// on this computer (Apple silicon: on the GPU). Listens to the vocal and reports each word
// with its time; ynot::alignLyrics then times your pasted lyrics from that.
#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <functional>
#include <vector>

#include "ynot/lyrics_align.hpp"
#include "ynot/media.hpp"

namespace ynotapp {

struct WhisperModelInfo {
    const char* id;    // "large-v3-turbo"
    const char* name;  // shown in menus
    const char* file;  // ggml file name
    int sizeMB;
};
const std::vector<WhisperModelInfo>& whisperModels();
juce::File whisperModelFile(const WhisperModelInfo& m);  // in Ynot's Application Support folder
juce::URL whisperModelUrl(const WhisperModelInfo& m);
bool whisperBuiltIn();  // false on phones (and builds without it)

// Recognises the words in `audio` (any rate/channels). `prompt` (your lyrics) helps it spell
// sung words. `progress` gets 0..1; return false to cancel. Empty result + error on failure.
std::vector<ynot::HeardWord> recognizeWords(const juce::File& model, const ynot::AudioBuffer& audio,
                                            const std::string& prompt, juce::String& error,
                                            const std::function<bool(double)>& progress = {});

}  // namespace ynotapp
