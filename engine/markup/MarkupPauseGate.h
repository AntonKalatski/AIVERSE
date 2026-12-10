#pragma once
#include "MarkupFrameKey.h"

namespace aiverse::markup {

// Owner-thread pause lifecycle. The adapter uses the existing authoritative
// pause controller, not a second simulation clock. Acknowledge only after the
// host confirms that simulation is paused; capture must be requested after that.
class PauseGate {
public:
    enum class Phase { Idle, AwaitPause, AwaitFrame, Drawing, AwaitResume };
    enum class Action { Rejected, None, Pause, Capture, Resume };

    Action enter(std::uint64_t epoch, bool controllable, bool alreadyPaused) noexcept {
        if (!epoch || !controllable || phase_ != Phase::Idle) return Action::Rejected;
        epoch_ = epoch;
        ownsPause_ = !alreadyPaused;
        phase_ = alreadyPaused ? Phase::AwaitFrame : Phase::AwaitPause;
        return alreadyPaused ? Action::Capture : Action::Pause;
    }
    Action pauseConfirmed(std::uint64_t epoch, bool paused) noexcept {
        if (epoch != epoch_ || phase_ != Phase::AwaitPause) return Action::Rejected;
        if (!paused) return Action::Rejected; // caller retries/aborts, never draws
        phase_ = Phase::AwaitFrame;
        return Action::Capture;
    }
    bool frameReady(FrameKey frame, bool stillPaused) noexcept {
        if (phase_ != Phase::AwaitFrame || !stillPaused || !frame.valid() ||
            frame.epoch != epoch_ || (current_.valid() && frame.serial <= current_.serial)) return false;
        current_ = frame;
        phase_ = Phase::Drawing;
        return true;
    }
    // Reacquire a newly rendered frame without releasing the original pause.
    bool requestRefresh(FrameKey previous, bool stillPaused) noexcept {
        if (phase_ != Phase::Drawing || !stillPaused || !previous.valid() ||
            previous != current_) return false;
        phase_ = Phase::AwaitFrame;
        return true;
    }
    bool canDraw(std::uint64_t epoch, bool stillPaused) const noexcept {
        return phase_ == Phase::Drawing && epoch == epoch_ && stillPaused;
    }
    // Cancel/submit/capture failure: restore only the pause acquired by MARKUP.
    // The host serializes external pause/resume/step while this gate is active.
    // If pause was asynchronous, wait for its completion before calling leave.
    Action leave(std::uint64_t epoch, bool stillPaused) noexcept {
        if (phase_ == Phase::Idle || phase_ == Phase::AwaitResume || epoch != epoch_)
            return Action::Rejected;
        if (phase_ == Phase::AwaitPause && !stillPaused) return Action::Rejected;
        if (ownsPause_ && stillPaused) {
            phase_ = Phase::AwaitResume;
            return Action::Resume;
        }
        reset();
        return Action::None;
    }
    bool resumeConfirmed(std::uint64_t epoch, bool stillPaused) noexcept {
        if (phase_ != Phase::AwaitResume || epoch != epoch_ || stillPaused) return false;
        reset();
        return true;
    }
    // Only after a failed pause request is definitively cancelled/rejected.
    bool pauseRejected(std::uint64_t epoch) noexcept {
        if (phase_ != Phase::AwaitPause || epoch != epoch_) return false;
        reset(); return true;
    }
    // Stop/restart destroys the old authority. Never resume the new session.
    void runtimeReplaced() noexcept { reset(); }
    Phase phase() const noexcept { return phase_; }
    bool blocksGameplayInput() const noexcept { return phase_ != Phase::Idle; }
private:
    void reset() noexcept { phase_ = Phase::Idle; epoch_ = 0; ownsPause_ = false; current_ = {}; }
    Phase phase_ = Phase::Idle;
    std::uint64_t epoch_ = 0;
    bool ownsPause_ = false;
    FrameKey current_{};
};

} // namespace aiverse::markup
