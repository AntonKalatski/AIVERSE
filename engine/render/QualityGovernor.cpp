#include "QualityGovernor.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace aiverse::render {

namespace {
constexpr double kWindow = 2.0;        // seconds per measurement window
constexpr int kWarmupFrames = 30;      // loading hitches and shader compiles
constexpr double kCooldown = 4.0;      // after a change, let the new tier settle
constexpr double kRecover = 30.0;      // fast this long -> give one step back
constexpr double kNoGainSettle = 70.0; // allow delayed gains (reported up to 65 s)
constexpr float kMeaningfulGain = 0.05f;
constexpr float kWorkloadChange = 0.15f;
constexpr float kRecoveryHeadroom = 0.10f;
constexpr double kLongFrameSeconds = 1.0; // window time of one frame in a sustained run of long (clamped) frames
constexpr int kSustainedWindows = 3;   // one 2 s window is a noisy sample on a vsync-bound display; 3 in a row is not
} // namespace

void QualityGovernor::reset(int shadows, int lights, int materials, int sunVsmPageJobs) {
    shadows_ = startShadows_ = shadows;
    lights_ = startLights_ = lights;
    materials_ = startMaterials_ = materials < 0 ? -1 : std::min(materials, 2);
    sunVsmPageJobs_=startSunVsmPageJobs_=sunVsmPageJobs<0?-1:clampSunVsmPageJobs(sunVsmPageJobs);
    down_ = ups_ = frames_ = windowFrames_ = windowSlow_ = slowWindows_ = longRun_ = resolution_ = 0;
    windowTime_ = sinceChange_ = fastTime_ = 0;
    bestMs_ = 1e9f;
    windowMeanMs_ = beforeStepMs_ = gainPct_ = 0;
    locked_ = gainPending_ = gainMeasured_ = lastDown_ = false;
    ladderBaselineMs_ = relativeHoldMs_ = recoveryBeforeMs_ = 0;
    noGainTime_ = noGainSumMs_ = 0; restoringNoGain_ = false; missWindows_ = gainWindows_ = 0;
    for (float& v : failedRecoveryMs_) v = 0;
    const char* off = std::getenv("AIVERSE_ADAPTIVE");
    disabled_ = off && (std::strcmp(off, "off") == 0 || std::strcmp(off, "0") == 0);
    const char* fake = std::getenv("AIVERSE_ADAPTIVE_FAKE_MS");
    fakeMs_ = fake ? float(std::atof(fake)) : 0.0f;
    const char* minFps = std::getenv("AIVERSE_ADAPTIVE_MIN_FPS");
    envMinFps_ = minFps && *minFps ? float(std::atof(minFps)) : -1.0f;
    setMinFps(minFps_);
}

void QualityGovernor::setMinFps(float fps) {
    minFps_ = std::clamp(std::isfinite(fps) ? fps : kDefaultMinFps, 0.0f, 120.0f);
    const float applied = envMinFps_ >= 0 ? std::min(envMinFps_, 120.0f) : minFps_;   // testing override wins
    absoluteMs_ = applied > 0 ? 1000.0f / applied * kFrameJitter : 0.0f;
}

void QualityGovernor::setResolutionSteps(int steps) {
    resolutionSteps_ = std::clamp(steps, 0, kResolutionLevels - 1);
    resolution_ = std::min(resolution_, resolutionSteps_);
}

bool QualityGovernor::tiersAtFloor() const {
    return lights_ <= 1 && shadows_ <= 1 && materials_ <= 0;
}

bool QualityGovernor::stepDown(float windowMs) {
    // cheapest visual loss first; per-pixel lights and big shadow maps are the expensive bits. The top tier of
    // each goes before any goes to low. Materials (normal maps, terrain splat tier, shader graphs) come before low
    // shadows / lights where they are managed: on a fill-rate bound phone they are what the frame waits for.
    if (lights_ == 3) lights_ = 2;
    else if (shadows_ == 3 && sunVsmPageJobs_>kSunVsmMinAdaptivePageJobs)
        sunVsmPageJobs_=sunVsmPageJobs_>16?16:kSunVsmMinAdaptivePageJobs;
    else if (shadows_ == 3) shadows_ = 2;
    else if (materials_ == 2) materials_ = 1;
    else if (shadows_ == 2) shadows_ = 1;
    else if (materials_ == 1) materials_ = 0;
    else if (lights_ == 2) lights_ = 1;
    // shadows stay on (low): without them the world looks flat, and they rarely are what a frame is waiting for
    // lights stay on (low) as well: a night city without headlights and street lamps is unreadable
    else if (resolution_ < resolutionSteps_) {
        // last: fewer pixels. Far over the bound: the level whose pixel share (scale^2) brings the mean under it.
        int level = resolution_ + 1;
        if (absoluteMs_ > 0 && windowMs > absoluteMs_ * 1.4f)
            while (level < resolutionSteps_ &&
                   windowMs * kResolutionScales[level] * kResolutionScales[level] > absoluteMs_ / kFrameJitter)
                ++level;
        down_ += level - resolution_ - 1;   // one counted step per level: stepUp gives them back one by one
        resolution_ = level;
    }
    else return false;
    ++down_;
    return true;
}

