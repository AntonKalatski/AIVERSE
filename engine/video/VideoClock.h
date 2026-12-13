// REEL media clock and frame selection (docs/video.md).
//
// Integer microseconds only, so playback position is reproducible from the same inputs. Two masters:
//  - game time (no sound, or muted): advance(dt) with the presentation delta of the frame;
//  - audio (clip with sound): syncToAudio(heardUs) with how much of the clip's sound the device has played,
//    so the picture follows the sound and never drifts away from it.
// Rate is in 1/1000 (1000 = normal speed). Looping wraps the position and counts loops.
//
// GPU-TWIN: exempt — control code (one clock per playing video), no bulk computation.
#pragma once
#include <algorithm>
#include <cstdint>
#include <span>

namespace aiverse::video {

class MediaClock {
    int64_t duration_ = 0, position_ = 0;
    int32_t rate_ = 1000;
    uint32_t loops_ = 0;
    bool playing_ = false, loop_ = false, ended_ = false;

    void wrap() {
        if (duration_ <= 0) { position_ = std::max<int64_t>(0, position_); return; }
        if (position_ >= duration_) {
            if (loop_) { loops_ += uint32_t(position_ / duration_); position_ %= duration_; }
            else { position_ = duration_; ended_ = true; playing_ = false; }
        }
        if (position_ < 0) position_ = 0;
    }

public:
    void setDuration(int64_t us) { duration_ = std::max<int64_t>(0, us); wrap(); }
    void setLoop(bool on) { loop_ = on; }
    void setRate(int32_t permille) { rate_ = std::clamp<int32_t>(permille, 0, 16000); }
    void play() { if (ended_) { position_ = 0; ended_ = false; } playing_ = true; }
    void pause() { playing_ = false; }
    void seek(int64_t us) { position_ = std::clamp<int64_t>(us, 0, duration_ > 0 ? duration_ : us); ended_ = false; wrap(); }

    // Game-time master.
    void advance(int64_t dtUs) {
        if (!playing_ || dtUs <= 0) return;
        position_ += dtUs * rate_ / 1000;
        wrap();
    }
    // Audio master: the clip time of the sound the device has played, counted across loops (monotonic while
    // playing: loop n of a clip of length D covers [n*D, (n+1)*D)).
    void syncToAudio(int64_t heardUs) {
        if (!playing_) return;
        heardUs = std::max<int64_t>(0, heardUs);
        if (loop_ && duration_ > 0) { loops_ = uint32_t(heardUs / duration_); position_ = heardUs % duration_; return; }
        position_ = heardUs;
        wrap();
    }

    int64_t position() const { return position_; }
    int64_t duration() const { return duration_; }
    int32_t rate() const { return rate_; }
    uint32_t loops() const { return loops_; }
    bool playing() const { return playing_; }
    bool ended() const { return ended_; }
    bool looping() const { return loop_; }
};

// Choice of the frame to show from a decode-ahead queue whose presentation times are ascending.
struct FramePick {
    int index = -1;      // frame to show now; -1 = all queued frames are in the future, keep the current one
    int dropped = 0;     // queued frames before `index` that are already late (drop them undisplayed)
    bool starving = false;   // the chosen frame is the last queued one: decode more
};

inline FramePick pickFrame(std::span<const int64_t> queuedPtsUs, int64_t mediaUs) {
    FramePick p;
    for (size_t i = 0; i < queuedPtsUs.size(); ++i) {
        if (queuedPtsUs[i] > mediaUs) break;
        p.index = int(i);
    }
    if (p.index >= 0) { p.dropped = p.index; p.starving = size_t(p.index) + 1 == queuedPtsUs.size(); }
    else p.starving = queuedPtsUs.empty();
    return p;
}

} // namespace aiverse::video
