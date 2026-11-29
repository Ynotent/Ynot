#include "VideoWriter.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>

namespace ynotapp {

juce::String videoFileExtension() {
#if JUCE_MAC || JUCE_IOS || JUCE_WINDOWS
    return ".mp4";
#else
    return ".avi";
#endif
}

juce::String videoCodecName(VideoCodec c) {
    switch (c) {
        case VideoCodec::H264: return "H.264 (plays everywhere)";
        case VideoCodec::HEVC: return "HEVC / H.265 (smaller files, 5K)";
        case VideoCodec::ProRes422: return "Apple ProRes 422 (for editing)";
        case VideoCodec::ProRes4444: return "Apple ProRes 4444 (highest quality)";
    }
    return {};
}

std::vector<VideoCodec> availableVideoCodecs() {
#if JUCE_MAC
    return {VideoCodec::H264, VideoCodec::HEVC, VideoCodec::ProRes422, VideoCodec::ProRes4444};
#elif JUCE_IOS
    return {VideoCodec::H264, VideoCodec::HEVC};
#elif JUCE_WINDOWS
    return {VideoCodec::H264, VideoCodec::HEVC};  // HEVC needs Windows' HEVC Video Extensions
#else
    return {VideoCodec::H264};  // written as Motion-JPEG AVI on this platform
#endif
}

bool codecSupportsSize(VideoCodec c, int width, int height) {
    if (c == VideoCodec::H264) return static_cast<int64_t>(width) * height <= 4096LL * 2304 && std::max(width, height) <= 4096;
    return std::max(width, height) <= 8192;
}

juce::String videoFileExtension(VideoCodec c) {
    if (c == VideoCodec::ProRes422 || c == VideoCodec::ProRes4444) return ".mov";
    return videoFileExtension();
}

juce::String videoFormatName() {
#if JUCE_MAC || JUCE_IOS || JUCE_WINDOWS
    return "MP4 (H.264 + AAC)";
#else
    return "AVI (Motion-JPEG + PCM)";
#endif
}

VideoProbe probeVideoFile(const juce::File& file) {
#if JUCE_MAC || JUCE_IOS
    if (file.hasFileExtension("mp4;mov")) return probeAppleVideoFile(file);
#elif JUCE_WINDOWS
    if (file.hasFileExtension("mp4")) return probeWindowsVideoFile(file);
#endif
    return probeAviFile(file);
}

VideoProbe probeAviFile(const juce::File& file) {
    VideoProbe p;
    juce::FileInputStream in(file);
    if (!in.openedOk()) return p;
    char id[5] = {};
    in.read(id, 4);
    if (juce::String(id) != "RIFF") return p;
    in.readInt();
    in.read(id, 4);
    if (juce::String(id) != "AVI ") return p;
    // avih follows LIST hdrl
    in.setPosition(32);
    const int usPerFrame = in.readInt();
    in.setPosition(48);
    const int frames = in.readInt();
    in.setPosition(56);
    const int streams = in.readInt();
    in.setPosition(64);
    p.width = in.readInt();
    p.height = in.readInt();
    p.seconds = frames * usPerFrame / 1e6;
    p.hasAudio = streams >= 2;
    p.ok = frames > 0 && p.width > 0;
    return p;
}

std::unique_ptr<VideoWriter> openVideoWriter(const juce::File& file, const VideoSpec& spec, juce::String& error) {
    if (spec.width <= 0 || spec.height <= 0 || spec.width % 2 || spec.height % 2 || spec.fps <= 0) {
        error = "Unsupported video size.";
        return nullptr;
    }
    if (!codecSupportsSize(spec.codec, spec.width, spec.height)) {
        error = videoCodecName(spec.codec) + " can't encode " + juce::String(spec.width) + "x" + juce::String(spec.height) +
                ". Choose HEVC or ProRes for 5K.";
        return nullptr;
    }
    file.getParentDirectory().createDirectory();
    file.deleteFile();
#if JUCE_MAC || JUCE_IOS
    return openAppleVideoWriter(file, spec, error);
#elif JUCE_WINDOWS
    return openWindowsVideoWriter(file, spec, error);
#else
    return openAviWriter(file, spec, error);
#endif
}

// ---------------------------------------------------------------- AVI (Motion-JPEG + PCM)

namespace {

class AviWriter : public VideoWriter {
public:
    AviWriter(const juce::File& f, const VideoSpec& s) : file_(f), spec_(s) {}

    bool open() {
        out_ = std::make_unique<juce::FileOutputStream>(file_);
        if (!out_->openedOk()) return false;
        jpeg_.setQuality(0.92f);
        writeHeaders(0, 0);  // placeholder sizes, rewritten in finish()
        moviStart_ = out_->getPosition();
        return true;
    }

    bool writeFrame(const juce::Image& frame) override {
        juce::MemoryOutputStream jpg;
        if (!jpeg_.writeImageToStream(frame, jpg)) {
            error = "Couldn't encode a frame.";
            return false;
        }
        chunk("00dc", jpg.getData(), jpg.getDataSize(), true);
        ++frames_;
        // Audio up to the end of this frame keeps the file interleaved.
        writeAudioUntil(static_cast<double>(frames_) / spec_.fps);
        return true;
    }

