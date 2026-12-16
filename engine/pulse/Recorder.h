// Local PULSE flight recorder. One host thread owns the recorder and supplies
// completed intervals. Timings and triggers never enter authoritative state.
#pragma once

#include "Observations.h"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <locale>
#include <memory>
#include <new>
#include <optional>
#include <ostream>
#include <sstream>
#include <string_view>

namespace aiverse::pulse {

// Only stable diagnostic identifiers. Paths, free-form text, control characters
// and overlong identifiers are rejected rather than truncated into collisions.
class Label {
public:
    bool assign(std::string_view id) noexcept {
        size_ = 0;
        if (id.empty() || id.size() > data_.size()) return false;
        for (const char c : id)
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-')) return false;
        id.copy(data_.data(), id.size());
        size_ = static_cast<uint8_t>(id.size());
        return true;
    }
    Label& operator=(std::string_view id) noexcept { assign(id); return *this; }
    std::string_view view() const noexcept { return {data_.data(), size_}; }
private:
    std::array<char, 63> data_{};
    uint8_t size_ = 0;
};

// Exact primary-view inputs before temporal jitter. Do not infer this from eye/yaw alone.
struct OrbitPose {
    std::array<float, 3> target{};
    float distance = 0, pitch = 0, yaw = 0, fovY = 0;
    bool ortho = false;
    float zNear = 0, zFar = 0, halfHeight = 0, aspect = 0;
    std::array<float, 2> shift{};
    int width = 0, height = 0;

    bool valid() const noexcept {
        for (const float v : target) if (!(std::abs(v) <= 1e8f)) return false;
        return width > 0 && width <= 65536 && height > 0 && height <= 65536 &&
            distance > 0 && distance <= 1e8f && std::abs(pitch) <= 1.571f && std::abs(yaw) <= 1e6f &&
            fovY >= 0.001f && fovY <= 3.141f && zNear >= 1e-6f && zNear < zFar && zFar <= 1e10f &&
            halfHeight >= 0 && halfHeight <= 1e8f && aspect >= 0 && aspect <= 128 &&
            std::abs(shift[0]) <= 16 && std::abs(shift[1]) <= 16;
    }
    bool operator==(const OrbitPose&) const = default;
};

struct Frame {
    uint64_t frame = 0;
    std::optional<uint64_t> serial, tick;  // unknown if omitted
    double seconds = 0, ms = 0;           // monotonic start, start-to-start interval
    std::optional<double> bodyMs;         // host work; may include waits
    bool startup = false, hasCamera = false;
    std::array<double, 3> eye{};
    double yaw = 0;                       // radians
    Label region, projectIdentity, mapIdentity;
    bool callbackSerial = false;
    std::optional<OrbitPose> pose;
    std::optional<uint64_t> routeFrame;  // source frame on an explicit view replay
    std::optional<unsigned> shadows, postfx;  // observed renderer quality tiers

    std::optional<float> lod; // observed model LOD scale, including project-defined values
    std::optional<unsigned> textures; // material texture detail 1..3
    std::optional<Pacing> pacing;
    std::optional<Streaming> streaming;
    std::optional<MemorySample> memory;
    ResourceActivity resources;

    bool addEvent(std::string_view id) noexcept {
        for (size_t i = 0; i < eventCount_; ++i)
            if (events_[i].view() == id) return true;
        if (eventCount_ == events_.size() || !events_[eventCount_].assign(id)) return false;
        ++eventCount_;
        return true;
    }
    bool addScope(std::string_view id, double durationMs) noexcept {
        if (!std::isfinite(durationMs) || durationMs < 0) return false;
        for (size_t i = 0; i < scopeCount_; ++i) {
            if (scopes_[i].id.view() != id) continue;
            const double sum = scopes_[i].ms + durationMs;
            if (!std::isfinite(sum)) return false;
            scopes_[i].ms = sum;
            return true;
        }
        if (scopeCount_ == scopes_.size() || !scopes_[scopeCount_].id.assign(id)) return false;
        scopes_[scopeCount_++].ms = durationMs;
        return true;
    }

private:
    friend class Recorder;
    struct Scope { Label id; double ms = 0; };
    std::array<Label, 8> events_{};
    std::array<Scope, 32> scopes_{};
    size_t eventCount_ = 0, scopeCount_ = 0;
};

struct Config {
    size_t preFrames = 900, postFrames = 300;
    double thresholdMs = 1000.0 / 30; // zero disables automatic triggers
};

class Recorder {
    struct Slot { Frame sample; std::optional<double> gpuMs; };
    enum class Trigger { None, Threshold, Manual };

public:
    Recorder() = default;
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;

