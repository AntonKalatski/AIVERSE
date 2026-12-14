// REEL platform encoders for macOS / iOS (docs/video.md, stage V4): H.264 through a VTCompressionSession and AAC
// through an AudioConverter. C APIs only (no Objective-C), compiled when AIVERSE_VIDEO_APPLE is defined (CMake).
//
// Video: NV12 (video range, BT.709 tags) CVPixelBuffers from the session's pool, real-time mode, High profile, no
// frame reordering (decode order = presentation order). The session is asynchronous: its output callback runs on a
// VideoToolbox thread and queues the samples; collect() hands them over, inFlight() counts pictures not yet
// returned, finish() completes all frames (synchronous) and drains. SPS/PPS come from the first sample's format
// description and become the avcC (makeAvcC); samples are already length-prefixed (4 bytes).
//
// Audio: float32 interleaved in, AAC-LC out, one 1024-frame packet per call. AudioSpecificConfig from
// makeAudioSpecificConfig (AAC-LC, the clip's rate and channels).
//
// No GPU twin: device / system codec I/O and plane copies, under the exemption video.platform_codecs (VideoCodecPlatform.h).
#include "../CodecConfig.h"
#include "../VideoCodecPlatform.h"

#include <AudioToolbox/AudioToolbox.h>
#include <CoreFoundation/CoreFoundation.h>
#include <CoreMedia/CoreMedia.h>
#include <CoreVideo/CoreVideo.h>
#include <VideoToolbox/VideoToolbox.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <mutex>

namespace aiverse::video {
namespace {

constexpr int32_t kMicro = 1000000;

void setInt(VTCompressionSessionRef s, CFStringRef key, int32_t v) {
    CFNumberRef n = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &v);
    VTSessionSetProperty(s, key, n);
    CFRelease(n);
}

CFDictionaryRef sourceAttributes(int w, int h) {
    const int32_t format = int32_t(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange), width = w, height = h;
    CFNumberRef f = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &format);
    CFNumberRef cw = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &width);
    CFNumberRef ch = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt32Type, &height);
    CFDictionaryRef empty = CFDictionaryCreate(kCFAllocatorDefault, nullptr, nullptr, 0, &kCFTypeDictionaryKeyCallBacks,
                                               &kCFTypeDictionaryValueCallBacks);
    const void* keys[] = {kCVPixelBufferPixelFormatTypeKey, kCVPixelBufferWidthKey, kCVPixelBufferHeightKey, kCVPixelBufferIOSurfacePropertiesKey};
    const void* values[] = {f, cw, ch, empty};
    CFDictionaryRef dict = CFDictionaryCreate(kCFAllocatorDefault, keys, values, 4, &kCFTypeDictionaryKeyCallBacks,
                                              &kCFTypeDictionaryValueCallBacks);
    CFRelease(f); CFRelease(cw); CFRelease(ch); CFRelease(empty);
    return dict;
}

class AppleVideoEncoder final : public VideoEncoder {
public:
    ~AppleVideoEncoder() override { close(); }
    std::string_view backend() const override { return "videotoolbox"; }
    Codec codec() const override { return Codec::H264; }
    PixelLayout inputLayout() const override { return PixelLayout::Nv12; }

