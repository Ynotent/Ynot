#include "MovieReader.h"

namespace ynotapp {

juce::String videoImportPatterns() { return "*.mp4;*.mov;*.m4v;*.qt;*.avi;*.wmv;*.mkv;*.3gp;*.mts;*.m2ts"; }

bool isVideoFile(const juce::File& f) {
    return f.hasFileExtension("mp4;mov;m4v;qt;avi;wmv;mkv;3gp;mts;m2ts");
}

std::unique_ptr<MovieReader> openMovie(const juce::File& file, juce::String& error) {
    if (!file.existsAsFile()) {
        error = "The video file is missing.";
        return nullptr;
    }
#if JUCE_MAC || JUCE_IOS
    return openAppleMovie(file, error);
#elif JUCE_WINDOWS
    return openWindowsMovie(file, error);
#else
    error = "Importing video needs Ynot on a Mac or Windows PC.";
    return nullptr;
#endif
}

}  // namespace ynotapp