    static constexpr size_t kMaxFrames = 8192; // includes the trigger itself
    // A failed start preserves an active capture or a previously frozen trace.
    bool start(Config cfg = {}) noexcept {
        if (active_ || cfg.preFrames >= kMaxFrames || cfg.postFrames >= kMaxFrames - cfg.preFrames ||
            !std::isfinite(cfg.thresholdMs) || cfg.thresholdMs < 0) return false;
        const size_t capacity = cfg.preFrames + 1 + cfg.postFrames;
        auto* slots = new (std::nothrow) Slot[capacity];
        if (!slots) return false;
        slots_.reset(slots);
        config_ = cfg;
        capacity_ = capacity;
        first_ = size_ = triggerIndex_ = 0;
        trigger_ = Trigger::None;
        lastSerial_.reset();
        history_ = {};
        marked_ = false;
        active_ = true;
        return true;
    }
    bool active() const noexcept { return active_; }
    bool triggered() const noexcept { return trigger_ != Trigger::None; }
    bool ready() const noexcept { return !active_ && size_ != 0; }
    size_t size() const noexcept { return size_; }
    size_t storageBytes() const noexcept { return capacity_ * sizeof(Slot); }
    void stop() noexcept { active_ = false; }

    // Mark the next accepted frame; a second trigger never moves the window.
    bool mark() noexcept {
        if (!active_ || triggered() || marked_) return false;
        marked_ = true;
        return true;
    }

    // GPU-TWIN: exempt — bounded owner-thread diagnostic control and trace I/O.
    bool record(const Frame& f) noexcept {
        if (!active_ || !std::isfinite(f.ms) || f.ms < 0 || !std::isfinite(f.seconds) || f.seconds < 0 ||
            (f.bodyMs && (!std::isfinite(*f.bodyMs) || *f.bodyMs < 0)) ||
            (f.serial && lastSerial_ && *f.serial <= *lastSerial_)) return false;
        if ((f.pose && (!f.hasCamera || !f.pose->valid())) || (f.routeFrame && !f.pose) ||
            (f.shadows && *f.shadows > 3) || (f.postfx && *f.postfx > 3) ||
            (f.lod && !(*f.lod >= .05f && *f.lod <= 4.f)) ||
            (f.textures && (*f.textures < 1 || *f.textures > 3))) return false;
        if (f.pacing && (!f.bodyMs || !std::isfinite(f.pacing->endFrameMs) ||
                         !std::isfinite(f.pacing->nextFrameMs) || f.pacing->endFrameMs < 0 ||
                         f.pacing->nextFrameMs < 0 ||
                         std::abs(*f.bodyMs + f.pacing->endFrameMs + f.pacing->nextFrameMs - f.ms)
                             > 1e-6 * std::max(1.0, f.ms))) return false;
        if (f.hasCamera && (!std::isfinite(f.yaw) || !std::isfinite(f.eye[0]) ||
                            !std::isfinite(f.eye[1]) || !std::isfinite(f.eye[2]))) return false;
        if (size_) {
            const auto& last = slot(size_ - 1).sample;
            if (f.frame <= last.frame || f.seconds < last.seconds) return false;
        }
        if (f.serial) lastSerial_ = f.serial;
        // Reserve the entire tail even when the ring has already wrapped.
        if (!triggered() && size_ > config_.preFrames) {
            first_ = (first_ + 1) % capacity_;
            --size_;
        }
        Slot& next = slots_[(first_ + size_) % capacity_];
        next.sample = f;
        if (!f.startup) history_.observe(f.frame, f.seconds, f.ms, f.memory);
        next.gpuMs.reset();
        if (!triggered() && (marked_ || (!f.startup && config_.thresholdMs > 0 && f.ms > config_.thresholdMs))) {
            triggerIndex_ = size_;
            trigger_ = marked_ ? Trigger::Manual : Trigger::Threshold;
        }
        ++size_;
        if (triggered() && size_ == triggerIndex_ + 1 + config_.postFrames) stop();
        return true;
    }

    // The host passes only valid completed whole-frame GPU samples. Keep the
    // subscription scoped to this capture. Late results can arrive after stop.
    bool recordGpu(uint64_t serial, double ms) noexcept {
        if (!std::isfinite(ms) || ms < 0) return false;
        for (size_t i = size_; i > 0; --i) {
            Slot& s = slots_[(first_ + i - 1) % capacity_];
            if (!s.sample.serial || *s.sample.serial > serial) continue;
            if (*s.sample.serial != serial || s.gpuMs) return false;
            s.gpuMs = ms;
            return true;
        }
        return false;
    }

    // Copy complete observations into an already allocated, stopped writer.
    // The writer is exclusively owned by the caller until it is handed off.
    bool snapshotTo(Recorder& writer) const noexcept {
        if (&writer == this || writer.active_ || !writer.capacity_ || !size_) return false;
        writer.first_ = 0;
        writer.size_ = std::min(size_, writer.capacity_);
        const size_t offset = size_ - writer.size_;
        for (size_t i = 0; i < writer.size_; ++i) writer.slots_[i] = slot(i + offset);
        writer.trigger_ = triggered() && triggerIndex_ >= offset ? trigger_ : Trigger::None;
        writer.triggerIndex_ = writer.triggered() ? triggerIndex_ - offset : 0;
        writer.history_ = history_;
        return true;
    }