    bool begin(const VideoEncoderConfig& c) override {
        close();
        c_ = c;
        CFDictionaryRef attrs = sourceAttributes(c.width, c.height);
        const OSStatus st = VTCompressionSessionCreate(kCFAllocatorDefault, c.width, c.height, kCMVideoCodecType_H264, nullptr, attrs,
                                                       nullptr, &AppleVideoEncoder::output, this, &session_);
        CFRelease(attrs);
        if (st != noErr || !session_) { session_ = nullptr; return false; }
        VTSessionSetProperty(session_, kVTCompressionPropertyKey_RealTime, kCFBooleanTrue);
        VTSessionSetProperty(session_, kVTCompressionPropertyKey_AllowFrameReordering, kCFBooleanFalse);
        VTSessionSetProperty(session_, kVTCompressionPropertyKey_ProfileLevel, kVTProfileLevel_H264_High_AutoLevel);
        setInt(session_, kVTCompressionPropertyKey_AverageBitRate, std::max(100, c.bitrateKbps) * 1000);
        setInt(session_, kVTCompressionPropertyKey_MaxKeyFrameInterval, std::max(1, c.keyframeInterval));
        {   // also by time: a game drawing fewer frames than fps still gets a key picture every interval/fps seconds
            const double seconds = double(std::max(1, c.keyframeInterval)) * std::max(1, c.fpsDen) / std::max(1, c.fpsNum);
            CFNumberRef d = CFNumberCreate(kCFAllocatorDefault, kCFNumberDoubleType, &seconds);
            VTSessionSetProperty(session_, kVTCompressionPropertyKey_MaxKeyFrameIntervalDuration, d);
            CFRelease(d);
        }
        setInt(session_, kVTCompressionPropertyKey_ExpectedFrameRate, std::max(1, c.fpsNum / std::max(1, c.fpsDen)));
        VTSessionSetProperty(session_, kVTCompressionPropertyKey_ColorPrimaries, kCVImageBufferColorPrimaries_ITU_R_709_2);
        VTSessionSetProperty(session_, kVTCompressionPropertyKey_TransferFunction, kCVImageBufferTransferFunction_ITU_R_709_2);
        VTSessionSetProperty(session_, kVTCompressionPropertyKey_YCbCrMatrix, kCVImageBufferYCbCrMatrix_ITU_R_709_2);
        if (VTCompressionSessionPrepareToEncodeFrames(session_) != noErr) { close(); return false; }
        return true;
    }

    std::vector<uint8_t> codecConfig() const override {
        std::lock_guard<std::mutex> l(mu_);
        return ps_.empty() ? std::vector<uint8_t>{} : makeAvcC(ps_);
    }

