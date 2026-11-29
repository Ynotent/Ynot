#include "MovieReader.h"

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

#include <algorithm>
#include <cstring>

namespace ynotapp {
namespace {

template <typename T>
struct Com {
    T* p = nullptr;
    ~Com() { reset(); }
    void reset() {
        if (p) p->Release();
        p = nullptr;
    }
    T** put() {
        reset();
        return &p;
    }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

class WindowsMovieReader : public MovieReader {
public:
    ~WindowsMovieReader() override {
        reader_.reset();
        if (mf_) MFShutdown();
        if (com_) CoUninitialize();
    }

    bool open(const juce::File& f, juce::String& err) {
        com_ = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        mf_ = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
        path_ = f.getFullPathName().toWideCharPointer();
        if (!mf_ || !makeReader(err)) return false;
        Com<IMFMediaType> type;
        reader_->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), type.put());
        UINT32 w = 0, h = 0, num = 30, den = 1;
        MFGetAttributeSize(type.p, MF_MT_FRAME_SIZE, &w, &h);
        MFGetAttributeRatio(type.p, MF_MT_FRAME_RATE, &num, &den);
        width = static_cast<int>(w);
        height = static_cast<int>(h);
        fps = den ? static_cast<double>(num) / den : 30;
        PROPVARIANT var;
        PropVariantInit(&var);
        if (SUCCEEDED(reader_->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &var))) {
            duration = static_cast<double>(var.uhVal.QuadPart) / 1e7;
            PropVariantClear(&var);
        }
        if (width <= 0 || height <= 0) {
            err = "This PC can't decode this video's codec.";
            return false;
        }
        return true;
    }

    bool frameAt(double t, juce::Image& out) override {
        t = std::clamp(t, 0.0, std::max(0.0, duration - 0.001));
        if (t + 1e-4 < currentTime_ - 1.0 / fps || t > currentTime_ + 2.0 || !started_) seek(std::max(0.0, t - 0.05));
        while (true) {
            if (havePending_ && pendingTime_ > t + 1e-4) break;
            if (havePending_) {
                current_ = pending_;
                currentTime_ = pendingTime_;
                hasCurrent_ = true;
                havePending_ = false;
            }
            DWORD flags = 0;
            LONGLONG ts = 0;
            Com<IMFSample> sample;
            if (FAILED(reader_->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), 0, nullptr, &flags, &ts,
                                           sample.put())) ||
                (flags & MF_SOURCE_READERF_ENDOFSTREAM))
                break;
            if (!sample) continue;
            pendingTime_ = static_cast<double>(ts) / 1e7;
            if (!copyFrame(sample.p, pending_)) continue;
            havePending_ = true;
        }
        if (havePending_ && pendingTime_ <= t + 1e-4) {
            current_ = pending_;
            currentTime_ = pendingTime_;
            hasCurrent_ = true;
            havePending_ = false;
        }
        if (!hasCurrent_ && havePending_) {
            current_ = pending_;
            hasCurrent_ = true;
        }
        if (!hasCurrent_) return false;
        out = current_;
        return true;
    }

    ynot::AudioBuffer readAudio(double maxSeconds) override {
        ynot::AudioBuffer a;
        a.sampleRate = 48000;
        a.channels = 2;
        Com<IMFSourceReader> r;
        if (FAILED(MFCreateSourceReaderFromURL(path_.c_str(), nullptr, r.put()))) return a;
        Com<IMFMediaType> want;
        MFCreateMediaType(want.put());
        want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        want->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_Float);
        want->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, 48000);
        want->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
        if (FAILED(r->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), nullptr, want.p))) return a;
        const auto maxFrames = static_cast<size_t>(maxSeconds * 48000);
        while (a.samples.size() / 2 < maxFrames) {
            DWORD flags = 0;
            Com<IMFSample> s;
            if (FAILED(r->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), 0, nullptr, &flags, nullptr, s.put())) ||
                (flags & MF_SOURCE_READERF_ENDOFSTREAM))
                break;
            if (!s) continue;
            Com<IMFMediaBuffer> buf;
            if (FAILED(s->ConvertToContiguousBuffer(buf.put()))) break;
            BYTE* data = nullptr;
            DWORD len = 0;
            buf->Lock(&data, nullptr, &len);
            const size_t old = a.samples.size();
            a.samples.resize(old + len / sizeof(float));
            std::memcpy(a.samples.data() + old, data, len);
            buf->Unlock();
        }
        if (a.samples.size() / 2 > maxFrames) a.samples.resize(maxFrames * 2);
        return a;
    }

private:
    bool makeReader(juce::String& err) {
        Com<IMFAttributes> attrs;
        MFCreateAttributes(attrs.put(), 2);
        attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);  // converts any codec's output to RGB
        attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
        if (FAILED(MFCreateSourceReaderFromURL(path_.c_str(), attrs.p, reader_.put()))) {
            err = "This PC can't open this video.";
            return false;
        }
        Com<IMFMediaType> want;
        MFCreateMediaType(want.put());
        want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        want->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        if (FAILED(reader_->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, want.p))) {
            err = "This PC has no decoder for this video's codec (for HEVC, install \"HEVC Video Extensions\").";
            return false;
        }
        return true;
    }

    void seek(double t) {
        PROPVARIANT var;
        PropVariantInit(&var);
        var.vt = VT_I8;
        var.hVal.QuadPart = static_cast<LONGLONG>(t * 1e7);
        reader_->SetCurrentPosition(GUID_NULL, var);
        PropVariantClear(&var);
        started_ = true;
        hasCurrent_ = havePending_ = false;
        currentTime_ = t;
    }

    bool copyFrame(IMFSample* sample, juce::Image& dst) {
        Com<IMFMediaBuffer> buf;
        if (FAILED(sample->ConvertToContiguousBuffer(buf.put()))) return false;
        Com<IMF2DBuffer> buf2d;
        BYTE* scan0 = nullptr;
        LONG pitch = 0;
        BYTE* data = nullptr;
        bool locked2d = false;
        if (SUCCEEDED(buf->QueryInterface(IID_PPV_ARGS(buf2d.put()))) && SUCCEEDED(buf2d->Lock2D(&scan0, &pitch))) {
            locked2d = true;
        } else {
            DWORD len = 0;
            if (FAILED(buf->Lock(&data, nullptr, &len))) return false;
            scan0 = data;
            pitch = width * 4;
        }
        juce::Image img(juce::Image::ARGB, width, height, false, juce::SoftwareImageType());
        {
            juce::Image::BitmapData bd(img, juce::Image::BitmapData::writeOnly);
            for (int y = 0; y < height; ++y) {
                auto* row = bd.getLinePointer(y);
                std::memcpy(row, scan0 + static_cast<ptrdiff_t>(y) * pitch, static_cast<size_t>(width) * 4);
                for (int x = 0; x < width; ++x) row[x * 4 + 3] = 255;
            }
        }
        if (locked2d) buf2d->Unlock2D();
        else buf->Unlock();
        dst = img;
        return true;
    }

    std::wstring path_;
    Com<IMFSourceReader> reader_;
    bool mf_ = false, com_ = false, started_ = false;
    juce::Image current_, pending_;
    double currentTime_ = 0, pendingTime_ = 0;
    bool hasCurrent_ = false, havePending_ = false;
};

}  // namespace

std::unique_ptr<MovieReader> openWindowsMovie(const juce::File& file, juce::String& error) {
    auto r = std::make_unique<WindowsMovieReader>();
    if (!r->open(file, error)) return nullptr;
    return r;
}

}  // namespace ynotapp
