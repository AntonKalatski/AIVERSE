// REEL platform backend for macOS / iOS (docs/video.md, stage V3): H.264 / HEVC through VideoToolbox and AAC
// through AudioToolbox. C APIs only (no Objective-C), compiled when AIVERSE_VIDEO_APPLE is defined (CMake).
//
// Video: the avcC / hvcC parameter sets become a CMVideoFormatDescription; samples go to a VTDecompressionSession
// in their MP4 (length-prefixed) form and come back as NV12 CVPixelBuffers (VideoToolbox converts 10-bit streams).
// Decoding is synchronous: the output callback runs inside VTDecompressionSessionDecodeFrame. Frames come in
// decode order; VideoPlayer orders them by pts. An invalidated session (iOS app sent to the background) is rebuilt
// and the decoder waits for the next sync sample.
//
// Audio: AudioConverter with the AudioSpecificConfig wrapped as an esds magic cookie, output float32 interleaved.
//
// No GPU twin: device / system codec I/O and plane copies, under the exemption video.platform_codecs (VideoCodecPlatform.h).
#include "../CodecConfig.h"
#include "../VideoCodecPlatform.h"

#include <AudioToolbox/AudioToolbox.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreMedia/CoreMedia.h>
#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>

#include <cstring>

namespace aiverse::video {
namespace {

constexpr int64_t kMicro = 1000000;

CFDictionaryRef pixelBufferAttributes(bool fullRange) {
    const int32_t format = fullRange ? int32_t(kCVPixelFormatType_420YpCbCr8BiPlanarFullRange)
                                     : int32_t(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange);
    CFNumberRef number = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &format);
    const void* keys[] = {kCVPixelBufferPixelFormatTypeKey};
    const void* values[] = {number};
    CFDictionaryRef dict = CFDictionaryCreate(kCFAllocatorDefault, keys, values, 1, &kCFTypeDictionaryKeyCallBacks,
                                              &kCFTypeDictionaryValueCallBacks);
    CFRelease(number);
    return dict;
}

class AppleVideoDecoder final : public VideoDecoder {
public:
    ~AppleVideoDecoder() override { close(); }

    bool open(const Track& t) {
        hevc_ = t.codec == Codec::Hevc;
        if (!(hevc_ ? parseHvcC(t.codecConfig, ps_) : parseAvcC(t.codecConfig, ps_)) || ps_.empty()) return false;
        SpsInfo sps;
        if (hevc_ ? parseHevcSps(ps_.sps[0], sps) : parseH264Sps(ps_.sps[0], sps)) cs_ = colorSpaceFor(sps);
        std::vector<const uint8_t*> ptrs;
        std::vector<size_t> sizes;
        auto add = [&](const std::vector<Nal>& v) { for (const auto& n : v) { ptrs.push_back(n.data()); sizes.push_back(n.size()); } };
        if (hevc_) add(ps_.vps);
        add(ps_.sps);
        add(ps_.pps);
        OSStatus st;
        if (hevc_) {
            if (__builtin_available(macOS 10.13, iOS 11.0, *))
                st = CMVideoFormatDescriptionCreateFromHEVCParameterSets(kCFAllocatorDefault, ptrs.size(), ptrs.data(), sizes.data(),
                                                                         ps_.nalLengthSize, nullptr, &format_);
            else return false;
        } else {
            st = CMVideoFormatDescriptionCreateFromH264ParameterSets(kCFAllocatorDefault, ptrs.size(), ptrs.data(), sizes.data(),
                                                                     ps_.nalLengthSize, &format_);
        }
        if (st != noErr || !format_) return false;
        return createSession();
    }

    std::string_view backend() const override { return "videotoolbox"; }

    bool decode(std::span<const uint8_t> sample, int64_t ptsUs, int64_t durationUs, std::vector<VideoFrame>& out) override {
        if (!session_ && !createSession()) return false;
        if (waitSync_) {
            if (!isKeyframeSample(sample, ps_.nalLengthSize, hevc_)) return true;   // skipped until the next sync sample
            waitSync_ = false;
        }
        CMBlockBufferRef block = nullptr;
        if (CMBlockBufferCreateWithMemoryBlock(kCFAllocatorDefault, nullptr, sample.size(), kCFAllocatorDefault, nullptr, 0,
                                               sample.size(), kCMBlockBufferAssureMemoryNowFlag, &block) != noErr) return false;
        CMBlockBufferReplaceDataBytes(sample.data(), block, 0, sample.size());
        CMSampleTimingInfo timing{CMTimeMake(durationUs, int32_t(kMicro)), CMTimeMake(ptsUs, int32_t(kMicro)), kCMTimeInvalid};
        const size_t size = sample.size();
        CMSampleBufferRef buffer = nullptr;
        const OSStatus made = CMSampleBufferCreateReady(kCFAllocatorDefault, block, format_, 1, 1, &timing, 1, &size, &buffer);
        CFRelease(block);
        if (made != noErr) return false;
        out_ = &out;
        failed_ = false;
        VTDecodeInfoFlags info = 0;
        OSStatus st = VTDecompressionSessionDecodeFrame(session_, buffer, 0, nullptr, &info);
        if (st == kVTInvalidSessionErr) {   // iOS: the session dies when the app goes to the background
            destroySession();
            waitSync_ = true;
            st = noErr;
        }
        CFRelease(buffer);
        out_ = nullptr;
        return st == noErr && !failed_;
    }

