// Seeking in a replay: keyframes (SimSnapshot) taken while a replay plays, so a jump back restores the nearest
// earlier keyframe and re-runs only the ticks after it. A jump forward simply steps. The first observe() (right
// after setup, tick 0 with every replay command injected) makes every earlier tick reachable.
//
// observe() keeps a keyframe at least `interval` ticks after the previous one, so it may be called once per frame.
// Memory is bounded: when maxFrames is reached the interval doubles and the keyframes are thinned to it.
// GPU-TWIN: exempt — control: snapshot bookkeeping; the stepping it triggers is the normal simulation.
#pragma once
#include <cstdint>
#include <map>
#include "Simulation.h"

namespace aiverse {

class ReplayKeyframes {
public:
    explicit ReplayKeyframes(uint32_t interval = 200, size_t maxFrames = 64) : interval_(interval ? interval : 1), max_(maxFrames ? maxFrames : 1) {}

    // Call after setup and after every step of the replayed simulation.
    void observe(Simulation& sim);
    // Moves `sim` to `tick` (forward by stepping, backward from the nearest keyframe at or before it).
    // Returns false when no keyframe reaches back to `tick` (observe() was not called at the start).
    bool seek(Simulation& sim, uint32_t tick);

    void clear() { frames_.clear(); }
    size_t size() const { return frames_.size(); }
    uint32_t interval() const { return interval_; }

private:
    uint32_t interval_;
    size_t max_;
    std::map<uint32_t, SimSnapshot> frames_;
};

} // namespace aiverse
