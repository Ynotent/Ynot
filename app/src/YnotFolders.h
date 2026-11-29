// Where Ynot keeps things, like a pro DAW's own folder: ~/Music/Ynot (Logic-style).
//   ~/Music/Ynot/<Song>.ynot     each song is a package: project.json, its recordings, its
//                                video, and Autosave/ (the crash-recovery copy)
//   ~/Music/Ynot/Bounces         exported mixes (Export / Bounce)
#pragma once

#include <juce_core/juce_core.h>

namespace ynotapp {

inline juce::File ynotFolder() {
    auto music = juce::File::getSpecialLocation(juce::File::userMusicDirectory);
    if (!music.isDirectory()) music = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory);
    const auto f = music.getChildFile("Ynot");
    f.createDirectory();
    return f;
}

inline juce::File bouncesFolder() {
    const auto f = ynotFolder().getChildFile("Bounces");
    f.createDirectory();
    return f;
}

// Where a song's bounces go: its own Bounces folder when it was saved as a song folder
// (<Name>/<Name>.ynot next to <Name>/Bounces), else Ynot's Bounces folder.
inline juce::File bouncesFolderFor(const juce::File& songPackage) {
    const auto own = songPackage.getParentDirectory().getChildFile("Bounces");
    if (own.isDirectory() && songPackage.getParentDirectory() != ynotFolder()) return own;
    return bouncesFolder();
}

}  // namespace ynotapp