    void flush(std::vector<VideoFrame>& out) override {
        if (!session_) return;
        out_ = &out;
        VTDecompressionSessionFinishDelayedFrames(session_);
        VTDecompressionSessionWaitForAsynchronousFrames(session_);
        out_ = nullptr;
    }

    void reset() override {
        if (session_) VTDecompressionSessionWaitForAsynchronousFrames(session_);   // out_ is null: late frames are dropped
        waitSync_ = false;
    }

private:
    bool createSession() {
        VTDecompressionOutputCallbackRecord cb{&AppleVideoDecoder::onFrame, this};
        CFDictionaryRef attrs = pixelBufferAttributes(cs_.range == YuvRange::Full);
        const OSStatus st = VTDecompressionSessionCreate(kCFAllocatorDefault, format_, nullptr, attrs, &cb, &session_);
        CFRelease(attrs);
        return st == noErr && session_;
    }
    void destroySession() {
        if (!session_) return;
        VTDecompressionSessionInvalidate(session_);
        CFRelease(session_);
        session_ = nullptr;
    }
    void close() {
        destroySession();
        if (format_) { CFRelease(format_); format_ = nullptr; }
    }

    static void onFrame(void* self, void*, OSStatus status, VTDecodeInfoFlags flags, CVImageBufferRef image, CMTime pts, CMTime duration) {
        auto* d = static_cast<AppleVideoDecoder*>(self);
        if (status != noErr) { d->failed_ = true; return; }
        if (!image || (flags & kVTDecodeInfo_FrameDropped) || !d->out_) return;
        CVPixelBufferRef pb = image;
        if (CVPixelBufferLockBaseAddress(pb, kCVPixelBufferLock_ReadOnly) != kCVReturnSuccess) { d->failed_ = true; return; }
        const OSType fmt = CVPixelBufferGetPixelFormatType(pb);
        const int w = int(CVPixelBufferGetWidth(pb)), h = int(CVPixelBufferGetHeight(pb));
        YuvColorSpace cs = d->cs_;
        const int64_t us = CMTIME_IS_VALID(pts) ? CMTimeConvertScale(pts, int32_t(kMicro), kCMTimeRoundingMethod_RoundHalfAwayFromZero).value : 0;
        const auto* y = static_cast<const uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(pb, 0));
        const auto* uv = static_cast<const uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(pb, 1));
        const size_t ys = CVPixelBufferGetBytesPerRowOfPlane(pb, 0), uvs = CVPixelBufferGetBytesPerRowOfPlane(pb, 1);
        bool ok = y && uv && w > 0 && h > 0;
        if (ok && (fmt == kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange || fmt == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange)) {
            cs.range = fmt == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange ? YuvRange::Full : YuvRange::Limited;
            d->out_->push_back(nv12Frame(w, h, cs, y, ys, uv, uvs, us));
        } else if (ok && (fmt == kCVPixelFormatType_420YpCbCr10BiPlanarVideoRange || fmt == kCVPixelFormatType_420YpCbCr10BiPlanarFullRange)) {
            cs.range = fmt == kCVPixelFormatType_420YpCbCr10BiPlanarFullRange ? YuvRange::Full : YuvRange::Limited;
            d->out_->push_back(p010Frame(w, h, cs, y, ys, uv, uvs, us));
        } else {
            ok = false;
        }
        if (ok && CMTIME_IS_VALID(duration))
            d->out_->back().durationUs = CMTimeConvertScale(duration, int32_t(kMicro), kCMTimeRoundingMethod_RoundHalfAwayFromZero).value;
        CVPixelBufferUnlockBaseAddress(pb, kCVPixelBufferLock_ReadOnly);
        if (!ok) d->failed_ = true;
    }

    bool hevc_ = false;
    ParameterSets ps_;
    YuvColorSpace cs_{};
    CMVideoFormatDescriptionRef format_ = nullptr;
    VTDecompressionSessionRef session_ = nullptr;
    std::vector<VideoFrame>* out_ = nullptr;
    bool failed_ = false;
    bool waitSync_ = false;
};

class AppleAudioDecoder final : public AudioDecoder {
public:
    ~AppleAudioDecoder() override { if (conv_) AudioConverterDispose(conv_); }