bool QualityGovernor::stepUp(bool measuredNoGain) {
    // exact reverse of stepDown, never above where the match started (resolution was the last step down)
    if (resolution_ > 0) {
        // only with headroom: the frame at the larger resolution (fill-bound estimate) must stay under the bound,
        // or the player sees the frame rate drop every half minute
        const float more = kResolutionScales[resolution_ - 1] / kResolutionScales[resolution_];
        if (!measuredNoGain && absoluteMs_ > 0 && windowMeanMs_ * more * more > absoluteMs_ / kFrameJitter) return false;
        --resolution_;
    }
    else if (lights_ < 2 && startLights_ >= 2) lights_ = 2;
    else if (materials_ >= 0 && materials_ < 1 && startMaterials_ >= 1) materials_ = 1;
    else if (shadows_ < 2 && startShadows_ >= 2) shadows_ = 2;
    else if (materials_ >= 0 && materials_ < 2 && startMaterials_ >= 2) materials_ = 2;
    else if (shadows_ < 3 && startShadows_ >= 3) shadows_ = 3;
    else if (shadows_ == 3 && sunVsmPageJobs_<startSunVsmPageJobs_)
        sunVsmPageJobs_=std::min(startSunVsmPageJobs_,sunVsmPageJobs_<16?16:kSunVsmMaxPageJobs);
    else if (lights_ < 3 && startLights_ >= 3) lights_ = 3;
    else return false;
    ++ups_;
    return true;
}

