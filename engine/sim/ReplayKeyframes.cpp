#include "ReplayKeyframes.h"

namespace aiverse {

void ReplayKeyframes::observe(Simulation& sim) {
    const uint32_t t = sim.tick();
    // At least `interval` ticks after the newest keyframe (callers may observe once per frame, not per tick).
    if (!frames_.empty() && (frames_.count(t) || t < frames_.rbegin()->first + interval_)) return;
    if (!frames_.empty() && t < frames_.rbegin()->first) return;   // after a seek back: keyframes ahead already exist
    sim.saveState(frames_[t]);
    while (frames_.size() > max_) {
        interval_ *= 2;   // thin out: keep the first keyframe and every one at least `interval` after the previous kept
        uint32_t kept = frames_.begin()->first;
        for (auto it = std::next(frames_.begin()); it != frames_.end();)
            if (it->first < kept + interval_ && std::next(it) != frames_.end()) it = frames_.erase(it);
            else { kept = it->first; ++it; }
        if (frames_.size() > max_) frames_.erase(std::next(frames_.begin()));
    }
}

bool ReplayKeyframes::seek(Simulation& sim, uint32_t tick) {
    if (tick < sim.tick()) {
        auto it = frames_.upper_bound(tick);
        if (it == frames_.begin()) return false;
        --it;
        sim.loadState(it->second);
    }
    while (sim.tick() < tick) { sim.step(); observe(sim); }
    return true;
}

} // namespace aiverse
