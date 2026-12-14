// REEL platform encoders for Windows (docs/video.md, stage V4): H.264 and AAC through the system Media Foundation
// encoder transforms (synchronous MFTs: the Microsoft H.264 and AAC encoders). Compiled with the Windows decoder
// when AIVERSE_VIDEO_WINDOWS is defined (CMake option AIVERSE_VIDEO_MEDIA_FOUNDATION, OFF until the device check).
//
// Video: NV12 in, H.264 High profile out as Annex B. SPS/PPS come from MF_MT_MPEG_SEQUENCE_HEADER of the output
// type, or in-band in the first keyframe, and become the avcC (makeAvcC); every sample is rewritten to 4-byte
// length prefixes (lengthPrefixedFromAnnexB). Low-latency mode is asked for, so pictures come out in order.
// Audio: 16-bit PCM in (the only input the AAC encoder takes), raw AAC-LC access units out (MF_MT_AAC_PAYLOAD_TYPE 0).
//
// No GPU twin: device / system codec I/O and plane copies, under the exemption video.platform_codecs (VideoCodecPlatform.h).
#include "../CodecConfig.h"
#include "../VideoCodecPlatform.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mftransform.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace aiverse::video {
namespace {

template <class T> struct Com {
    T* p = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() { reset(); }
    void reset() { if (p) { p->Release(); p = nullptr; } }
    T** put() { reset(); return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

struct MfScope {
    bool com = false, mf = false;
    MfScope() {
        com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
        mf = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    }
    ~MfScope() {
        if (mf) MFShutdown();
        if (com) CoUninitialize();
    }
};

constexpr int64_t k100ns = 10;
constexpr UINT32 kH264ProfileHigh = 100;   // eAVEncH264VProfile_High

bool findEncoder(const GUID& major, const GUID& subtype, Com<IMFTransform>& out) {
    MFT_REGISTER_TYPE_INFO outType{major, subtype};
    IMFActivate** acts = nullptr;
    UINT32 n = 0;
    const GUID category = major == MFMediaType_Video ? MFT_CATEGORY_VIDEO_ENCODER : MFT_CATEGORY_AUDIO_ENCODER;
    if (FAILED(MFTEnumEx(category, MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_LOCALMFT | MFT_ENUM_FLAG_SORTANDFILTER, nullptr, &outType, &acts, &n)))
        return false;
    bool ok = false;
    for (UINT32 i = 0; i < n; ++i) {
        if (!ok && SUCCEEDED(acts[i]->ActivateObject(IID_PPV_ARGS(out.put())))) ok = true;
        acts[i]->Release();
    }
    CoTaskMemFree(acts);
    return ok;
}

bool makeSample(const void* data, size_t size, int64_t ptsUs, int64_t durUs, Com<IMFSample>& s) {
    Com<IMFMediaBuffer> buf;
    if (FAILED(MFCreateSample(s.put())) || FAILED(MFCreateMemoryBuffer(DWORD(size), buf.put()))) return false;
    BYTE* dst = nullptr;
    if (FAILED(buf->Lock(&dst, nullptr, nullptr))) return false;
    std::memcpy(dst, data, size);
    buf->Unlock();
    buf->SetCurrentLength(DWORD(size));
    s->AddBuffer(buf.p);
    s->SetSampleTime(ptsUs * k100ns);
    s->SetSampleDuration(durUs * k100ns);
    return true;
}

// Pulls every finished output sample: `take(bytes, size, sample)`. False on a transform error.
template <class Take> bool pullAll(IMFTransform* t, Take&& take) {
    for (int guard = 0; guard < 1024; ++guard) {
        MFT_OUTPUT_STREAM_INFO si{};
        if (FAILED(t->GetOutputStreamInfo(0, &si))) return false;
        MFT_OUTPUT_DATA_BUFFER ob{};
        Com<IMFSample> sample;
        const bool provides = si.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES);
        if (!provides) {
            Com<IMFMediaBuffer> buf;
            if (FAILED(MFCreateSample(sample.put())) || FAILED(MFCreateMemoryBuffer(si.cbSize ? si.cbSize : 1 << 21, buf.put())) ||
                FAILED(sample->AddBuffer(buf.p))) return false;
            ob.pSample = sample.p;
        }
        DWORD status = 0;
        const HRESULT hr = t->ProcessOutput(0, 1, &ob, &status);
        if (ob.pEvents) ob.pEvents->Release();
        if (provides && ob.pSample) sample.p = ob.pSample;
        if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) return true;
        if (hr == MF_E_TRANSFORM_STREAM_CHANGE) continue;
        if (FAILED(hr)) return false;
        Com<IMFMediaBuffer> buf;
        if (!sample || FAILED(sample->ConvertToContiguousBuffer(buf.put()))) return false;
        BYTE* data = nullptr;
        DWORD len = 0;
        if (FAILED(buf->Lock(&data, nullptr, &len))) return false;
        take(data, size_t(len), sample.p);
        buf->Unlock();
    }
    return true;
}

class WindowsVideoEncoder final : public VideoEncoder {
public:
    std::string_view backend() const override { return "mediafoundation"; }
    Codec codec() const override { return Codec::H264; }
    PixelLayout inputLayout() const override { return PixelLayout::Nv12; }