    bool encode(const VideoFrame& frame, std::vector<EncodedSample>& out) override {
        collect(out);
        if (!session_ || failed_) return false;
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
        CVPixelBufferRef pb = nullptr;
        CVPixelBufferPoolRef pool = VTCompressionSessionGetPixelBufferPool(session_);
        if (!pool || CVPixelBufferPoolCreatePixelBuffer(kCFAllocatorDefault, pool, &pb) != kCVReturnSuccess || !pb) return false;
        CVPixelBufferLockBaseAddress(pb, 0);
        auto* yDst = static_cast<uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(pb, 0));
        auto* uvDst = static_cast<uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(pb, 1));
        const size_t yStride = CVPixelBufferGetBytesPerRowOfPlane(pb, 0), uvStride = CVPixelBufferGetBytesPerRowOfPlane(pb, 1);
        const YuvImage& yuv = frame.yuv;
        for (int y = 0; y < c_.height; ++y) std::memcpy(yDst + size_t(y) * yStride, &yuv.y[size_t(y) * size_t(yuv.strideY)], size_t(c_.width));
        for (int y = 0; y < chromaHeight(c_.height); ++y)
            std::memcpy(uvDst + size_t(y) * uvStride, &yuv.u[size_t(y) * size_t(yuv.strideC)], size_t(2 * chromaWidth(c_.width)));
        CVPixelBufferUnlockBaseAddress(pb, 0);
        CVBufferSetAttachment(pb, kCVImageBufferColorPrimariesKey, kCVImageBufferColorPrimaries_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
        CVBufferSetAttachment(pb, kCVImageBufferTransferFunctionKey, kCVImageBufferTransferFunction_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
        CVBufferSetAttachment(pb, kCVImageBufferYCbCrMatrixKey, kCVImageBufferYCbCrMatrix_ITU_R_709_2, kCVAttachmentMode_ShouldPropagate);
        const int64_t dur = int64_t(kMicro) * std::max(1, c_.fpsDen) / std::max(1, c_.fpsNum);
        ++submitted_;
        const OSStatus st = VTCompressionSessionEncodeFrame(session_, pb, CMTimeMake(frame.ptsUs, kMicro), CMTimeMake(dur, kMicro),
                                                            nullptr, nullptr, nullptr);
        CVPixelBufferRelease(pb);
        if (st != noErr) { --submitted_; return false; }
        return true;
    }

    size_t inFlight() const override { return size_t(std::max<int64_t>(0, submitted_ - returned_.load())); }

    void collect(std::vector<EncodedSample>& out) override {
        std::lock_guard<std::mutex> l(mu_);
        for (auto& s : ready_) out.push_back(std::move(s));
        ready_.clear();
    }

    bool finish(std::vector<EncodedSample>& out) override {
        if (session_) VTCompressionSessionCompleteFrames(session_, kCMTimeInvalid);   // all callbacks have run
        collect(out);
        return !failed_;
    }

private:
    void close() {
        if (session_) {
            VTCompressionSessionCompleteFrames(session_, kCMTimeInvalid);
            VTCompressionSessionInvalidate(session_);
            CFRelease(session_);
            session_ = nullptr;
        }
    }

    static void output(void* self, void*, OSStatus status, VTEncodeInfoFlags flags, CMSampleBufferRef sb) {
        auto* e = static_cast<AppleVideoEncoder*>(self);
        e->take(status, flags, sb);
        e->returned_.fetch_add(1);
    }

    void take(OSStatus status, VTEncodeInfoFlags flags, CMSampleBufferRef sb) {
        if (status != noErr) { failed_ = true; return; }
        if (!sb || (flags & kVTEncodeInfo_FrameDropped)) return;   // the previous picture stays on screen longer
        EncodedSample s;
        CFArrayRef att = CMSampleBufferGetSampleAttachmentsArray(sb, false);
        s.sync = true;
        if (att && CFArrayGetCount(att) > 0) {
            auto dict = static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(att, 0));
            CFBooleanRef notSync = nullptr;
            if (CFDictionaryGetValueIfPresent(dict, kCMSampleAttachmentKey_NotSync, reinterpret_cast<const void**>(&notSync)))
                s.sync = !(notSync && CFBooleanGetValue(notSync));
        }
        const CMTime pts = CMSampleBufferGetPresentationTimeStamp(sb), dts = CMSampleBufferGetDecodeTimeStamp(sb);
        const CMTime dur = CMSampleBufferGetDuration(sb);
        s.ptsUs = CMTIME_IS_VALID(pts) ? CMTimeConvertScale(pts, kMicro, kCMTimeRoundingMethod_RoundHalfAwayFromZero).value : 0;
        s.dtsUs = CMTIME_IS_VALID(dts) ? CMTimeConvertScale(dts, kMicro, kCMTimeRoundingMethod_RoundHalfAwayFromZero).value : s.ptsUs;
        s.durationUs = CMTIME_IS_VALID(dur) ? CMTimeConvertScale(dur, kMicro, kCMTimeRoundingMethod_RoundHalfAwayFromZero).value : 0;
        CMBlockBufferRef block = CMSampleBufferGetDataBuffer(sb);
        if (!block) return;
        s.data.resize(CMBlockBufferGetDataLength(block));
        if (s.data.empty() || CMBlockBufferCopyDataBytes(block, 0, s.data.size(), s.data.data()) != kCMBlockBufferNoErr) return;

        std::lock_guard<std::mutex> l(mu_);
        if (ps_.empty()) {
            CMFormatDescriptionRef fmt = CMSampleBufferGetFormatDescription(sb);
            size_t count = 0;
            int nalLength = 4;
            if (fmt && CMVideoFormatDescriptionGetH264ParameterSetAtIndex(fmt, 0, nullptr, nullptr, &count, &nalLength) == noErr) {
                ParameterSets ps;
                ps.nalLengthSize = nalLength;
                for (size_t i = 0; i < count; ++i) {
                    const uint8_t* p = nullptr;
                    size_t n = 0;
                    if (CMVideoFormatDescriptionGetH264ParameterSetAtIndex(fmt, i, &p, &n, nullptr, nullptr) != noErr || !p || !n) continue;
                    Nal nal(p, p + n);
                    (h264NalType(nal) == 7 ? ps.sps : ps.pps).push_back(std::move(nal));
                }
                if (!ps.empty()) ps_ = std::move(ps);
            }
        }
        if (ps_.nalLengthSize != 4) {   // VideoToolbox writes 4; makeAvcC declares 4: rewrite anything else
            std::vector<std::span<const uint8_t>> nals;
            if (!splitLengthPrefixed(s.data, ps_.nalLengthSize, nals)) return;
            std::vector<uint8_t> four;
            for (auto n : nals) {
                const uint32_t len = uint32_t(n.size());
                four.insert(four.end(), {uint8_t(len >> 24), uint8_t(len >> 16), uint8_t(len >> 8), uint8_t(len)});
                four.insert(four.end(), n.begin(), n.end());
            }
            s.data.swap(four);
        }
        ready_.push_back(std::move(s));
    }

    VTCompressionSessionRef session_ = nullptr;
    VideoEncoderConfig c_{};
    mutable std::mutex mu_;
    std::vector<EncodedSample> ready_;
    ParameterSets ps_;
    int64_t submitted_ = 0;
    std::atomic<int64_t> returned_{0};
    std::atomic<bool> failed_{false};
};