bool QualityGovernor::update(double dt) {
    if (disabled_ || locked_ || dt <= 0) return false;
    const float ms = float(dt * 1000.0) + fakeMs_;
    // an isolated long frame is loading / a pause; a run of them is a device that is simply too slow
    // >=: the platform frame clock clamps dt to 0.25 s, so in the client a longer frame arrives as exactly 250 ms
    const bool longFrame = ms >= 250.0f;
    longRun_ = longFrame ? longRun_ + 1 : 0;
    // A sustained run of long frames ends the warmup, and each of its frames counts as kLongFrameSeconds of the
    // windows and the cooldown: a device that takes seconds per frame (software GL, a weak GPU under a heavy scene)
    // used to need ~46 frames, minutes of wall time, before its first step down.
    const bool sustainedLong = longFrame && longRun_ >= 3;
    if (++frames_ <= kWarmupFrames && !sustainedLong) return false;
    if (longFrame && longRun_ < 3) return false;
    if (sustainedLong) dt = std::max(dt, kLongFrameSeconds);
    if (!longFrame) bestMs_ = std::min(bestMs_, std::max(ms, 6.0f));
    // relative: slower than this device was at its best; absolute: under the minimum frame rate on any device (a
    // device that is slow from its first frame has a slow best frame, so the relative bound alone never fires there)
    const float relativeMs = std::max(bestMs_ * 1.35f, 18.0f);
    const float slowMs = absoluteMs_ > 0 ? std::min(relativeMs, absoluteMs_) : relativeMs;
    sinceChange_ += dt;
    windowTime_ += dt;
    windowFrameMs_ += ms;
    ++windowFrames_;
    if (longFrame || ms > slowMs) ++windowSlow_;
    if (windowTime_ < kWindow) return false;

    const float slowShare = float(windowSlow_) / float(std::max(windowFrames_, 1));
    windowMeanMs_ = float(windowFrameMs_ / double(std::max(windowFrames_, 1)));
    windowTime_ = windowFrameMs_ = 0; windowFrames_ = windowSlow_ = 0;
    if (sinceChange_ < kCooldown) return false;
    if (gainPending_) {   // the first settled window after a step down: what did it bring?
        gainPct_ = beforeStepMs_ > 0 ? (beforeStepMs_ - windowMeanMs_) / beforeStepMs_ * 100.0f : 0.0f;
        gainPending_ = false; gainMeasured_ = true;
    }
    slowWindows_ = slowShare > 0.5f ? slowWindows_ + 1 : 0;
    if (slowWindows_ > 0) slowRunMs_[slowWindows_ % kSustainedWindows] = windowMeanMs_;
    fastTime_ = slowShare < 0.03f ? fastTime_ + kWindow : 0;
    const int depth = netStepsDown();
    const bool targetMet = absoluteMs_ > 0 && windowMeanMs_ <= absoluteMs_ / kFrameJitter;
    // Do not suppress adaptation if the configured minimum is disabled or missed (or the workload changed) for
    // kSustainedWindows windows in a row: one window is a noisy sample.
    missWindows_ = !targetMet || (relativeHoldMs_ > 0 &&
        std::abs(windowMeanMs_ - relativeHoldMs_) >= relativeHoldMs_ * kWorkloadChange) ? missWindows_ + 1 : 0;
    if (missWindows_ >= kSustainedWindows) relativeHoldMs_ = 0;
    // The entire ladder, not individual rungs, is the unit of this experiment.
    // Wait at the floor long enough for shader/thermal effects to settle.
    // One 2 s window is a noisy sample: where the display quantizes frames (a mix of two vsync intervals) its mean
    // moves by about the meaningful gain from window to window. Only a sustained clear gain or a sustained missed
    // minimum ends the experiment; the mean of the settle period decides whether the ladder gained anything.
    const bool judged = missWindows_ < kSustainedWindows && depth > 0 && ladderBaselineMs_ > 0;
    gainWindows_ = windowMeanMs_ < ladderBaselineMs_ * (1 - 2 * kMeaningfulGain) ? gainWindows_ + 1 : 0;
    const bool clearGain = gainWindows_ >= kSustainedWindows;
    if (!judged || clearGain) { noGainTime_ = noGainSumMs_ = 0; restoringNoGain_ = false; }
    else if (!restoringNoGain_ && tiersAtFloor() && resolution_ >= resolutionSteps_) {
        noGainTime_ += kWindow;
        noGainSumMs_ += windowMeanMs_ * kWindow;
        if (noGainTime_ >= kNoGainSettle) {
            const float settleMs = float(noGainSumMs_ / noGainTime_);
            if (settleMs >= ladderBaselineMs_ * (1 - kMeaningfulGain) && settleMs <= absoluteMs_ / kFrameJitter)
                restoringNoGain_ = true;
            else noGainTime_ = noGainSumMs_ = 0;   // a small real gain or a missed minimum: keep the steps, judge again
        }
    } else if (!restoringNoGain_) noGainTime_ = noGainSumMs_ = 0;
    if (restoringNoGain_ && stepUp(true)) {
        sinceChange_ = fastTime_ = 0; slowWindows_ = 0;
        gainPending_ = false; lastDown_ = false; recoveryBeforeMs_ = 0;
        if (netStepsDown() == 0) {
            relativeHoldMs_ = float(noGainSumMs_ / noGainTime_);   // the workload the settle period measured
            ladderBaselineMs_ = 0; restoringNoGain_ = false; noGainTime_ = noGainSumMs_ = 0;
        }
        return true; // one rung per notification; PRISMA/host see each change
    }
    // the resolution step after one window when the frame is far over the absolute bound
    const bool farOver = tiersAtFloor() && resolution_ < resolutionSteps_ && absoluteMs_ > 0 &&
                         windowMeanMs_ > absoluteMs_ * 1.4f;
    if (relativeHoldMs_ == 0 &&
        (slowWindows_ >= 2 || (farOver && slowWindows_ >= 1)) && stepDown(windowMeanMs_)) {
        if (depth == 0) {
            // the mean of the slow run's last windows (after a held restore its sustained windows), not only the one
            // that tipped it; never the run's first window, which can straddle the load's onset
            static_assert(sizeof(slowRunMs_) / sizeof(slowRunMs_[0]) == kSustainedWindows);
            const int n = std::min(slowWindows_ - 1, kSustainedWindows);
            float sum = 0;
            for (int i = 0; i < n; ++i) sum += slowRunMs_[(slowWindows_ - i) % kSustainedWindows];
            ladderBaselineMs_ = n > 0 ? sum / float(n) : windowMeanMs_;
        }
        const int nextDepth = netStepsDown();
        if (!lastDown_ && recoveryBeforeMs_ > 0 && sinceChange_ <= kNoGainSettle &&
            nextDepth >= 0 && nextDepth < 9)
            failedRecoveryMs_[nextDepth] = recoveryBeforeMs_;
        recoveryBeforeMs_ = 0;
        slowWindows_ = 0; sinceChange_ = 0; fastTime_ = 0; noGainTime_ = noGainSumMs_ = 0;
        beforeStepMs_ = windowMeanMs_; gainPending_ = true; lastDown_ = true;
        return true;
    }
    // A failed up-step is not retried at the same measured workload.
    const float failed = depth >= 0 && depth < 9 ? failedRecoveryMs_[depth] : 0;
    const bool recoveryHeadroom = failed == 0 || windowMeanMs_ <= failed * (1 - kRecoveryHeadroom);
    if (depth > 0 && recoveryHeadroom &&
        fastTime_ >= kRecover * double(1 << std::min(ups_, 4)) && stepUp()) {
        recoveryBeforeMs_ = windowMeanMs_;
        sinceChange_ = 0; fastTime_ = 0; gainPending_ = false; lastDown_ = false;
        noGainTime_ = noGainSumMs_ = 0;
        if (netStepsDown() == 0) ladderBaselineMs_ = 0;
        return true;
    }
    return false;
}

} // namespace aiverse::render