    bool begin(const VideoEncoderConfig& c) override {
        c_ = c;
        if (!mf_.mf || !findEncoder(MFMediaType_Video, MFVideoFormat_H264, mft_)) return false;
        Com<IMFMediaType> out, in;
        if (FAILED(MFCreateMediaType(out.put())) || FAILED(MFCreateMediaType(in.put()))) return false;
        out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
        out->SetUINT32(MF_MT_AVG_BITRATE, UINT32(std::max(100, c.bitrateKbps)) * 1000);
        MFSetAttributeSize(out.p, MF_MT_FRAME_SIZE, UINT32(c.width), UINT32(c.height));
        MFSetAttributeRatio(out.p, MF_MT_FRAME_RATE, UINT32(std::max(1, c.fpsNum)), UINT32(std::max(1, c.fpsDen)));
        MFSetAttributeRatio(out.p, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        out->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        out->SetUINT32(MF_MT_MPEG2_PROFILE, kH264ProfileHigh);
        out->SetUINT32(MF_MT_MAX_KEYFRAME_SPACING, UINT32(std::max(1, c.keyframeInterval)));
        out->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
        out->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
        if (FAILED(mft_->SetOutputType(0, out.p, 0))) {   // some encoders refuse High: let them choose
            out->DeleteItem(MF_MT_MPEG2_PROFILE);
            if (FAILED(mft_->SetOutputType(0, out.p, 0))) return false;
        }
        in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        in->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        MFSetAttributeSize(in.p, MF_MT_FRAME_SIZE, UINT32(c.width), UINT32(c.height));
        MFSetAttributeRatio(in.p, MF_MT_FRAME_RATE, UINT32(std::max(1, c.fpsNum)), UINT32(std::max(1, c.fpsDen)));
        MFSetAttributeRatio(in.p, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        in->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        if (FAILED(mft_->SetInputType(0, in.p, 0))) return false;
        Com<IMFAttributes> attrs;
        if (SUCCEEDED(mft_->GetAttributes(attrs.put())) && attrs) attrs->SetUINT32(MF_LOW_LATENCY, TRUE);
        Com<IMFMediaType> current;
        if (SUCCEEDED(mft_->GetOutputCurrentType(0, current.put())) && current) {
            UINT32 size = 0;
            if (SUCCEEDED(current->GetBlobSize(MF_MT_MPEG_SEQUENCE_HEADER, &size)) && size) {
                std::vector<uint8_t> header(size);
                if (SUCCEEDED(current->GetBlob(MF_MT_MPEG_SEQUENCE_HEADER, header.data(), size, nullptr)))
                    lengthPrefixedFromAnnexB(header, &ps_);
            }
        }
        mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
        mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
        return true;
    }

    std::vector<uint8_t> codecConfig() const override { return ps_.empty() ? std::vector<uint8_t>{} : makeAvcC(ps_); }

    bool encode(const VideoFrame& frame, std::vector<EncodedSample>& out) override {
        if (frame.layout != PixelLayout::Nv12) {
            VideoFrame copy = frame;
            if (copy.layout != PixelLayout::Rgba8 && !copy.makeRgba()) return false;
            YuvImage y;
            y.colorSpace = {YuvMatrix::Bt709, YuvRange::Limited};
            if (!rgbaToNv12(copy.rgba, copy.width, copy.height, y)) return false;
            copy.yuv = std::move(y);
            copy.layout = PixelLayout::Nv12;
            return encode(copy, out);
        }
        if (frame.width != c_.width || frame.height != c_.height) return false;
        const int w = c_.width, h = c_.height;
        packed_.resize(size_t(w) * size_t(h) * 3 / 2);
        for (int y = 0; y < h; ++y) std::memcpy(&packed_[size_t(y) * size_t(w)], &frame.yuv.y[size_t(y) * size_t(frame.yuv.strideY)], size_t(w));
        uint8_t* uv = packed_.data() + size_t(w) * size_t(h);
        for (int y = 0; y < h / 2; ++y) std::memcpy(uv + size_t(y) * size_t(w), &frame.yuv.u[size_t(y) * size_t(frame.yuv.strideC)], size_t(w));
        const int64_t dur = 1000000LL * std::max(1, c_.fpsDen) / std::max(1, c_.fpsNum);
        Com<IMFSample> s;
        if (!makeSample(packed_.data(), packed_.size(), frame.ptsUs, dur, s)) return false;
        HRESULT hr = mft_->ProcessInput(0, s.p, 0);
        if (hr == MF_E_NOTACCEPTING) {
            if (!pull(out)) return false;
            hr = mft_->ProcessInput(0, s.p, 0);
        }
        return SUCCEEDED(hr) && pull(out);
    }

    bool finish(std::vector<EncodedSample>& out) override {
        mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
        mft_->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);
        return pull(out);
    }

private:
    bool pull(std::vector<EncodedSample>& out) {
        return pullAll(mft_.p, [&](const BYTE* data, size_t size, IMFSample* sample) {
            EncodedSample e;
            e.data = lengthPrefixedFromAnnexB({data, size}, ps_.empty() ? &ps_ : nullptr);
            if (e.data.empty()) return;
            LONGLONG t = 0, d = 0;
            UINT64 dts = 0;
            sample->GetSampleTime(&t);
            sample->GetSampleDuration(&d);
            e.ptsUs = t / k100ns;
            e.dtsUs = SUCCEEDED(sample->GetUINT64(MFSampleExtension_DecodeTimestamp, &dts)) ? int64_t(dts) / k100ns : e.ptsUs;
            e.durationUs = d / k100ns;
            UINT32 clean = 0;
            e.sync = SUCCEEDED(sample->GetUINT32(MFSampleExtension_CleanPoint, &clean)) && clean;
            out.push_back(std::move(e));
        });
    }

    MfScope mf_;
    Com<IMFTransform> mft_;
    VideoEncoderConfig c_{};
    ParameterSets ps_;
    std::vector<uint8_t> packed_;
};

class WindowsAudioEncoder final : public AudioEncoder {
public:
    std::string_view backend() const override { return "mediafoundation"; }
    Codec codec() const override { return Codec::Aac; }

