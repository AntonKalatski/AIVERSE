// Owner-thread attribution of host elapsed time, nested within the ordinary
// frame scopes. No binding to an ECS world, allocator, VM or simulation clock.
#pragma once
#include "Recorder.h"
#include "engine/core/HashPrimitives.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <span>

namespace aiverse::pulse {

// GPU-TWIN: exempt — bounded host timing and formatting for diagnostic I/O.
class SourceScopes {
public:
    using Clock = std::chrono::steady_clock;
    enum class Kind : uint8_t { System, SimLua, ViewLua, UiLua, Resource };

private:
    struct Entry {
        Kind kind;
        uint64_t id;
        int line;
        double ms;
    };

    template<size_t N>
    struct Bucket {
        std::array<Entry, N> entries;
        size_t used = 0;
        bool add(Entry value) noexcept {
            for (size_t i = 0; i < used; ++i) {
                Entry& e = entries[i];
                if (e.kind == value.kind && e.id == value.id && e.line == value.line) {
                    e.ms += value.ms;
                    return true;
                }
            }
            if (used == N) return false;
            entries[used++] = value;
            return true;
        }

        void emit(SourceScopes& owner, size_t limit) noexcept {
            const size_t count = std::min(limit, used);
            std::partial_sort(entries.begin(), entries.begin() + count, entries.begin() + used,
                [](const Entry& a, const Entry& b) {
                    if (a.ms != b.ms) return a.ms > b.ms;
                    if (a.kind != b.kind) return a.kind < b.kind;
                    if (a.id != b.id) return a.id < b.id;
                    return a.line < b.line;
                });
            for (size_t i = 0; i < count; ++i) owner.emit(entries[i]);
        }
    };

    inline static thread_local SourceScopes* current_ = nullptr;
    SourceScopes* previous_;
    Frame& frame_;
    std::span<const std::string_view> publicSystems_;
    Bucket<96> systems_;
    Bucket<64> functions_;
    Bucket<32> resources_;
    unsigned calls_ = 0;
    bool truncated_ = false;

    void emit(const Entry& e) noexcept {
        char label[64];
        const auto id = static_cast<unsigned long long>(e.id);
        int size;
        if (e.kind == Kind::System) {
            // Only literal labels approved by the host. Arbitrary registrations
            // (including project or mod names) never leave as clear text.
            size = std::snprintf(label, sizeof label, "ecs.id.%016llx", id);
            for (const auto name : publicSystems_) {
                if (name.size() <= 59 && fnv1a64(name) == e.id) {
                    size = std::snprintf(label, sizeof label, "ecs.%.*s", int(name.size()), name.data());
                    break;
                }
            }
        } else if (e.kind == Kind::Resource) {
            size = std::snprintf(label, sizeof label, "resource.type.%llu", id);
        } else {
            const char* vm = e.kind == Kind::SimLua ? "sim" : e.kind == Kind::ViewLua ? "view" : "ui";
            size = std::snprintf(label, sizeof label, "lua.%s.%016llx.L%d", vm, id, e.line);
        }
        if (size <= 0 || size_t(size) >= sizeof label || !frame_.addScope(label, e.ms)) truncated_ = true;
    }

public:
    explicit SourceScopes(Frame& frame, std::span<const std::string_view> publicSystems = {}) noexcept
        : previous_(current_), frame_(frame), publicSystems_(publicSystems) {
        current_ = this;
    }
    SourceScopes(const SourceScopes&) = delete;
    SourceScopes& operator=(const SourceScopes&) = delete;
    ~SourceScopes() {
        current_ = previous_;
        systems_.emit(*this, 4);
        functions_.emit(*this, 3);
        resources_.emit(*this, 2);
        if (truncated_) frame_.addEvent("source_limit");
    }

    static SourceScopes* active() noexcept { return current_; }

    // One callback may run many ticks or dispatch a pathological event loop.
    // Once exhausted, remaining work runs without extra timing or VM queries.
    bool admit() noexcept {
        if (calls_ == 2048) { truncated_ = true; return false; }
        ++calls_;
        return true;
    }

    void resource(uint16_t type, double ms) noexcept {
        if (admit() && !resources_.add({Kind::Resource, type, 0, ms})) truncated_ = true;
    }

    void function(Kind vm, uint64_t source, int line, double ms) noexcept {
        if (!functions_.add({vm, source, line, ms})) truncated_ = true;
    }

    class System {
        SourceScopes* owner_;
        uint64_t id_;
        Clock::time_point start_;
    public:
        explicit System(std::string_view name) noexcept : owner_(current_) {
            if (!owner_) return;
            if (name.empty() || name.size() > 256 || !owner_->admit()) {
                owner_ = nullptr;
                return;
            }
            id_ = fnv1a64(name);
            start_ = Clock::now();
        }
        System(const System&) = delete;
        System& operator=(const System&) = delete;
        ~System() {
            if (!owner_) return;
            const double ms = std::chrono::duration<double, std::milli>(Clock::now() - start_).count();
            if (!owner_->systems_.add({Kind::System, id_, 0, ms})) owner_->truncated_ = true;
        }
    };
};

} // namespace aiverse::pulse