namespace aiverse::render {

namespace {
constexpr double kRtEma = 0.15;          // smoothing of the GPU time samples
constexpr int kRtSlowSamples = 20;       // above budget this many samples -> one step down
constexpr int kRtFastSamples = 120;      // below kRtFastShare of the budget this many -> one step up (x penalty)
constexpr double kRtFastShare = 0.65;
constexpr int kRtMinGap = 20;            // samples between two changes
constexpr int kRtMaxPenalty = 64;          // a retried step up waits at most 120 x 64 samples
} // namespace

void RtQualityGovernor::reset(const RtReflectionSettings& authored, gfx::RayTracingTier ceiling) {
    authored_ = authored;
    ceiling_ = ceiling;
    level_ = slow_ = fast_ = sinceChange_ = changes_ = 0;
    upPenalty_ = 1;
    lastUpLevel_ = -1;
    ema_ = 0;
    primed_ = locked_ = false;
    applied_ = settingsAt(0);
}

RtReflectionSettings RtQualityGovernor::settingsAt(int level) const {
    RtReflectionSettings s = authored_;
    const auto q8 = [](float v) { return std::clamp(float(std::lround(v * 8.0f)) / 8.0f, 0.25f, 1.0f); };
    s.resolutionScale = q8(s.resolutionScale);
    if (ceiling_ != gfx::RayTracingTier::Full) s.full = false;
    if (level >= 1) s.bounces = 1;
    if (level >= 2) { s.denoiseIterations = std::min(s.denoiseIterations, 2); s.samplesPerPixel = 1; }
    if (level >= 3) s.resolutionScale = std::max(0.25f, q8(s.resolutionScale * 0.75f));
    if (level >= 4) { s.maxRoughness = std::min(s.maxRoughness, 0.35f); s.shadowRays = false; }
    if (level >= 5) s.full = false;
    if (level >= 6) s.resolutionScale = 0.25f;
    return s;
}

gfx::RayTracingTier RtQualityGovernor::tier() const {
    if (offAt(level_)) return gfx::RayTracingTier::Off;
    return applied_.full ? gfx::RayTracingTier::Full : gfx::RayTracingTier::Hybrid;
}

bool RtQualityGovernor::apply(int level) {
    level = std::clamp(level, 0, kLevels - 1);
    if (level == level_) return false;
    level_ = level;
    applied_ = settingsAt(level);
    slow_ = fast_ = sinceChange_ = 0;
    ++changes_;
    return true;
}

bool RtQualityGovernor::update(double gpuMs, double budgetMs) {
    if (!(gpuMs > 0.0) || !(gpuMs < 1000.0) || !(budgetMs > 0.0)) return false;   // no valid sample
    ema_ = primed_ ? ema_ + kRtEma * (gpuMs - ema_) : gpuMs;
    primed_ = true;
    ++sinceChange_;
    if (locked_ || ceiling_ == gfx::RayTracingTier::Off) return false;
    if (ema_ > budgetMs) { ++slow_; fast_ = 0; }
    else if (ema_ < budgetMs * kRtFastShare) { ++fast_; slow_ = 0; }
    else { slow_ = 0; fast_ = 0; }
    if (sinceChange_ < kRtMinGap) return false;
    if (slow_ >= kRtSlowSamples && level_ < kLevels - 1) {
        // A step up that has to be taken back makes the next step up wait longer (no flicker between two levels).
        if (lastUpLevel_ == level_) upPenalty_ = std::min(upPenalty_ * 2, kRtMaxPenalty);
        int next = level_ + 1;
        while (next < kLevels - 1 && settingsAt(next) == settingsAt(level_)) ++next;   // skip no-op steps
        return apply(next);
    }
    if (fast_ >= kRtFastSamples * upPenalty_ && level_ > 0) {
        int next = level_ - 1;
        while (next > 0 && settingsAt(next) == settingsAt(level_) && !offAt(level_)) --next;
        const bool changed = apply(next);
        lastUpLevel_ = level_;
        return changed;
    }
    return false;
}

} // namespace aiverse::render
