// REEL video player. See VideoPlayer.h.
#include "VideoPlayer.h"

#include <chrono>
#include <algorithm>
#include <vector>

namespace aiverse::video {

bool VideoPlayer::open(const std::string& path, const Options& o, std::string* error) {
    close();
    path_ = path;
    auto f = std::make_unique<FileSource>();
    if (!f->open(path)) { error_ = "cannot open video file"; if (error) *error = error_; return false; }
    return open(std::move(f), o, error);
}

bool VideoPlayer::open(std::unique_ptr<ByteSource> source, const Options& o, std::string* error) {
    if (open_) close();
    if (path_.empty() && source) {   // memory source: keep a copy so the sound can be read independently
        memoryCopy_.resize(size_t(source->size()));
        if (!memoryCopy_.empty() && !source->read(0, memoryCopy_.data(), memoryCopy_.size())) { error_ = "read error"; if (error) *error = error_; return false; }
        source = std::make_unique<MemorySource>(memoryCopy_);
    }
    if (!reader_.open(std::move(source), &error_)) { if (error) *error = error_; path_.clear(); return false; }
    if (!reader_.videoTrack()) { error_ = "the file has no video track"; if (error) *error = error_; path_.clear(); return false; }
    opt_ = o;
    opt_.decodeAhead = std::clamp(o.decodeAhead, 1, 64);
    width_ = reader_.width(); height_ = reader_.height(); rotation_ = reader_.videoTrack()->rotation;
    durationUs_ = reader_.durationUs();
    hasAudio_ = reader_.audioTrack() != nullptr;
    clock_ = MediaClock{};
    clock_.setDuration(durationUs_);
    clock_.setLoop(o.loop);
    clock_.setRate(o.ratePermille);
    stop_ = false; endOfStream_ = false; decodeLoop_ = 0; queue_.clear(); loop_ = o.loop;
    hasCurrent_ = false; serial_ = shown_ = dropped_ = 0; decoded_ = 0;
    open_ = true;
    if (opt_.threaded) thread_ = std::thread([this] { worker(); });
    return true;
}

void VideoPlayer::close() {
    if (thread_.joinable()) {
        { std::lock_guard<std::mutex> l(mutex_); stop_ = true; }
        cv_.notify_all();
        thread_.join();
    }
    open_ = false;
    queue_.clear();
    hasCurrent_ = false;
    reader_ = VideoFrameReader{};
    memoryCopy_.clear();
    path_.clear();
}

// Decodes one picture into the queue. Threaded: called with `lock` (mutex_) held; the reader is used under
// readerMutex_ only, and a seek in between (generation change) discards the stale picture.
bool VideoPlayer::decodeOne(std::unique_lock<std::mutex>* lock) {
    if (endOfStream_) return false;
    const uint64_t gen = generation_;
    uint32_t loop = decodeLoop_;
    const bool looping = loop_;   // mutex_ held
    if (lock) lock->unlock();
    VideoFrame f;
    bool ok, wrapped = false, waiting = false;
    {
        std::lock_guard<std::mutex> r(readerMutex_);
        ok = reader_.next(f);
        waiting = !ok && reader_.waiting();   // asynchronous decoder (web): pictures come on a later frame
        if (!ok && !waiting && looping && reader_.error().empty()) {   // end of clip: wrap the decoder for the next loop
            reader_.seek(0);
            ok = reader_.next(f);
            wrapped = ok;
        }
    }
    if (lock) lock->lock();
    if (gen != generation_) return true;   // a seek happened meanwhile: drop this picture, keep decoding
    if (!ok) { if (!waiting) endOfStream_ = true; return false; }
    if (wrapped) loop = ++decodeLoop_;
    Queued q;
    q.absUs = int64_t(loop) * durationUs_ + f.ptsUs;
    q.frame = std::move(f);
    queue_.push_back(std::move(q));
    decoded_.fetch_add(1, std::memory_order_relaxed);
    return true;
}

void VideoPlayer::worker() {
    std::unique_lock<std::mutex> l(mutex_);
    while (!stop_) {
        if (endOfStream_ || queue_.size() >= size_t(opt_.decodeAhead)) { cv_.wait(l); continue; }
        if (!decodeOne(&l) && !endOfStream_) cv_.wait_for(l, std::chrono::milliseconds(2));   // asynchronous decoder busy
    }
}

void VideoPlayer::restartLocked(int64_t us) {   // mutex_ held
    queue_.clear();
    endOfStream_ = false;
    decodeLoop_ = 0;
    ++generation_;
    std::lock_guard<std::mutex> r(readerMutex_);
    reader_.seek(us);
}

void VideoPlayer::seek(int64_t us) {
    if (!open_) return;
    clock_.seek(us);
    {
        std::lock_guard<std::mutex> l(mutex_);
        restartLocked(clock_.position());
        // A seek keeps the loop count of the clock: pictures of this pass belong to loop clock_.loops().
        decodeLoop_ = clock_.loops();
    }
    hasCurrent_ = false;
    cv_.notify_all();
}

void VideoPlayer::setLoop(bool on) {
    clock_.setLoop(on);
    std::lock_guard<std::mutex> l(mutex_);
    loop_ = on;
    if (on && endOfStream_) endOfStream_ = false;   // let the worker continue into the next loop
    cv_.notify_all();
}

bool VideoPlayer::update(int64_t dtUs, int64_t heardUs) {
    if (!open_) return false;
    if (heardUs >= 0) clock_.syncToAudio(heardUs);
    else clock_.advance(dtUs);
    const int64_t now = int64_t(clock_.loops()) * durationUs_ + clock_.position();
    std::unique_lock<std::mutex> l(mutex_);
    if (!opt_.threaded) {   // decode exactly up to the first picture after `now` (or the queue limit)
        while ((queue_.empty() || queue_.back().absUs <= now) && queue_.size() < size_t(opt_.decodeAhead) * 4 && decodeOne(nullptr)) {}
        if (!hasCurrent_ && queue_.empty()) decodeOne(nullptr);
    }
    std::vector<int64_t> pts;
    pts.reserve(queue_.size());
    for (const auto& q : queue_) pts.push_back(q.absUs);
    FramePick pick = pickFrame(pts, now);
    if (pick.index < 0 && !hasCurrent_ && !queue_.empty()) pick.index = 0;   // first picture before the clock reaches it
    bool changed = false;
    if (pick.index >= 0) {
        dropped_ += uint64_t(pick.index);
        for (int i = 0; i < pick.index; ++i) queue_.pop_front();
        current_ = std::move(queue_.front().frame);
        queue_.pop_front();
        hasCurrent_ = true;
        ++serial_; ++shown_;
        changed = true;
    }
    l.unlock();
    cv_.notify_all();
    return changed;
}

VideoPlayer::Stats VideoPlayer::stats() const {
    Stats s;
    s.decoded = decoded_.load(std::memory_order_relaxed);
    s.shown = shown_; s.dropped = dropped_; s.loops = clock_.loops();
    return s;
}

bool VideoPlayer::readAllAudio(AudioBlock& out) const {
    if (!hasAudio_) return false;
    VideoFrameReader r;
    const bool opened = path_.empty() ? r.open(std::make_unique<MemorySource>(memoryCopy_)) : r.open(path_);
    if (!opened) return false;
    out = AudioBlock{};
    AudioBlock b;
    // The mixer consumes PCM from sample zero and ignores timestamps. Apply the
    // track edit once, even if a decoder clamps negative input timestamps to zero.
    const Track* track = r.audioTrack();
    if (!track || !track->timescale) return false;
    uint64_t skip = 0;
    while (r.nextAudio(b)) {
        if (!b.channels || !b.sampleRate) return false;
        if (!out.sampleRate) {
            out.sampleRate = b.sampleRate;
            out.channels = b.channels;
            if (track->presentationOffset > 0) {
                const auto ticks = uint64_t(track->presentationOffset);
                if (ticks > UINT64_MAX / b.sampleRate) return false;
                skip = ticks * b.sampleRate / track->timescale;
            } else out.ptsUs = b.ptsUs;
        }
        if (b.channels != out.channels || b.sampleRate != out.sampleRate) return false;
        const size_t trim = size_t(std::min<uint64_t>(skip, b.frames()));
        skip -= trim;
        out.samples.insert(out.samples.end(), b.samples.begin() + ptrdiff_t(trim * b.channels), b.samples.end());
    }
    return !out.samples.empty();
}

} // namespace aiverse::video
