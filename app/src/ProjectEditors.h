// Logic-style list and file editors:
//   Event List (D)       every note, controller and bend of the selected MIDI region, editable
//   Project Audio (F)    every recording in the song, where it's used, preview, delete unused
//   Audio File Editor (E / double-click an audio region)  sample-accurate edits on a selection
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "Session.h"
#include "Theme.h"

namespace ynotapp {

struct ProjectEditors {
    static void showEventList(Session& s, const Theme& t, const std::string& trackId, const std::string& clipId);
    static void showProjectAudio(Session& s, const Theme& t, std::function<void(const std::string& mediaId)> selectUsers);
    static void showAudioEditor(Session& s, const Theme& t, const std::string& trackId, const std::string& clipId);
    // For screenshots/tests.
    static juce::Component* makeEventList(Session& s, const Theme& t, const std::string& trackId, const std::string& clipId);
    static juce::Component* makeProjectAudio(Session& s, const Theme& t);
    static juce::Component* makeAudioEditor(Session& s, const Theme& t, const std::string& trackId, const std::string& clipId);
    // Self-test of the audio editor's stretch/height/page arrows; returns "" when all work.
    static std::string audioEditorArrowTest(juce::Component* editor);
};

}  // namespace ynotapp
