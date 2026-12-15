#pragma once
// Local diagnostic capture for the standalone client. Only the presentation host owns
// this state. No telemetry upload, gameplay state, raw user input or project paths.
#include "ClientPulseRoute.h"
#include "ClientPulseRecovery.h"
#include "engine/pulse/Identity.h"
#include "engine/pulse/PlatformTiming.h"
#include "engine/gfx/GpuTimingRouter.h"
#include "engine/platform/StagedWrite.h"
#include "engine/platform/ThreadCpuClock.h"
#include "engine/pulse/Recorder.h"
#include "engine/pulse/SourceScopes.h"
#include "engine/render/Math3D.h"

#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>

namespace aiverse::client {

class ClientPulse {
    using Clock = std::chrono::steady_clock;
    pulse::Recorder recorder_;
#if !defined(__EMSCRIPTEN__)
    std::unique_ptr<ClientPulseRecovery> recovery_;
#endif
    bool isolatedTimer_ = false;
    unsigned remainingGameplay_ = 0;
    std::optional<double> threadStart_;
    pulse::Frame pending_{};
    std::string destination_;
    Clock::time_point origin_{}, started_{}, finished_{};
    std::optional<Clock::time_point> afterFrame_, lastMemory_;
    uint64_t nextFrame_ = 0, lastSerial_ = 0;
    bool pendingFrame_ = false, awaitingView_ = true;
    gfx::GpuTimingRouter::Subscriber subscriber_ = 0;
    // Bound the client share of the device's 64 outstanding queries. Never wait for the GPU.
    std::array<uint64_t, 8> requests_{};

    template<class Device>
    void collect(Device& dev) {
        if (!subscriber_) return;
        auto& router = dev.gpuTimingRouter();
        router.poll(dev);
        for (const auto& result : router.take(subscriber_)) {
            // Some desktop GL elapsed queries complete with zero even for
            // submitted draws. Treat sub-resolution samples as missing.
            if (result.valid && (!isolatedTimer_ || result.milliseconds > 0))
                recorder_.recordGpu(result.tag, result.milliseconds);
        }
    }
    template<class Device>
    void detach(Device& dev) {
        if (subscriber_) dev.gpuTimingRouter().unsubscribe(subscriber_);
        subscriber_ = 0;
    }
public:
    ClientPulseRoute route;
    pulse::Label projectIdentity, mapIdentity;

    void enableRecovery(const char* directory) noexcept {
        if (!directory || !*directory) return;
#if !defined(__EMSCRIPTEN__)
        try {
            recovery_ = std::make_unique<ClientPulseRecovery>(directory);
            return;
        } catch (...) {}
#endif
        std::fprintf(stderr, "[pulse] recovery requires a fresh native directory\n");
    }

    ~ClientPulse() { pulse::platformTiming = {}; }

    // GPU-TWIN: exempt — optional diagnostics, clock sampling and trace I/O only.
    template<class Device>
    static std::unique_ptr<ClientPulse> start(Device& dev, const char* destination,
            const char* threshold, bool tagGpu, bool isolatedTimer = false,
            const char* gameplayFrames = nullptr) noexcept {
        if (!destination || !*destination) return {};
        try {
            double ms = 0;
            if (threshold && *threshold) {
                char* end = nullptr;
                ms = std::strtod(threshold, &end);
                if (*end || !std::isfinite(ms) || ms < 0) {
                    std::fprintf(stderr, "[pulse] invalid threshold; capture disabled\n");
                    return {};
                }
            }
            unsigned limit = 0;
            if (gameplayFrames && *gameplayFrames) {
                const auto end = gameplayFrames + std::string_view(gameplayFrames).size();
                const auto parsed = std::from_chars(gameplayFrames, end, limit);
                if (parsed.ec != std::errc{} || parsed.ptr != end || !limit || limit > 1800 || ms != 0) {
                    std::fprintf(stderr, "[pulse] expected 1-1800 gameplay frames and no threshold\n");
                    return {};
                }
            }
            auto capture = std::make_unique<ClientPulse>();
            capture->remainingGameplay_ = limit;
            capture->destination_ = destination;
            if (!capture->recorder_.start({.preFrames=1800, .postFrames=300, .thresholdMs=ms})) return {};
            capture->isolatedTimer_ = isolatedTimer;
            if (tagGpu) capture->subscriber_ = dev.gpuTimingRouter().subscribe();
            return capture;
        } catch (...) {
            std::fprintf(stderr, "[pulse] capture unavailable\n");
            return {};
        }
    }