    bool finish() override {
        writeAudioUntil(1e9);
        const auto moviEnd = out_->getPosition();
        // idx1
        out_->write("idx1", 4);
        out_->writeInt(static_cast<int>(index_.getDataSize()));
        out_->write(index_.getData(), index_.getDataSize());
        const auto end = out_->getPosition();
        // Rewrite headers with the real sizes.
        out_->setPosition(0);
        writeHeaders(static_cast<uint32_t>(end - 8), static_cast<uint32_t>(moviEnd - moviStart_ + 4));
        out_->flush();
        out_.reset();
        return true;
    }

private:
    void chunk(const char* id, const void* data, size_t size, bool key) {
        const auto offset = static_cast<uint32_t>(out_->getPosition() - moviStart_ + 4);
        out_->write(id, 4);
        out_->writeInt(static_cast<int>(size));
        out_->write(data, size);
        if (size & 1) out_->writeByte(0);
        index_.write(id, 4);
        index_.writeInt(key ? 0x10 : 0);
        index_.writeInt(static_cast<int>(offset));
        index_.writeInt(static_cast<int>(size));
    }

    void writeAudioUntil(double seconds) {
        const auto* a = spec_.audio;
        if (!a || a->frames() <= 0) return;
        const auto until = std::min<int64_t>(a->frames(), static_cast<int64_t>(seconds * a->sampleRate));
        if (until <= audioPos_) return;
        const int ch = std::max(1, a->channels);
        juce::MemoryBlock pcm(static_cast<size_t>(until - audioPos_) * 4);
        auto* s = static_cast<int16_t*>(pcm.getData());
        for (int64_t i = audioPos_; i < until; ++i)
            for (int c = 0; c < 2; ++c) {
                const float v = a->samples[static_cast<size_t>(i * ch + std::min(c, ch - 1))];
                *s++ = static_cast<int16_t>(std::lround(std::clamp(v, -1.f, 1.f) * 32767.f));
            }
        chunk("01wb", pcm.getData(), pcm.getSize(), true);
        audioPos_ = until;
    }

    void writeHeaders(uint32_t riffSize, uint32_t moviSize) {
        auto& o = *out_;
        const int w = spec_.width, h = spec_.height, fps = spec_.fps;
        const bool audio = spec_.audio && spec_.audio->frames() > 0;
        const int rate = audio ? static_cast<int>(spec_.audio->sampleRate) : 48000;
        auto fourcc = [&](const char* s) { o.write(s, 4); };
        auto u32 = [&](uint32_t v) { o.writeInt(static_cast<int>(v)); };
        auto u16 = [&](uint16_t v) { o.writeShort(static_cast<short>(v)); };
        const uint32_t strlVid = 4 + (8 + 56) + (8 + 40);
        const uint32_t strlAud = 4 + (8 + 56) + (8 + 18);
        const uint32_t hdrl = 4 + (8 + 56) + (8 + strlVid) + (audio ? 8 + strlAud : 0);
        fourcc("RIFF"); u32(riffSize); fourcc("AVI ");
        fourcc("LIST"); u32(hdrl); fourcc("hdrl");
        fourcc("avih"); u32(56);
        u32(static_cast<uint32_t>(1000000 / fps)); u32(0); u32(0); u32(0x10);  // AVIF_HASINDEX
        u32(static_cast<uint32_t>(frames_)); u32(0); u32(audio ? 2 : 1); u32(0);
        u32(static_cast<uint32_t>(w)); u32(static_cast<uint32_t>(h)); u32(0); u32(0); u32(0); u32(0);
        // video stream
        fourcc("LIST"); u32(strlVid); fourcc("strl");
        fourcc("strh"); u32(56); fourcc("vids"); fourcc("MJPG"); u32(0); u16(0); u16(0); u32(0);
        u32(1); u32(static_cast<uint32_t>(fps)); u32(0); u32(static_cast<uint32_t>(frames_)); u32(0); u32(0xFFFFFFFF); u32(0);
        u16(0); u16(0); u16(static_cast<uint16_t>(w)); u16(static_cast<uint16_t>(h));
        fourcc("strf"); u32(40); u32(40); u32(static_cast<uint32_t>(w)); u32(static_cast<uint32_t>(h)); u16(1); u16(24);
        fourcc("MJPG"); u32(static_cast<uint32_t>(w * h * 3)); u32(0); u32(0); u32(0); u32(0);
        if (audio) {
            fourcc("LIST"); u32(strlAud); fourcc("strl");
            fourcc("strh"); u32(56); fourcc("auds"); u32(0); u32(0); u16(0); u16(0); u32(0);
            u32(4); u32(static_cast<uint32_t>(rate * 4)); u32(0); u32(static_cast<uint32_t>(audioPos_)); u32(0); u32(0xFFFFFFFF); u32(4);
            u16(0); u16(0); u16(0); u16(0);
            fourcc("strf"); u32(18); u16(1); u16(2); u32(static_cast<uint32_t>(rate)); u32(static_cast<uint32_t>(rate * 4)); u16(4); u16(16); u16(0);
        }
        fourcc("LIST"); u32(moviSize); fourcc("movi");
    }

    juce::File file_;
    VideoSpec spec_;
    std::unique_ptr<juce::FileOutputStream> out_;
    juce::JPEGImageFormat jpeg_;
    juce::MemoryOutputStream index_;
    juce::int64 moviStart_ = 0;
    int64_t audioPos_ = 0;
    int frames_ = 0;
};

}  // namespace

std::unique_ptr<VideoWriter> openAviWriter(const juce::File& file, const VideoSpec& spec, juce::String& error) {
    auto w = std::make_unique<AviWriter>(file, spec);
    if (!w->open()) {
        error = "Couldn't create " + file.getFullPathName();
        return nullptr;
    }
    return w;
}

}  // namespace ynotapp
