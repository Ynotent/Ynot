#include "VideoMaker.h"

#include "VideoRenderer.h"
#include "VideoWriter.h"
#include "ynot/library_folder.hpp"

#include <condition_variable>
#include <map>
#include <mutex>
#include <thread>

namespace ynotapp {

juce::File videoMediaDir(const Session& s) { return s.packageDir().getChildFile("video"); }
juce::File videoEditFile(const Session& s) { return s.packageDir().getChildFile("video.json"); }

ynot::VideoEdit loadVideoEdit(const Session& s) {
    const auto f = videoEditFile(s);
    ynot::VideoEdit e;
    if (f.existsAsFile()) {
        try {
            e = ynot::videoEditFromJson(ynot::Json::parse(f.loadFileAsString().toStdString()));
        } catch (...) {
        }
    }
    if (e.title.empty() && s.hasProject()) e.title = s.project().name;
    return e;
}

void saveVideoEdit(const Session& s, const ynot::VideoEdit& e) {
    if (!s.hasProject()) return;
    videoEditFile(s).replaceWithText(ynot::videoEditToJson(e).dump(2));
}

std::string addVideoPhoto(const Session& s, const juce::File& photo) {
    const auto dir = videoMediaDir(s);
    dir.createDirectory();
    ynot::makeOwnerOnly(dir.getFullPathName().toStdString());
    auto dest = dir.getChildFile(juce::File::createLegalFileName(photo.getFileName()));
    if (dest.existsAsFile() && dest.getSize() == photo.getSize()) return dest.getFileName().toStdString();
    dest = dest.getNonexistentSibling(false);
    if (!photo.copyFileTo(dest)) return {};
    ynot::makeOwnerOnly(dest.getFullPathName().toStdString());
    return dest.getFileName().toStdString();
}

double barSecondsAt(const ynot::Project& p, double songSeconds) {
    const ynot::TempoMap m(p);
    const double tick = m.secondsToTick(songSeconds);
    return m.tickToSeconds(tick + static_cast<double>(p.barTicks())) - songSeconds;
}

ExportJob prepareVideoSection(Session& s, double start, double duration) {
    ExportSettings es;
    es.format = ExportFormat::Wav;
    es.sampleRate = 48000;
    auto* media = s.mediaProvider();
    ynot::PackageMediaProvider fallback(s.packageDir().getFullPathName().toStdString());
    auto job = prepareExport(s.project(), media ? *media : fallback, s.pluginHost(), es);
    job.startFrame = static_cast<int64_t>(start * job.rate);
    job.endFrame = job.startFrame + static_cast<int64_t>(duration * job.rate);
    job.autoTail = false;
    if (job.engine) job.engine->seek(job.startFrame);
    return job;
}

VideoSection renderVideoSection(ExportJob& job, const ynot::Project& p, double start, double duration, int fps,
                                const std::function<bool(double)>& progress) {
    VideoSection v;
    v.start = start;
    v.duration = duration;
    bool cancelled = false;
    v.audio = renderExportAudio(job, progress, cancelled);
    // Short fades so the clip doesn't start or end with a click.
    const auto n = v.audio.frames();
    const int64_t fade = std::min<int64_t>(n / 2, static_cast<int64_t>(0.02 * v.audio.sampleRate));
    for (int64_t i = 0; i < fade; ++i) {
        const float g = static_cast<float>(i) / static_cast<float>(fade);
        for (int c = 0; c < 2; ++c) {
            v.audio.samples[static_cast<size_t>(i * 2 + c)] *= g;
            v.audio.samples[static_cast<size_t>((n - 1 - i) * 2 + c)] *= g;
        }
    }
    v.analysis = ynot::analyzeForVideo(v.audio, fps);
    v.barSeconds = barSecondsAt(p, start);
    return v;
}

juce::String exportMusicVideo(const ynot::VideoEdit& e, const VideoSection& section, const juce::File& mediaDir,
                              const juce::File& out, const std::function<bool(double)>& progress, VideoCodec codec) {
    VideoSpec spec;
    spec.codec = codec;
    spec.width = e.width;
    spec.height = e.height;
    spec.fps = e.fps;
    // Generous bit rates: platforms re-encode, so give them a clean master (HEVC needs less).
    const double mp = static_cast<double>(e.width) * e.height / 1e6;
    const double perMp = codec == VideoCodec::HEVC ? 5000.0 : 8000.0;
    spec.videoKbps = static_cast<int>(std::clamp(mp * perMp * (e.fps / 30.0), 6000.0, 120000.0));
    spec.audio = &section.audio;
    juce::String err;
    auto writer = openVideoWriter(out, spec, err);
    if (!writer) return err.isEmpty() ? juce::String("Couldn't create the video file.") : err;
    const int frames = static_cast<int>(std::lround(std::min(e.duration, section.duration) * e.fps));

    // Several frames render at once (one per core), while this thread encodes them in order.
    // Each frame in flight costs about four frame-sized buffers (the frame, a clip layer, the
    // lens pass, the queue); keep the total near 2 GB so 6K renders on an 8 GB laptop.
    const double frameBytes = static_cast<double>(e.width) * e.height * 4.0;
    const int byMemory = std::max(1, static_cast<int>(2.0e9 / (frameBytes * 5.0)));
    const int workers = std::clamp(std::min(static_cast<int>(std::thread::hardware_concurrency()) - 1, byMemory), 1, 12);
    const int ahead = workers + 1;  // frames allowed to wait for the encoder (bounds memory)
    std::mutex m;
    std::condition_variable cv;
    std::map<int, juce::Image> ready;
    int nextToRender = 0, encoded = 0;
    std::atomic<bool> stop{false};
    std::vector<std::thread> pool;
    for (int k = 0; k < workers; ++k)
        pool.emplace_back([&] {
            VideoRenderer r(e, section.analysis, mediaDir, section.barSeconds, e.width, e.height);
            r.setThreads(1);
            while (true) {
                int f;
                {
                    std::unique_lock<std::mutex> lock(m);
                    cv.wait(lock, [&] { return stop.load() || nextToRender >= frames || nextToRender < encoded + ahead; });
                    if (stop.load() || nextToRender >= frames) return;
                    f = nextToRender++;
                }
                juce::Image img(juce::Image::ARGB, e.width, e.height, false, juce::SoftwareImageType());
                r.render(f, img);
                {
                    std::lock_guard<std::mutex> lock(m);
                    ready.emplace(f, std::move(img));
                }
                cv.notify_all();
            }
        });
    juce::String result;
    for (int i = 0; i < frames; ++i) {
        juce::Image img;
        {
            std::unique_lock<std::mutex> lock(m);
            cv.wait(lock, [&] { return ready.count(i) > 0; });
            img = std::move(ready[i]);
            ready.erase(i);
            encoded = i + 1;
        }
        cv.notify_all();
        if (!writer->writeFrame(img)) {
            result = writer->error;
            break;
        }
        if (progress && !progress(static_cast<double>(i + 1) / frames)) {
            result = "Cancelled.";
            break;
        }
    }
    stop = true;
    cv.notify_all();
    for (auto& t : pool) t.join();
    if (result.isEmpty() && !writer->finish()) result = writer->error;
    writer.reset();
    if (result.isNotEmpty()) out.deleteFile();
    return result;
}

}  // namespace ynotapp