class AppleAudioEncoder final : public AudioEncoder {
public:
    ~AppleAudioEncoder() override { if (conv_) AudioConverterDispose(conv_); }
    std::string_view backend() const override { return "audiotoolbox"; }
    Codec codec() const override { return Codec::Aac; }

    bool begin(uint32_t rate, uint16_t ch) override {
        if (conv_) { AudioConverterDispose(conv_); conv_ = nullptr; }
        rate_ = rate; channels_ = ch;
        AudioStreamBasicDescription pcm{};
        pcm.mFormatID = kAudioFormatLinearPCM;
        pcm.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
        pcm.mSampleRate = rate;
        pcm.mChannelsPerFrame = ch;
        pcm.mBitsPerChannel = 32;
        pcm.mBytesPerFrame = pcm.mBytesPerPacket = 4 * ch;
        pcm.mFramesPerPacket = 1;
        AudioStreamBasicDescription aac{};
        aac.mFormatID = kAudioFormatMPEG4AAC;
        aac.mFormatFlags = kMPEG4Object_AAC_LC;
        aac.mSampleRate = rate;
        aac.mChannelsPerFrame = ch;
        aac.mFramesPerPacket = 1024;
        if (AudioConverterNew(&pcm, &aac, &conv_) != noErr) { conv_ = nullptr; return false; }
        UInt32 bitrate = ch > 1 ? 160000 : 96000;
        AudioConverterSetProperty(conv_, kAudioConverterEncodeBitRate, sizeof(bitrate), &bitrate);
        AudioConverterPrimeInfo prime{};
        UInt32 primeSize = sizeof(prime);
        priming_ = AudioConverterGetProperty(conv_, kAudioConverterPrimeInfo, &primeSize, &prime) == noErr ? prime.leadingFrames : 2112;
        UInt32 size = sizeof(maxPacket_);
        if (AudioConverterGetProperty(conv_, kAudioConverterPropertyMaximumOutputPacketSize, &size, &maxPacket_) != noErr || !maxPacket_)
            maxPacket_ = 1536 * ch;
        return true;
    }

    std::vector<uint8_t> codecConfig() const override { return makeAudioSpecificConfig(2, int(rate_), int(channels_)); }
    uint32_t primingFrames() const override { return priming_; }

    bool encode(std::span<const float> in, std::vector<EncodedSample>& out) override {
        if (!conv_ || !channels_ || in.size() % channels_) return false;
        pending_.insert(pending_.end(), in.begin(), in.end());
        return drain(out, false);
    }

    bool finish(std::vector<EncodedSample>& out) override {
        if (!conv_) return false;
        // Pad the last partial packet with silence so it is encoded, then flush what the converter holds.
        const size_t part = (pending_.size() / channels_) % 1024;
        if (part) pending_.resize(pending_.size() + (1024 - part) * channels_, 0.f);
        return drain(out, true);
    }

private:
    static constexpr OSStatus kNeedMore = 0x7265656c;   // "reel": input proc has nothing more right now