    // Cold path. Preserve the caller's formatting state and write the
    // FrameStalls / GpuPassStats JSONL vocabulary, oldest first.
    bool writeJsonl(std::ostream& out) const {
        if (!ready() || !out) return false;
        std::ostringstream line;
        line.imbue(std::locale::classic());
        line.precision(std::numeric_limits<double>::max_digits10);
        for (size_t i = 0; i < size_; ++i) {
            const auto& s = slot(i);
            const Frame& f = s.sample;
            line.str({});
            line << R"({"f":)" << f.frame;
            if (f.serial) line << R"(,"serial":)" << *f.serial;
            line << R"(,"t":)" << f.seconds << R"(,"ms":)" << f.ms;
            if (f.bodyMs) line << R"(,"body":)" << *f.bodyMs;
            line << R"(,"startup":)" << (f.startup ? "true" : "false") << R"(,"s":{)";
            for (size_t j = 0; j < f.scopeCount_; ++j) {
                if (j) line << ',';
                line << '"' << f.scopes_[j].id.view() << R"(":)" << f.scopes_[j].ms;
            }
            line << R"(},"ctx":{"events":[)";
            for (size_t j = 0; j < f.eventCount_; ++j) {
                if (j) line << ',';
                line << '"' << f.events_[j].view() << '"';
            }
            line << ']';
            if (f.tick) line << R"(,"tick":)" << *f.tick;
            if (!f.region.view().empty()) line << R"(,"region":")" << f.region.view() << '"';
            if (f.callbackSerial) line << R"(,"serialDomain":"callback")";
            if (!f.mapIdentity.view().empty() && !f.projectIdentity.view().empty())
                line << R"(,"mapIdentity":")" << f.mapIdentity.view()
                     << R"(","projectIdentity":")" << f.projectIdentity.view() << '"';
            if (f.hasCamera) line << R"(,"eye":[)" << f.eye[0] << ',' << f.eye[1] << ',' << f.eye[2]
                                  << R"(],"yaw":)" << f.yaw;
            if (f.routeFrame) line << R"(,"routeFrame":)" << *f.routeFrame;
            if (f.shadows) line << R"(,"shadows":)" << *f.shadows;
            if (f.postfx) line << R"(,"postfx":)" << *f.postfx;
            if (f.lod) line << R"(,"lod":)" << *f.lod;
            if (f.textures) line << R"(,"textures":)" << *f.textures;
            if (f.pacing) line << R"(,"pacing":{"endFrameMs":)" << f.pacing->endFrameMs
                               << R"(,"nextFrameMs":)" << f.pacing->nextFrameMs << '}';
            if (f.streaming) {
                const auto& q = *f.streaming;
                line << R"(,"streaming":{"pendingTypes":)" << q.pendingTypes
                     << R"(,"pendingVariants":)" << q.pendingVariants << R"(,"stalls":)" << q.stalls;
                if (q.gpuTextures) line << R"(,"gpuTextures":)" << *q.gpuTextures;
                line << '}';
            }
            if (f.memory) f.memory->write(line);
            f.resources.write(line);
            history_.write(line, f.frame);
            if (f.pose) {
                const auto& p = *f.pose;
                line << R"(,"pose":{"v":1,"target":[)" << p.target[0] << ',' << p.target[1] << ',' << p.target[2]
                     << R"(],"distance":)" << p.distance << R"(,"pitch":)" << p.pitch << R"(,"yaw":)" << p.yaw
                     << R"(,"fovY":)" << p.fovY << R"(,"ortho":)" << (p.ortho ? "true" : "false")
                     << R"(,"near":)" << p.zNear << R"(,"far":)" << p.zFar << R"(,"halfHeight":)" << p.halfHeight
                     << R"(,"aspect":)" << p.aspect << R"(,"shift":[)" << p.shift[0] << ',' << p.shift[1]
                     << R"(],"size":[)" << p.width << ',' << p.height << "]}";
            }
            line << '}';
            if (triggered() && i == triggerIndex_)
                line << R"(,"trigger":")" << (trigger_ == Trigger::Manual ? "manual" : "threshold") << '"';
            line << "}\n";
            if (s.gpuMs) line << R"({"gpu":)" << *f.serial << R"(,"ms":)" << *s.gpuMs << ",\"p\":{}}\n";
            if (!line) return false;
            const auto text = line.str();
            if (!out.write(text.data(), static_cast<std::streamsize>(text.size()))) return false;
        }
        return true;
    }

private:
    const Slot& slot(size_t index) const noexcept { return slots_[(first_ + index) % capacity_]; }
    std::unique_ptr<Slot[]> slots_;
    SessionHistory history_;
    Config config_;
    size_t capacity_ = 0, first_ = 0, size_ = 0, triggerIndex_ = 0;
    Trigger trigger_ = Trigger::None;
    std::optional<uint64_t> lastSerial_;
    bool marked_ = false, active_ = false;
};

} // namespace aiverse::pulse
