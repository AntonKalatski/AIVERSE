// REEL CPU frame reader. See VideoFrameReader.h.
#include "VideoFrameReader.h"

#include <algorithm>
#include <climits>

namespace aiverse::video {

bool VideoFrameReader::open(const std::string& path, std::string* error) {
    auto f = std::make_unique<FileSource>();
    if (!f->open(path)) {
        error_ = "cannot open video file";
        if (error) *error = error_;
        return false;
    }
    return open(std::move(f), error);
}

bool VideoFrameReader::open(std::unique_ptr<ByteSource> source, std::string* error) {
    *this = VideoFrameReader{};
    auto fail = [&](std::string why) { error_ = std::move(why); if (error) *error = error_; src_.reset(); return false; };
    if (!source) return fail("no source");
    auto movie = readMovie(*source, &error_);
    if (!movie) return fail(error_);
    movie_ = std::move(*movie);
    for (size_t i = 0; i < movie_.tracks.size(); ++i) {
        const auto& t = movie_.tracks[i];
        if (t.kind == TrackKind::Video && video_ < 0 && !t.samples.empty()) video_ = int(i);
        if (t.kind == TrackKind::Audio && audio_ < 0 && !t.samples.empty()) audio_ = int(i);
    }
    if (video_ < 0 && audio_ < 0) return fail("the file has no video or audio samples");
    std::string why;
    if (video_ >= 0) {
        const auto& t = movie_.tracks[size_t(video_)];
        vdec_ = createVideoDecoder(t, &why);
        if (!vdec_) return fail(why);
        for (const auto& s : t.samples) if (s.pts != s.dts) { reorderDepth_ = 4; break; }
    }
    if (audio_ >= 0) adec_ = createAudioDecoder(movie_.tracks[size_t(audio_)], nullptr);   // sound is optional
    src_ = std::move(source);
    return true;
}

int VideoFrameReader::width() const {
    const Track* t = videoTrack();
    return t ? t->width : 0;
}
int VideoFrameReader::height() const {
    const Track* t = videoTrack();
    return t ? t->height : 0;
}

bool VideoFrameReader::fillOne() {
    const Track& t = movie_.tracks[size_t(video_)];
    std::vector<VideoFrame> out;
    if (vcursor_ >= t.samples.size()) {
        if (drained_) return false;
        drained_ = true;
        vdec_->flush(out);
    } else {
        const Sample& s = t.samples[vcursor_++];
        if (!readSample(*src_, s, buffer_)) { error_ = "read error in video sample"; return false; }
        const int64_t pts = t.toMicroseconds(s.pts - t.presentationOffset);
        if (!vdec_->decode(buffer_, pts, t.toMicroseconds(s.duration), out)) { error_ = "video decode failed"; return false; }
    }
    addFrames(out);
    return true;
}

void VideoFrameReader::addFrames(std::vector<VideoFrame>& frames) {
    for (auto& f : frames) {
        if (f.ptsUs + std::max<int64_t>(f.durationUs, 1) <= skipBeforeUs_) continue;   // before the seek target
        auto at = std::upper_bound(pending_.begin(), pending_.end(), f.ptsUs, [](int64_t p, const VideoFrame& v) { return p < v.ptsUs; });
        pending_.insert(at, std::move(f));
    }
}

bool VideoFrameReader::next(VideoFrame& out, bool rgba) {
    waiting_ = false;
    if (!src_ || video_ < 0) return false;
    constexpr size_t kMaxInFlight = 8;   // asynchronous decoders: samples queued ahead of the pictures returned
    const size_t samples = movie_.tracks[size_t(video_)].samples.size();
    for (;;) {
        if (vdec_->inFlight() > 0) {
            std::vector<VideoFrame> ready;
            vdec_->collect(ready);
            addFrames(ready);
        }
        const bool sourceDone = drained_ && vcursor_ >= samples;
        const bool busy = vdec_->inFlight() > 0;
        if (pending_.size() > reorderDepth_ || (sourceDone && !busy)) break;
        if (sourceDone || vdec_->inFlight() >= kMaxInFlight) {   // the rest is still in the decoder
            if (pending_.empty() || !sourceDone) { waiting_ = true; return false; }
            break;
        }
        if (!fillOne()) { if (!error_.empty()) return false; break; }
    }
    if (pending_.empty()) return false;
    out = std::move(pending_.front());
    pending_.pop_front();
    if (rgba && !out.makeRgba()) { error_ = "color conversion failed"; return false; }
    return true;
}

bool VideoFrameReader::seek(int64_t us) {
    if (!src_ || video_ < 0) return false;
    const Track& t = movie_.tracks[size_t(video_)];
    vcursor_ = t.syncSampleAtOrBefore(us);
    vdec_->reset();
    pending_.clear();
    drained_ = false;
    error_.clear();
    skipBeforeUs_ = us;
    return true;
}

bool VideoFrameReader::nextAudio(AudioBlock& out) {
    if (!src_ || audio_ < 0 || !adec_) return false;
    const Track& t = movie_.tracks[size_t(audio_)];
    while (audioPending_.empty()) {
        if (acursor_ >= t.samples.size()) return false;
        const Sample& s = t.samples[acursor_++];
        if (!readSample(*src_, s, buffer_)) { error_ = "read error in audio sample"; return false; }
        std::vector<AudioBlock> blocks;
        if (!adec_->decode(buffer_, t.toMicroseconds(s.pts - t.presentationOffset), blocks)) { error_ = "audio decode failed"; return false; }
        for (auto& b : blocks) audioPending_.push_back(std::move(b));
    }
    out = std::move(audioPending_.front());
    audioPending_.pop_front();
    return true;
}

bool VideoFrameReader::seekAudio(int64_t us) {
    if (!src_ || audio_ < 0) return false;
    const Track& t = movie_.tracks[size_t(audio_)];
    const int64_t target = t.fromMicroseconds(us) + t.presentationOffset;
    acursor_ = 0;
    while (acursor_ + 1 < t.samples.size() && t.samples[acursor_ + 1].pts <= target) ++acursor_;
    audioPending_.clear();
    if (adec_) adec_->reset();
    return true;
}

} // namespace aiverse::video