    bool drain(std::vector<EncodedSample>& out, bool endOfStream) {
        endOfStream_ = endOfStream;
        std::vector<uint8_t> buf(maxPacket_);
        for (int guard = 0; guard < 4096; ++guard) {
            AudioBufferList list{};
            list.mNumberBuffers = 1;
            list.mBuffers[0].mNumberChannels = channels_;
            list.mBuffers[0].mDataByteSize = UInt32(buf.size());
            list.mBuffers[0].mData = buf.data();
            UInt32 packets = 1;
            AudioStreamPacketDescription desc{};
            const OSStatus st = AudioConverterFillComplexBuffer(conv_, &AppleAudioEncoder::feed, this, &packets, &list, &desc);
            if (packets > 0 && list.mBuffers[0].mDataByteSize > 0) {
                EncodedSample s;
                const UInt32 n = desc.mDataByteSize ? desc.mDataByteSize : list.mBuffers[0].mDataByteSize;
                s.data.assign(buf.data() + desc.mStartOffset, buf.data() + desc.mStartOffset + n);
                s.ptsUs = s.dtsUs = int64_t(packetsOut_) * 1024 * kMicro / int64_t(rate_);
                s.durationUs = 1024LL * kMicro / int64_t(rate_);
                ++packetsOut_;
                out.push_back(std::move(s));
            }
            if (st == kNeedMore || (packets == 0 && st == noErr)) break;
            if (st != noErr) return false;
        }
        // Keep only what the converter has not consumed.
        pending_.erase(pending_.begin(), pending_.begin() + ptrdiff_t(consumed_));
        consumed_ = 0;
        return true;
    }

    static OSStatus feed(AudioConverterRef, UInt32* packets, AudioBufferList* data, AudioStreamPacketDescription** desc, void* self) {
        auto* e = static_cast<AppleAudioEncoder*>(self);
        if (desc) *desc = nullptr;
        const size_t left = (e->pending_.size() - e->consumed_) / e->channels_;
        if (left == 0) {
            *packets = 0;
            data->mBuffers[0].mDataByteSize = 0;
            data->mBuffers[0].mData = nullptr;
            return e->endOfStream_ ? noErr : kNeedMore;   // noErr with 0 packets = end of stream: the converter flushes
        }
        const size_t give = std::min<size_t>(left, *packets ? *packets : left);
        data->mNumberBuffers = 1;
        data->mBuffers[0].mNumberChannels = e->channels_;
        data->mBuffers[0].mDataByteSize = UInt32(give * e->channels_ * sizeof(float));
        // The converter may read this until the next call: give it a copy that outlives erasing pending_.
        e->given_.assign(e->pending_.begin() + ptrdiff_t(e->consumed_), e->pending_.begin() + ptrdiff_t(e->consumed_ + give * e->channels_));
        data->mBuffers[0].mData = e->given_.data();
        *packets = UInt32(give);
        e->consumed_ += give * e->channels_;
        return noErr;
    }

    AudioConverterRef conv_ = nullptr;
    uint32_t rate_ = 0;
    uint16_t channels_ = 0;
    UInt32 maxPacket_ = 0;
    uint32_t priming_ = 0;
    std::vector<float> pending_, given_;
    size_t consumed_ = 0;
    uint64_t packetsOut_ = 0;
    bool endOfStream_ = false;
};

} // namespace

std::unique_ptr<VideoEncoder> appleVideoEncoder(Codec c) {
    if (c != Codec::H264 && c != Codec::Unknown) return nullptr;
    return std::make_unique<AppleVideoEncoder>();
}

std::unique_ptr<AudioEncoder> appleAudioEncoder(Codec c) {
    if (c != Codec::Aac && c != Codec::Unknown) return nullptr;
    return std::make_unique<AppleAudioEncoder>();
}

} // namespace aiverse::video