    template<class Device>
    pulse::Frame* begin(Device& dev, Clock::time_point now, bool startup) noexcept {
        // A start-to-start interval belongs to the previous callback, including any
        // present/acquire stalls after its body. Simulation dt can be paused or clamped.
        const auto threadNow = platform::threadCpuMilliseconds();
        [[maybe_unused]] const bool completedFrame = pendingFrame_;
        if (pendingFrame_) {
            pending_.ms = std::chrono::duration<double, std::milli>(now - started_).count();
            if (afterFrame_ && *afterFrame_ <= now) {
                pending_.pacing = pulse::Pacing{
                    std::chrono::duration<double, std::milli>(*afterFrame_ - finished_).count(),
                    std::chrono::duration<double, std::milli>(now - *afterFrame_).count()};
            }
            afterFrame_.reset();
            if (threadStart_ && threadNow && *threadNow >= *threadStart_ &&
                *threadNow - *threadStart_ <= pending_.ms)
                pending_.addScope("platform.threadCpu", *threadNow - *threadStart_);
            pulse::platformTiming.flush(pending_);
            const bool accepted = recorder_.record(pending_);
            route.recorded(pending_, accepted);
            // A tab can disappear without a shutdown event. Only charge
            // completed gameplay intervals, never startup or a rejected sample.
            if (accepted && !pending_.startup && remainingGameplay_ && --remainingGameplay_ == 0)
                recorder_.stop();
            if (route.complete() || route.failed()) recorder_.stop();
            pendingFrame_ = false;
        }
        try { collect(dev); } catch (...) { detach(dev); }
#if !defined(__EMSCRIPTEN__)
        if (recovery_ && completedFrame && (nextFrame_ == 1 || nextFrame_ % 30 == 0 || !recorder_.active()))
            recovery_->offer(recorder_);
#endif
        if (!recorder_.active()) { pulse::platformTiming.enabled = false; return nullptr; }
        pulse::platformTiming.enabled = true;
        if (!nextFrame_) origin_ = now;
        threadStart_ = threadNow;
        started_ = now;
        pending_ = {};
        pending_.frame = ++nextFrame_;
        pending_.seconds = std::chrono::duration<double>(now - origin_).count();
        pending_.startup = startup;
        if (startup) awaitingView_ = true;
        // GL33 may not publish a native serial. Use one explicit callback
        // domain throughout an isolated GL run, including failed queries.
        pending_.callbackSerial = isolatedTimer_;
        const uint64_t serial = isolatedTimer_ ? nextFrame_ : dev.frameSerial();
        if (serial > lastSerial_) {
            pending_.serial = lastSerial_ = serial;
            if (subscriber_) {
                try {
                    auto& router = dev.gpuTimingRouter();
                    auto& slot = requests_[nextFrame_ % requests_.size()];
                    if (slot) router.cancel(subscriber_, slot);
                    slot = (!isolatedTimer_ || router.subscribers() == 1) &&
                        router.request(dev, subscriber_, serial) ? serial : 0;
                } catch (...) { detach(dev); }
            }
        }
        pendingFrame_ = true;
        return &pending_;
    }

    void finish(Clock::time_point now) noexcept {
        if (!pendingFrame_) return;
        finished_ = now;
        pending_.bodyMs = std::chrono::duration<double, std::milli>(now - started_).count();
    }

    // One callback immediately after device.endFrame. A host-only overlay may
    // submit multiple frames between game callbacks. Keep the first boundary.
    void afterFrame(Clock::time_point now) noexcept {
        if (pendingFrame_ && pending_.bodyMs && !afterFrame_ && now >= finished_) afterFrame_ = now;
    }

