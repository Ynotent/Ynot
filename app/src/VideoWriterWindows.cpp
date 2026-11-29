// MP4 (H.264 + AAC) with Windows Media Foundation: Windows' own encoders (hardware-accelerated
// where the GPU supports it), free, nothing leaves the PC.
#include "VideoWriter.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <codecapi.h>
#include <propvarutil.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace ynotapp {
namespace {

template <typename T>
struct Com {
    T* p = nullptr;
    ~Com() { if (p) p->Release(); }
    T** put() { return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

class WindowsVideoWriter : public VideoWriter {
public:
    WindowsVideoWriter(const juce::File& f, const VideoSpec& s) : file_(f), spec_(s) {}
    ~WindowsVideoWriter() override {
        if (writer_.p) {
            writer_.p->Release();
            writer_.p = nullptr;
        }
        if (mf_) MFShutdown();
        if (com_) CoUninitialize();
    }

    bool open(juce::String& err) {
        const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        com_ = SUCCEEDED(co);
        mf_ = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
        if (!mf_) {
            err = "Windows Media Foundation isn't available (on Windows \"N\" editions, install the Media Feature Pack).";
            return false;
        }
        Com<IMFAttributes> attrs;
        MFCreateAttributes(attrs.put(), 2);
        attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
        attrs->SetUINT32(MF_SINK_WRITER_DISABLE_THROTTLING, TRUE);
        if (FAILED(MFCreateSinkWriterFromURL(file_.getFullPathName().toWideCharPointer(), nullptr, attrs.p, writer_.put()))) {
            err = "Couldn't create the video file.";
            return false;
        }
        const UINT32 w = static_cast<UINT32>(spec_.width), h = static_cast<UINT32>(spec_.height);
        const UINT32 fps = static_cast<UINT32>(spec_.fps);
        // H.264 out.
        Com<IMFMediaType> vout;
        MFCreateMediaType(vout.put());
        vout->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        if (spec_.codec == VideoCodec::ProRes422 || spec_.codec == VideoCodec::ProRes4444) {
            err = "ProRes export is only available on a Mac. Choose H.264 or HEVC.";
            return false;
        }
        const bool hevc = spec_.codec == VideoCodec::HEVC;
        vout->SetGUID(MF_MT_SUBTYPE, hevc ? MFVideoFormat_HEVC : MFVideoFormat_H264);
        vout->SetUINT32(MF_MT_AVG_BITRATE, static_cast<UINT32>(spec_.videoKbps) * 1000u);
        vout->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        if (!hevc) vout->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_High);
        MFSetAttributeSize(vout.p, MF_MT_FRAME_SIZE, w, h);
        MFSetAttributeRatio(vout.p, MF_MT_FRAME_RATE, fps, 1);
        MFSetAttributeRatio(vout.p, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        if (FAILED(writer_->AddStream(vout.p, &video_))) {
            err = hevc ? "This PC has no HEVC encoder (install \"HEVC Video Extensions\" from the Microsoft Store), or choose H.264."
                       : "This PC has no H.264 encoder.";
            return false;
        }
        // RGB32 in, top-down rows (positive stride).
        Com<IMFMediaType> vin;
        MFCreateMediaType(vin.put());
        vin->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        vin->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        vin->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        vin->SetUINT32(MF_MT_DEFAULT_STRIDE, w * 4);
        MFSetAttributeSize(vin.p, MF_MT_FRAME_SIZE, w, h);
        MFSetAttributeRatio(vin.p, MF_MT_FRAME_RATE, fps, 1);
        MFSetAttributeRatio(vin.p, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        if (FAILED(writer_->SetInputMediaType(video_, vin.p, nullptr))) {
            err = "Windows' H.264 encoder refused the picture format.";
            return false;
        }
        const auto* a = spec_.audio;
        if (a && a->frames() > 0) {
            rate_ = a->sampleRate >= 47999 ? 48000u : 44100u;
            Com<IMFMediaType> aout;
            MFCreateMediaType(aout.put());
            aout->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            aout->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
            aout->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
            aout->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, rate_);
            aout->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
            aout->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000);  // 192 kbps (the encoder's highest)
            if (FAILED(writer_->AddStream(aout.p, &audio_))) {
                err = "This PC has no AAC encoder.";
                return false;
            }
            Com<IMFMediaType> ain;
            MFCreateMediaType(ain.put());
            ain->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            ain->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
            ain->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
            ain->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, rate_);
            ain->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
            ain->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
            ain->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, rate_ * 4);
            if (FAILED(writer_->SetInputMediaType(audio_, ain.p, nullptr))) {
                err = "Windows' AAC encoder refused the audio format.";
                return false;
            }
            hasAudio_ = true;
        }
        if (FAILED(writer_->BeginWriting())) {
            err = "Couldn't start writing the video.";
            return false;
        }
        return true;
    }

