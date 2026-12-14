// REEL CPU frame access (docs/video.md): open an MP4/MOV file and read its pictures in presentation order, or
// seek to a time, as RGBA8 (or the decoder's native NV12/I420) with timestamps; read the sound as float PCM.
// No GPU and no renderer needed: for tools and analysis (for example motion capture from video), tests and the
// video texture system.
//
// Usage:
//   video::VideoFrameReader r;
//   if (!r.open("clip.mov", &err)) ...;
//   video::VideoFrame f;
//   while (r.next(f)) { use f.rgba (f.width x f.height), f.ptsUs }
#pragma once
#include "Mp4.h"
#include "VideoCodec.h"
#include <cstdint>
#include <deque>
#include <memory>
#include <string>

namespace aiverse::video {

class VideoFrameReader {
public:
    bool open(const std::string& path, std::string* error = nullptr);
    bool open(std::unique_ptr<ByteSource> source, std::string* error = nullptr);
    bool isOpen() const { return src_ != nullptr; }

    const Movie& movie() const { return movie_; }
    const Track* videoTrack() const { return video_ < 0 ? nullptr : &movie_.tracks[size_t(video_)]; }
    const Track* audioTrack() const { return audio_ < 0 ? nullptr : &movie_.tracks[size_t(audio_)]; }
    int width() const;
    int height() const;
    int64_t durationUs() const { return movie_.durationMicroseconds(); }
    std::string_view videoBackend() const { return vdec_ ? vdec_->backend() : std::string_view(); }

    // Next picture in presentation order; false at the end or on a decode error (see error()).
    // rgba = true converts YUV frames from platform decoders to RGBA8.
    // With an asynchronous decoder (web) false can also mean "not decoded yet": waiting() is then true and the
    // caller asks again on a later frame (the browser finishes pictures between frames).
    bool next(VideoFrame& out, bool rgba = true);
    bool waiting() const { return waiting_; }
    // Positions at the picture that covers `us` (decodes from the previous sync sample and drops earlier pictures).
    bool seek(int64_t us);
    // Next block of sound (float PCM, interleaved); false at the end or without an audio decoder.
    bool nextAudio(AudioBlock& out);
    bool seekAudio(int64_t us);

    const std::string& error() const { return error_; }

private:
    bool fillOne();
    void addFrames(std::vector<VideoFrame>& frames);
    std::unique_ptr<ByteSource> src_;
    Movie movie_;
    int video_ = -1, audio_ = -1;
    std::unique_ptr<VideoDecoder> vdec_;
    std::unique_ptr<AudioDecoder> adec_;
    size_t vcursor_ = 0, acursor_ = 0;
    size_t reorderDepth_ = 0;
    int64_t skipBeforeUs_ = INT64_MIN;
    bool drained_ = false;
    bool waiting_ = false;
    std::deque<VideoFrame> pending_;   // ascending pts
    std::deque<AudioBlock> audioPending_;
    std::vector<uint8_t> buffer_;
    std::string error_;
};

} // namespace aiverse::video
