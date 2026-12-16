// Bounded diagnostics for a single PULSE capture. No project names or file paths.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <ostream>
#include <string_view>

namespace aiverse::pulse {

struct Pacing {
    double endFrameMs, nextFrameMs;
};

struct Streaming {
    uint64_t pendingTypes, pendingVariants, stalls;
    std::optional<uint64_t> gpuTextures;
};

struct MemorySample {
    std::optional<uint64_t> processBytes, availableBytes;
    // Live direct renderer allocations with known sizes. Never total device usage.
    std::optional<uint64_t> textureBytes, bufferBytes, unknownTextures, unknownBuffers;

    // Mirrors platform::memoryVitals. Heap capacity and physical footprint have
    // different meanings and are never exported under an RSS label.
    static constexpr std::string_view metric() {
#if defined(__EMSCRIPTEN__)
        return "wasmHeapBytes";
#elif defined(__APPLE__)
        return "footprintBytes";
#elif defined(_WIN32)
        return "workingSetBytes";
#else
        return "rssBytes";
#endif
    }

    void write(std::ostream& out) const {
        bool started = false;
        auto field = [&](std::string_view name, std::optional<uint64_t> value) {
            if (!value) return;
            out << (started ? "," : R"(,"memory":{)") << '"' << name << R"(":)" << *value;
            started = true;
        };
        field(metric(), processBytes);
        field("availableBytes", availableBytes);
        field("textureBytes", textureBytes);
        field("bufferBytes", bufferBytes);
        field("unknownTextures", unknownTextures);
        field("unknownBuffers", unknownBuffers);
        if (started) out << '}';
    }
};

enum class ResourceKind : uint8_t { Prepare, Load, Wait };

// One type index belongs to the rules table of this build. Store at most four
// associations, preferring blocking transitions and then slower host work.
class ResourceActivity {
    struct Entry {
        ResourceKind kind;
        uint16_t type;
        uint32_t count;
        double ms;
    };
    std::array<Entry, 4> entries_{};
    size_t size_ = 0;

    static bool lowerPriority(const Entry& a, const Entry& b) noexcept {
        if ((a.kind == ResourceKind::Wait) != (b.kind == ResourceKind::Wait))
            return b.kind == ResourceKind::Wait;
        return a.ms < b.ms;
    }
public:
    bool add(ResourceKind kind, uint16_t type, double ms) noexcept {
        if (!std::isfinite(ms) || ms < 0 || kind > ResourceKind::Wait) return false;
        for (size_t i = 0; i < size_; ++i) {
            auto& e = entries_[i];
            if (e.kind != kind || e.type != type) continue;
            if (e.count == std::numeric_limits<uint32_t>::max() || !std::isfinite(e.ms + ms)) return false;
            e.ms += ms;
            ++e.count;
            return true;
        }
        const Entry item{kind, type, 1, ms};
        if (size_ < entries_.size()) entries_[size_++] = item;
        else {
            auto lowest = std::min_element(entries_.begin(), entries_.end(), lowerPriority);
            if (!lowerPriority(*lowest, item)) return false;
            *lowest = item;
        }
        return true;
    }

    void write(std::ostream& out) const {
        if (!size_) return;
        out << R"(,"resources":[)";
        for (size_t i = 0; i < size_; ++i) {
            const auto& e = entries_[i];
            const char* kind = e.kind == ResourceKind::Wait ? "type_wait" :
                               e.kind == ResourceKind::Load ? "type_load" : "type_prepare";
            if (i) out << ',';
            out << R"({"kind":")" << kind << R"(","id":"type.)" << e.type
                << R"(","count":)" << e.count << R"(,"ms":)" << e.ms << '}';
        }
        out << ']';
    }
};

// GPU-TWIN: exempt — bounded host trace bookkeeping. Sorting occurs only at export.
class SessionHistory {
    struct Point {
        uint64_t frame;
        double time;
        uint64_t bytes;
    };
    static constexpr size_t window = 120;
    using Window = std::array<double, window>;
    Window firstMs_{}, recentMs_{};
    uint64_t frames_ = 0, samples_ = 0;
    Point first_{}, last_{}, firstMemory_{}, lastMemory_{}, peakMemory_{};

    static double p95(Window values) {
        std::sort(values.begin(), values.end());
        return values[(window * 95 + 99) / 100 - 1];
    }
public:
    void observe(uint64_t frame, double seconds, double ms, const std::optional<MemorySample>& memory) noexcept {
        last_ = {frame, seconds, 0};
        if (!frames_) first_ = last_;
        if (frames_ < window) firstMs_[frames_] = ms;
        recentMs_[frames_ % window] = ms;
        ++frames_;
        if (!memory || !memory->processBytes) return;
        lastMemory_ = {frame, seconds, *memory->processBytes};
        if (!samples_) firstMemory_ = lastMemory_;
        if (!samples_ || lastMemory_.bytes > peakMemory_.bytes) peakMemory_ = lastMemory_;
        ++samples_;
    }

    void write(std::ostream& out, uint64_t frame) const {
        if (!frames_ || last_.frame != frame) return;
        if (frames_ >= 2 * window) {
            out << R"(,"frameHistory":{"frames":)" << frames_ << R"(,"windowFrames":)" << window
                << R"(,"firstP95Ms":)" << p95(firstMs_) << R"(,"lastP95Ms":)" << p95(recentMs_)
                << R"(,"firstTime":)" << first_.time << R"(,"lastTime":)" << last_.time
                << R"(,"firstFrame":)" << first_.frame << R"(,"lastFrame":)" << last_.frame << '}';
        }
        if (samples_) {
            out << R"(,"memoryHistory":{"metric":")" << MemorySample::metric() << R"(","samples":)" << samples_
                << R"(,"firstBytes":)" << firstMemory_.bytes << R"(,"lastBytes":)" << lastMemory_.bytes
                << R"(,"peakBytes":)" << peakMemory_.bytes << R"(,"firstTime":)" << firstMemory_.time
                << R"(,"lastTime":)" << lastMemory_.time << R"(,"peakTime":)" << peakMemory_.time
                << R"(,"firstFrame":)" << firstMemory_.frame << R"(,"lastFrame":)" << lastMemory_.frame
                << R"(,"peakFrame":)" << peakMemory_.frame << '}';
        }
    }
};

} // namespace aiverse::pulse