    bool writeFrame(const juce::Image& frame) override {
        const DWORD bytes = static_cast<DWORD>(spec_.width) * static_cast<DWORD>(spec_.height) * 4;
        Com<IMFMediaBuffer> buf;
        BYTE* dst = nullptr;
        if (FAILED(MFCreateMemoryBuffer(bytes, buf.put())) || FAILED(buf->Lock(&dst, nullptr, nullptr)))
            return fail("Out of memory while making the video.");
        {
            const juce::Image::BitmapData src(frame, juce::Image::BitmapData::readOnly);
            // JUCE ARGB = BGRA bytes = MF RGB32.
            for (int y = 0; y < spec_.height && y < src.height; ++y)
                std::memcpy(dst + static_cast<size_t>(y) * static_cast<size_t>(spec_.width) * 4, src.getLinePointer(y),
                            static_cast<size_t>(std::min(spec_.width, src.width)) * 4);
        }
        buf->Unlock();
        buf->SetCurrentLength(bytes);
        Com<IMFSample> s;
        MFCreateSample(s.put());
        s->AddBuffer(buf.p);
        const LONGLONG dur = 10000000LL / spec_.fps;
        s->SetSampleTime(frames_ * dur);
        s->SetSampleDuration(dur);
        if (FAILED(writer_->WriteSample(video_, s.p))) return fail("The H.264 encoder failed.");
        ++frames_;
        return writeAudioUntil(static_cast<double>(frames_) / spec_.fps);
    }

    bool finish() override {
        if (!writeAudioUntil(1e9)) return false;
        if (FAILED(writer_->Finalize())) return fail("The video couldn't be finished.");
        return true;
    }

private:
    bool fail(const juce::String& e) {
        error = e;
        return false;
    }

    bool writeAudioUntil(double seconds) {
        const auto* a = spec_.audio;
        if (!hasAudio_) return true;
        // Resample-free: the source is rendered at 44.1 or 48 kHz to match.
        const int64_t until = std::min<int64_t>(a->frames(), static_cast<int64_t>(seconds * a->sampleRate));
        const int ch = std::max(1, a->channels);
        while (audioPos_ < until) {
            const int64_t n = std::min<int64_t>(4096, until - audioPos_);
            Com<IMFMediaBuffer> buf;
            BYTE* dst = nullptr;
            if (FAILED(MFCreateMemoryBuffer(static_cast<DWORD>(n * 4), buf.put())) || FAILED(buf->Lock(&dst, nullptr, nullptr)))
                return fail("Out of memory while writing audio.");
            auto* pcm = reinterpret_cast<int16_t*>(dst);
            for (int64_t i = 0; i < n; ++i)
                for (int c = 0; c < 2; ++c) {
                    const float v = a->samples[static_cast<size_t>((audioPos_ + i) * ch + std::min(c, ch - 1))];
                    *pcm++ = static_cast<int16_t>(std::lround(std::clamp(v, -1.f, 1.f) * 32767.f));
                }
            buf->Unlock();
            buf->SetCurrentLength(static_cast<DWORD>(n * 4));
            Com<IMFSample> s;
            MFCreateSample(s.put());
            s->AddBuffer(buf.p);
            s->SetSampleTime(static_cast<LONGLONG>(static_cast<double>(audioPos_) * 1e7 / a->sampleRate));
            s->SetSampleDuration(static_cast<LONGLONG>(static_cast<double>(n) * 1e7 / a->sampleRate));
            if (FAILED(writer_->WriteSample(audio_, s.p))) return fail("The AAC encoder failed.");
            audioPos_ += n;
        }
        return true;
    }

    juce::File file_;
    VideoSpec spec_;
    Com<IMFSinkWriter> writer_;
    DWORD video_ = 0, audio_ = 0;
    UINT32 rate_ = 48000;
    bool hasAudio_ = false, mf_ = false, com_ = false;
    LONGLONG frames_ = 0;
    int64_t audioPos_ = 0;
};

}  // namespace

VideoProbe probeWindowsVideoFile(const juce::File& file) {
    VideoProbe p;
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    if (SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) {
        Com<IMFSourceReader> reader;
        if (SUCCEEDED(MFCreateSourceReaderFromURL(file.getFullPathName().toWideCharPointer(), nullptr, reader.put()))) {
            PROPVARIANT var;
            PropVariantInit(&var);
            if (SUCCEEDED(reader->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &var))) {
                p.seconds = static_cast<double>(var.uhVal.QuadPart) / 1e7;
                PropVariantClear(&var);
            }
            Com<IMFMediaType> vt;
            if (SUCCEEDED(reader->GetNativeMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, vt.put()))) {
                UINT32 w = 0, h = 0;
                MFGetAttributeSize(vt.p, MF_MT_FRAME_SIZE, &w, &h);
                p.width = static_cast<int>(w);
                p.height = static_cast<int>(h);
            }
            Com<IMFMediaType> at;
            p.hasAudio = SUCCEEDED(reader->GetNativeMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), 0, at.put()));
            p.ok = p.width > 0 && p.seconds > 0;
        }
        MFShutdown();
    }
    if (com) CoUninitialize();
    return p;
}

std::unique_ptr<VideoWriter> openWindowsVideoWriter(const juce::File& file, const VideoSpec& spec, juce::String& error) {
    auto w = std::make_unique<WindowsVideoWriter>(file, spec);
    if (!w->open(error)) return nullptr;
    return w;
}

}  // namespace ynotapp