    bool begin(uint32_t rate, uint16_t ch) override {
        rate_ = rate; channels_ = ch;
        if (!mf_.mf || !findEncoder(MFMediaType_Audio, MFAudioFormat_AAC, mft_)) return false;
        Com<IMFMediaType> out, in;
        if (FAILED(MFCreateMediaType(out.put())) || FAILED(MFCreateMediaType(in.put()))) return false;
        out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        out->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
        out->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        out->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, rate);
        out->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, ch);
        out->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, ch > 1 ? 20000 : 12000);   // 160 / 96 kbit/s
        out->SetUINT32(MF_MT_AAC_PAYLOAD_TYPE, 0);   // raw access units
        if (FAILED(mft_->SetOutputType(0, out.p, 0))) return false;
        in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        in->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
        in->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        in->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, rate);
        in->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, ch);
        in->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 2u * ch);
        in->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 2u * ch * rate);
        if (FAILED(mft_->SetInputType(0, in.p, 0))) return false;
        mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
        mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
        return true;
    }

    std::vector<uint8_t> codecConfig() const override { return makeAudioSpecificConfig(2, int(rate_), int(channels_)); }

    bool encode(std::span<const float> in, std::vector<EncodedSample>& out) override {
        if (!channels_ || in.size() % channels_) return false;
        if (in.empty()) return true;
        pcm_.resize(in.size());
        for (size_t i = 0; i < in.size(); ++i) pcm_[i] = int16_t(std::lround(std::clamp(in[i], -1.f, 1.f) * 32767.f));
        const int64_t pts = int64_t(framesIn_) * 1000000 / int64_t(rate_);
        const int64_t dur = int64_t(in.size() / channels_) * 1000000 / int64_t(rate_);
        framesIn_ += in.size() / channels_;
        Com<IMFSample> s;
        if (!makeSample(pcm_.data(), pcm_.size() * 2, pts, dur, s)) return false;
        HRESULT hr = mft_->ProcessInput(0, s.p, 0);
        if (hr == MF_E_NOTACCEPTING) {
            if (!pull(out)) return false;
            hr = mft_->ProcessInput(0, s.p, 0);
        }
        return SUCCEEDED(hr) && pull(out);
    }

    bool finish(std::vector<EncodedSample>& out) override {
        mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
        mft_->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);
        return pull(out);
    }

private:
    bool pull(std::vector<EncodedSample>& out) {
        return pullAll(mft_.p, [&](const BYTE* data, size_t size, IMFSample* sample) {
            EncodedSample e;
            e.data.assign(data, data + size);
            LONGLONG t = 0;
            sample->GetSampleTime(&t);
            e.ptsUs = e.dtsUs = t / k100ns;
            e.durationUs = 1024LL * 1000000 / int64_t(rate_);
            out.push_back(std::move(e));
        });
    }

    MfScope mf_;
    Com<IMFTransform> mft_;
    uint32_t rate_ = 0;
    uint16_t channels_ = 0;
    std::vector<int16_t> pcm_;
    uint64_t framesIn_ = 0;
};

} // namespace

std::unique_ptr<VideoEncoder> windowsVideoEncoder(Codec c) {
    if (c != Codec::H264 && c != Codec::Unknown) return nullptr;
    return std::make_unique<WindowsVideoEncoder>();
}

std::unique_ptr<AudioEncoder> windowsAudioEncoder(Codec c) {
    if (c != Codec::Aac && c != Codec::Unknown) return nullptr;
    return std::make_unique<WindowsAudioEncoder>();
}

} // namespace aiverse::video