    bool open(const Track& t) {
        AacConfig aac;
        if (!parseAudioSpecificConfig(t.codecConfig, aac)) return false;
        cookie_ = esdsDescriptor(t.codecConfig);
        AudioStreamBasicDescription in{};
        in.mFormatID = kAudioFormatMPEG4AAC;
        UInt32 size = sizeof(in);
        if (AudioFormatGetProperty(kAudioFormatProperty_FormatInfo, UInt32(cookie_.size()), cookie_.data(), &size, &in) != noErr) {
            in = {};
            in.mFormatID = kAudioFormatMPEG4AAC;
            in.mSampleRate = aac.sampleRate;
            in.mChannelsPerFrame = UInt32(aac.channels);
            in.mFramesPerPacket = 1024;
        }
        // The core layer may report half the rate for HE-AAC: the output follows the AudioSpecificConfig.
        if (aac.sampleRate > 0) in.mSampleRate = aac.sampleRate;
        if (in.mChannelsPerFrame == 0) in.mChannelsPerFrame = UInt32(aac.channels > 0 ? aac.channels : t.channels);
        if (in.mChannelsPerFrame == 0) return false;
        channels_ = uint16_t(in.mChannelsPerFrame);
        rate_ = uint32_t(in.mSampleRate);
        AudioStreamBasicDescription pcm{};
        pcm.mFormatID = kAudioFormatLinearPCM;
        pcm.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
        pcm.mSampleRate = in.mSampleRate;
        pcm.mChannelsPerFrame = in.mChannelsPerFrame;
        pcm.mBitsPerChannel = 32;
        pcm.mBytesPerFrame = pcm.mBytesPerPacket = 4 * in.mChannelsPerFrame;
        pcm.mFramesPerPacket = 1;
        if (AudioConverterNew(&in, &pcm, &conv_) != noErr) { conv_ = nullptr; return false; }
        AudioConverterSetProperty(conv_, kAudioConverterDecompressionMagicCookie, UInt32(cookie_.size()), cookie_.data());
        return true;
    }

    std::string_view backend() const override { return "audiotoolbox"; }

    bool decode(std::span<const uint8_t> sample, int64_t ptsUs, std::vector<AudioBlock>& out) override {
        packet_ = sample;
        packetDesc_ = AudioStreamPacketDescription{0, 0, UInt32(sample.size())};
        AudioBlock block;
        block.ptsUs = ptsUs;
        block.sampleRate = rate_;
        block.channels = channels_;
        constexpr UInt32 kChunk = 4096;   // frames per call (AAC-LC 1024, HE-AAC 2048 per packet)
        for (int guard = 0; guard < 8; ++guard) {
            const size_t at = block.samples.size();
            block.samples.resize(at + size_t(kChunk) * channels_);
            AudioBufferList list{};
            list.mNumberBuffers = 1;
            list.mBuffers[0].mNumberChannels = channels_;
            list.mBuffers[0].mDataByteSize = UInt32(kChunk * channels_ * sizeof(float));
            list.mBuffers[0].mData = block.samples.data() + at;
            UInt32 frames = kChunk;
            const OSStatus st = AudioConverterFillComplexBuffer(conv_, &AppleAudioDecoder::feed, this, &frames, &list, nullptr);
            block.samples.resize(at + size_t(frames) * channels_);
            if (st != noErr && st != kNoMoreData) return false;
            if (st == kNoMoreData || frames == 0) break;
        }
        if (!block.samples.empty()) out.push_back(std::move(block));
        return true;
    }

    void reset() override { if (conv_) AudioConverterReset(conv_); }

private:
    static constexpr OSStatus kNoMoreData = 0x7265656c;   // "reel": input proc status, this packet is consumed

    static OSStatus feed(AudioConverterRef, UInt32* packets, AudioBufferList* data, AudioStreamPacketDescription** desc, void* self) {
        auto* d = static_cast<AppleAudioDecoder*>(self);
        if (d->packet_.empty()) { *packets = 0; return kNoMoreData; }
        data->mNumberBuffers = 1;
        data->mBuffers[0].mNumberChannels = d->channels_;
        data->mBuffers[0].mDataByteSize = UInt32(d->packet_.size());
        data->mBuffers[0].mData = const_cast<uint8_t*>(d->packet_.data());
        if (desc) *desc = &d->packetDesc_;
        *packets = 1;
        d->packet_ = {};
        return noErr;
    }

    AudioConverterRef conv_ = nullptr;
    std::vector<uint8_t> cookie_;
    std::span<const uint8_t> packet_;
    AudioStreamPacketDescription packetDesc_{};
    uint16_t channels_ = 0;
    uint32_t rate_ = 0;
};

} // namespace

std::unique_ptr<VideoDecoder> appleVideoDecoder(const Track& track) {
    if (track.codec != Codec::H264 && track.codec != Codec::Hevc) return nullptr;
    auto d = std::make_unique<AppleVideoDecoder>();
    if (!d->open(track)) return nullptr;
    return d;
}

std::unique_ptr<AudioDecoder> appleAudioDecoder(const Track& track) {
    if (track.codec != Codec::Aac) return nullptr;
    auto d = std::make_unique<AppleAudioDecoder>();
    if (!d->open(track)) return nullptr;
    return d;
}

} // namespace aiverse::video
