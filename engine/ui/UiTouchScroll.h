// Kinetic touch scrolling for UI boxes (RmlUi overflow: auto / scroll): the gesture part.
//
// A finger that moves less than `slop` stays a tap (the press goes to the widget under it). Past the slop the
// gesture becomes a pan: the box follows the finger 1:1 and the press is cancelled, so a swipe over a button
// never clicks it. On release the recent finger velocity becomes a fling that slows down with exponential
// friction, as on iOS / Android. A new touch during a fast fling stops it and is not a tap.
//
// Input arrives as InputFlow action values (UiLayer's "UI.TouchScroll" context); this class keeps no device
// state and never reads platform events. Presentation only: nothing here reaches simulation.
//
// GPU-TWIN: exempt — per-gesture UI control logic, O(1) work per input event / frame on one value (docs/agents/inputflow.md).
#pragma once

#include <array>
#include <cmath>

namespace aiverse::ui {

struct TouchScrollConfig {
    float slop = 8;                // logical px a finger may move before a tap turns into a pan
    float friction = 2.6f;         // fling velocity decays as exp(-friction * t); 2.6 ≈ a 1.5 s glide to rest
    float minFlingSpeed = 120;     // px/s: slower releases just stop
    float maxFlingSpeed = 7000;    // px/s: one wild flick doesn't throw the list into orbit
    float stopSpeed = 12;          // px/s: a fling below this ends
    float velocityWindow = 0.1f;   // s: release velocity is measured over the last 100 ms of motion
    float releasePause = 0.08f;    // s: a finger that rested this long before lifting doesn't fling (covers a 15 fps frame)
    float catchSpeed = 220;        // px/s: a touch during a fling faster than this only catches the list
};

class TouchScroll {
public:
    enum class Phase { Idle, Pending, Panning, Flinging };
    struct Vec { float x = 0, y = 0; };

    explicit TouchScroll(TouchScrollConfig cfg = {}) : cfg_(cfg) {}

    const TouchScrollConfig& config() const { return cfg_; }
    Phase phase() const { return phase_; }
    bool panning() const { return phase_ == Phase::Panning; }
    bool flinging() const { return phase_ == Phase::Flinging; }
    Vec velocity() const { return vel_; }

    // Finger down at time t (seconds). Returns true when the touch only caught a running fling: the caller
    // must not deliver it as a tap.
    bool begin(double t) {
        const bool caught = phase_ == Phase::Flinging && std::hypot(vel_.x, vel_.y) > cfg_.catchSpeed;
        phase_ = Phase::Pending;
        total_ = {};
        vel_ = {};
        count_ = head_ = 0;
        lastMove_ = t;
        caught_ = caught;
        push(t, {});
        return caught;
    }
    bool caughtFling() const { return caught_; }

    // Finger motion since the previous call. While pending, returns {} until the slop is crossed; the call that
    // crosses it switches to Panning and returns the whole accumulated motion so the content doesn't lag behind
    // the finger. While panning, returns the motion itself. The caller applies it (content moves with -delta).
    Vec move(float dx, float dy, double t) {
        if (phase_ != Phase::Pending && phase_ != Phase::Panning) return {};
        total_.x += dx; total_.y += dy;
        if (dx != 0 || dy != 0) lastMove_ = t;
        push(t, total_);
        if (phase_ == Phase::Pending) {
            if (std::hypot(total_.x, total_.y) < cfg_.slop) return {};
            phase_ = Phase::Panning;
            return total_;
        }
        return {dx, dy};
    }
    // The accumulated motion since begin(), in logical px.
    Vec total() const { return total_; }

    // Finger up. A pan turns into a fling when the finger was still moving; returns true if it did.
    bool end(double t) {
        if (phase_ != Phase::Panning) { phase_ = Phase::Idle; return false; }
        vel_ = {};
        if (t - lastMove_ <= cfg_.releasePause) vel_ = releaseVelocity(t);
        const float speed = std::hypot(vel_.x, vel_.y);
        if (speed < cfg_.minFlingSpeed) { vel_ = {}; phase_ = Phase::Idle; return false; }
        if (speed > cfg_.maxFlingSpeed) { vel_.x *= cfg_.maxFlingSpeed / speed; vel_.y *= cfg_.maxFlingSpeed / speed; }
        phase_ = Phase::Flinging;
        return true;
    }
    // Touch cancelled by the system or a capture change: no fling, no tap.
    void cancel() { phase_ = Phase::Idle; vel_ = {}; }

    // Advances a fling by dt seconds and returns the finger-equivalent motion for this frame (exact integral of the
    // decaying velocity, so frame rate doesn't change how far a fling goes). Returns {} when not flinging.
    Vec step(float dt) {
        if (phase_ != Phase::Flinging || dt <= 0) return {};
        const float decay = std::exp(-cfg_.friction * dt);
        const float k = (1 - decay) / cfg_.friction;
        Vec d{vel_.x * k, vel_.y * k};
        vel_.x *= decay; vel_.y *= decay;
        if (std::hypot(vel_.x, vel_.y) < cfg_.stopSpeed) stop();
        return d;
    }
    // The content hit its edge (or was taken over): end the fling.
    void stop() { if (phase_ == Phase::Flinging) phase_ = Phase::Idle; vel_ = {}; }

    // Total distance a fling with this initial speed travels: v / friction.
    float flingDistance(float speed) const { return speed / cfg_.friction; }

private:
    struct Sample { double t; Vec pos; };
    void push(double t, Vec pos) {
        samples_[head_] = {t, pos};
        head_ = (head_ + 1) % samples_.size();
        if (count_ < samples_.size()) ++count_;
    }
    // Displacement over the most recent `velocityWindow` of samples divided by its duration.
    Vec releaseVelocity(double now) const {
        if (count_ < 2) return {};
        const size_t newest = (head_ + samples_.size() - 1) % samples_.size();
        size_t oldest = newest;
        for (size_t i = 1; i < count_; ++i) {
            const size_t idx = (newest + samples_.size() - i) % samples_.size();
            if (now - samples_[idx].t > cfg_.velocityWindow) break;
            oldest = idx;
        }
        const double span = samples_[newest].t - samples_[oldest].t;
        if (oldest == newest || span <= 1e-4) return {};
        return {float((samples_[newest].pos.x - samples_[oldest].pos.x) / span),
                float((samples_[newest].pos.y - samples_[oldest].pos.y) / span)};
    }

    TouchScrollConfig cfg_;
    Phase phase_ = Phase::Idle;
    Vec total_, vel_;
    double lastMove_ = 0;
    bool caught_ = false;
    std::array<Sample, 16> samples_{};
    size_t count_ = 0, head_ = 0;
};

} // namespace aiverse::ui
