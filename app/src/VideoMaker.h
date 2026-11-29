// Music video maker plumbing: where an edit and its photos live in the song folder, rendering
// the song section it uses, analysing it, and exporting the finished video. Free and on-device.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "AudioExporter.h"
#include "Session.h"
#include "VideoWriter.h"
#include "ynot/video_edit.hpp"
#include "ynot/visualizer.hpp"

namespace ynotapp {

juce::File videoMediaDir(const Session& s);   // <song>/video (photos), private to the account
juce::File videoEditFile(const Session& s);   // <song>/video.json
ynot::VideoEdit loadVideoEdit(const Session& s);
void saveVideoEdit(const Session& s, const ynot::VideoEdit& e);
// Copies a photo or video into the song's video folder (unique name); returns the stored name or "".
std::string addVideoPhoto(const Session& s, const juce::File& photo);
// Seconds per bar at a point in the song.
double barSecondsAt(const ynot::Project& p, double songSeconds);

// The song section the video uses: its audio and the features that drive the visuals.
struct VideoSection {
    ynot::AudioBuffer audio;
    ynot::VisualAnalysis analysis;
    double barSeconds = 2;
    double start = 0, duration = 0;
};
// Message thread: prepares the render (plugins load there). Then call renderVideoSection on
// any thread with the job.
ExportJob prepareVideoSection(Session& s, double start, double duration);
VideoSection renderVideoSection(ExportJob& job, const ynot::Project& p, double start, double duration, int fps,
                                const std::function<bool(double)>& progress = {});

// Renders and encodes every frame (any thread). progress 0..1, return false to cancel.
juce::String exportMusicVideo(const ynot::VideoEdit& e, const VideoSection& section, const juce::File& mediaDir,
                              const juce::File& out, const std::function<bool(double)>& progress = {},
                              VideoCodec codec = VideoCodec::H264);

}  // namespace ynotapp