    // Published engine system labels from registered systems. All other
    // registrations (including game-provided ones) are emitted as stable IDs.
    inline static constexpr std::string_view publicSystems[] = {
        "economy", "fields", "production", "construction", "settlers", "lanes", "garrison",
        "waves", "neutrals", "dungeon", "orders", "mech", "abilities", "effects", "originals",
        "fidelity", "targeting", "fieldops", "weapon.cadence", "movement", "transit", "weapons",
        "projectiles", "encounters", "commerce", "raid", "progression", "environment", "death",
        "capture", "creep", "gridfields", "vision", "environment3", "modes", "victory", "triggers",
        "scripts", "matchstats", "traffic", "outcome", "nativeModules", "nereid.sphere.drift"
    };

    bool ready() const noexcept { return recorder_.ready(); }
    pulse::Frame* pending() noexcept { return pendingFrame_ ? &pending_ : nullptr; }

    bool memoryDue(Clock::time_point now) noexcept {
        if (!pendingFrame_ || pending_.startup ||
            (lastMemory_ && now - *lastMemory_ < std::chrono::milliseconds(500))) return false;
        lastMemory_ = now;
        return true;
    }

    static std::optional<uint64_t> bytesFromMiB(double mib) noexcept {
        const double bytes = mib * 1048576.0;
        if (!(bytes >= 0 && bytes < 9007199254740992.0)) return {};
        return static_cast<uint64_t>(bytes);
    }

    // Durations are nested within their existing stage, never additive to it.
    template<class Operation>
    static void measure(pulse::Frame* sample, std::string_view label, Operation&& operation) {
        if (!sample) { operation(); return; }
        const auto start = Clock::now();
        operation();
        sample->addScope(label, std::chrono::duration<double, std::milli>(Clock::now() - start).count());
    }

    template<class Operation>
    static void measureType(pulse::Frame* sample, pulse::ResourceKind kind, uint16_t type, Operation&& operation) {
        if (!sample) { operation(); return; }
        const auto start = Clock::now();
        operation();
        const double ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        sample->resources.add(kind, type, ms);
        if (auto* sources = pulse::SourceScopes::active()) sources->resource(type, ms);
        if (kind == pulse::ResourceKind::Wait) sample->addScope("stream.wait", ms);
    }

    void camera(pulse::Frame& sample, const render::Camera& cam, int width, int height) {
        if (!sample.startup && awaitingView_) {
            sample.addEvent("first_view");
            awaitingView_ = false;
        }
        const auto eye = cam.eye();
        float yaw = cam.yaw;
        if (cam.usePose) {
            // Match renderbench's orbit convention: yaw zero looks down -Z.
            auto forward = cam.rotation.rotate({0, 0, -1});
            if (forward.x*forward.x + forward.z*forward.z < 1e-10f)
                forward = cam.rotation.rotate({0, 1, 0});
            yaw = std::atan2(-forward.x, -forward.z);
        }
        if (std::isfinite(eye.x) && std::isfinite(eye.y) && std::isfinite(eye.z) && std::isfinite(yaw)) {
            sample.eye = {eye.x, eye.y, eye.z};
            sample.yaw = yaw;
            sample.hasCamera = true;
            if (!cam.usePose && !cam.useFrustumTangents && !cam.obliqueClip && !cam.jitter.x && !cam.jitter.y) {
                const pulse::OrbitPose pose{{cam.target.x, cam.target.y, cam.target.z}, cam.distance, cam.pitch,
                    cam.yaw, cam.fovY, cam.ortho, cam.zNear, cam.zFar, cam.orthoHalfHeightOverride,
                    cam.designAspect, {cam.lensShift.x, cam.lensShift.y}, width, height};
                if (pose.valid()) sample.pose = pose;
            }
        }
    }

    template<class Device>
    bool shutdown(Device& dev) noexcept {
        // No subsequent callback exists for the last interval. Never fabricate its duration.
        try { collect(dev); } catch (...) {}
        detach(dev);
        recorder_.stop();
        pulse::platformTiming = {};
#if !defined(__EMSCRIPTEN__)
        recovery_.reset();
#endif
        if (!recorder_.size() || !route.publishable()) return false;
        try {
            std::ostringstream stream;
            if (!recorder_.writeJsonl(stream)) return false;
            platform::writeNewFileDurably(destination_, stream.str(), "PULSE");
            return true;
        } catch (...) {
            return false; // Do not leak paths or fail the host's shutdown.
        }
    }
};

} // namespace aiverse::client
