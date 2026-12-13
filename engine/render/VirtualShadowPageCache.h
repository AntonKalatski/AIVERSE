// Projection-independent virtual shadow page residency. Physical allocation,
// LRU and generation ownership remain in the existing RHI VT cache.
// A Policy supplies Page, Frame, Bounds, Request, table dimensions and
// preserves(old,new,page). Page::key must be stable for pending completion;
// distinct active pages must have distinct keys. No light-specific math.
#pragma once
#include "engine/gfx/VirtualTexturePages.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace aiverse::render {
inline constexpr int kVirtualShadowPageTexels=128;
inline constexpr int kVirtualShadowMaxPhysicalPages=4096;
// Fixed per-renderer reservation policy; split directional can hold two
// persistent pools simultaneously. Actual GPU bytes are additionally
// charged to the existing device allocation budget by each atlas.
struct VirtualShadowPoolBudget {
    int total=2304,directionalPerDomain=1024,local=256;
    bool valid()const noexcept{
        return total>0&&total<=kVirtualShadowMaxPhysicalPages&&
            directionalPerDomain>0&&local>0&&
            int64_t(directionalPerDomain)*2+local<=total;
    }
};
inline constexpr size_t kVirtualShadowMaxRequests=65536;
inline constexpr size_t kVirtualShadowMaxExcludedBounds=256;

template<class Page>
struct VirtualShadowPageJob {
    Page page;
    gfx::VirtualPageAllocation allocation;
};
struct VirtualShadowPlanStats {
    size_t requested = 0, readyBeforePlan = 0, missingBeforePlan = 0;
    size_t scheduled = 0, deferred = 0, invalid = 0, omitted = 0, excluded = 0;
};

// CPU residency adapter for render-generated pages. The RHI owner MUST call
// mutation/scheduling at an ordered GPU boundary (or after retiring previous
// table readers); a pending write is never evicted/recycled until its actual
// completion/cancellation. The adapter does not provide GPU synchronization.
// Metadata holds only absolute coordinates and invalidation identity;
// physical mappings, pending ownership, LRU and generation IDs are in the
// existing VirtualTexturePageCache.
template<class Policy>
class VirtualShadowPageCache {
public:
    using Page=typename Policy::Page;
    using Frame=typename Policy::Frame;
    using Bounds=typename Policy::Bounds;
    using Request=typename Policy::Request;
    using Job=VirtualShadowPageJob<Page>;
    bool initialize(int physicalPages) {
        if (pages_.stats().capacity || physicalPages < 1 || physicalPages > kVirtualShadowMaxPhysicalPages)
            return false;
        if (!pages_.initialize(Policy::tilesX, Policy::tilesY,
                               1, Policy::layers, physicalPages)) return false;
        slots_.resize(size_t(physicalPages));
        scratch_.reserve(kVirtualShadowMaxRequests);
        return true;
    }
    // Only after the GPU owner retired all work referencing this atlas/table.
    void resetAfterGpuRetired() {
        pages_.clear();
        slots_.clear();
        scratch_.clear();
        excluded_.clear();coverageValid_=true;
        frame_ = {};
        planStats_ = {};
    }

    bool setFrame(const Frame& f) {
        if (slots_.empty() || !f.valid()) return false;
        invalidateIf([&](Page p) { return !Policy::preserves(frame_,f,p); });
        frame_ = f;
        return true;
    }

    void invalidateAll() { invalidateIf([](Page) { return true; }); }

    // Projection-specific footprints of both old and new caster bounds. Invalid
    // coverage must invalidate conservatively rather than preserve bad depth.
    void invalidateCaster(Bounds oldBounds, Bounds newBounds) {
        if (!oldBounds.valid() || !newBounds.valid()) {
            invalidateAll();
            return;
        }
        invalidateIf([&](Page p) {
            return oldBounds.touches(p) || newBounds.touches(p);
        });
    }

    // Apply BEFORE completing outstanding writes. Removing an exclusion
    // permits fresh scheduling, never resurrects its old physical mapping.
    bool setExcludedBounds(std::span<const Bounds> bounds) {
        if(bounds.size()>kVirtualShadowMaxExcludedBounds||
           std::any_of(bounds.begin(),bounds.end(),[](const auto& b){return !b.valid();})){
            invalidateAll();excluded_.clear();coverageValid_=false;return false;
        }
        excluded_.assign(bounds.begin(),bounds.end());coverageValid_=true;
        if(!excluded_.empty())
            invalidateIf([&](Page p){return pageExcluded(p,excluded_);});
        return true;
    }

    gfx::VirtualPageAllocation resolve(Page p) const {
        if (!coverageValid_||!frame_.contains(p)) return {};
        const auto a = pages_.resolve(p.key());
        if (!a.valid() || size_t(a.physicalSlice) >= slots_.size()) return {};
        const auto& s = slots_[size_t(a.physicalSlice)];
        return s.page == p && s.generation == a.generation && !s.stale
            ? a : gfx::VirtualPageAllocation{};
    }

    // Requests can be duplicated (filter neighbours, multiple receivers).
    // Count each unique key once; retain highest priority; deterministic ties.
    // Pin the highest-priority visible resident set while reserving misses so
    // a camera pan does not evict pages it is about to reuse.
    void plan(std::span<const Request> requests, size_t pageBudget,
              std::vector<Job>& out) {
        out.clear();
        scratch_.clear();
        planStats_ = {};
        if (!coverageValid_ || !frame_.valid() || slots_.empty()) return;
        const size_t count = std::min(requests.size(), kVirtualShadowMaxRequests);
        planStats_.omitted = requests.size() - count;
        for (size_t i = 0; i < count; ++i) {
            const auto& r = requests[i];
            if(!frame_.contains(r.page))++planStats_.invalid;
            else if(pageExcluded(r.page,excluded_))++planStats_.excluded;
            else scratch_.push_back(r);
        }
        std::sort(scratch_.begin(), scratch_.end(), [](const auto& a, const auto& b) {
            if (a.page == b.page) return a.priority > b.priority;
            return a.page < b.page;
        });
        scratch_.erase(std::unique(scratch_.begin(), scratch_.end(),
            [](const auto& a, const auto& b) { return a.page == b.page; }), scratch_.end());
        std::sort(scratch_.begin(), scratch_.end(), [](const auto& a, const auto& b) {
            if (a.priority != b.priority) return a.priority > b.priority;
            return a.page < b.page;
        });
        planStats_.requested = scratch_.size();
        const size_t admitted = std::min(scratch_.size(), slots_.size());
        for (size_t i = 0; i < scratch_.size(); ++i) {
            const auto p = scratch_[i].page;
            if (resolve(p).valid()) {
                ++planStats_.readyBeforePlan;
                if (i < admitted) { pages_.touch(p.key()); pages_.pin(p.key()); }
            } else {
                ++planStats_.missingBeforePlan;
            }
        }
        const size_t budget = std::min(pageBudget, slots_.size());
        for (size_t i = 0; i < admitted && out.size() < budget; ++i) {
            const auto p = scratch_[i].page;
            if (resolve(p).valid()) continue;
            const auto a = pages_.reserve(p.key());
            if (!a.valid() || !a.needsUpload) continue;
            slots_[size_t(a.physicalSlice)] = {p, a.generation, false};
            out.push_back({p, a});
        }
        for (size_t i = 0; i < admitted; ++i)
            if (resolve(scratch_[i].page).valid()) pages_.pin(scratch_[i].page.key(), false);
        planStats_.scheduled = out.size();
        // Pre-plan misses that did not become new jobs (including pending).
        planStats_.deferred = planStats_.missingBeforePlan - planStats_.scheduled;
    }

    // Called after the corresponding GPU render really completed, or after
    // cancellation guarantees it can no longer write. A dirty pending page
    // cannot publish even if the original render succeeded.
    bool finish(const Job& job, bool success) {
        const auto a = job.allocation;
        if (!a.valid() || !job.page.valid() || size_t(a.physicalSlice) >= slots_.size())
            return false;
        auto& slot = slots_[size_t(a.physicalSlice)];
        if (slot.page != job.page || slot.generation != a.generation) return false;
        const bool publish = success && !slot.stale && frame_.contains(job.page);
        if (!pages_.complete(job.page.key(), a, publish)) return false;
        if (!publish) slot = {};
        return publish;
    }

    // The existing VirtualTexturePageTable consumes this exact residency.
    // Projection policy defines logical layers, with one VT mip per layer. Its dirty rows
    // must be fully synchronized before binding a changed table to shaders.
    const gfx::VirtualTexturePageCache& residency() const { return pages_; }
    gfx::VirtualPageStats stats() const { return pages_.stats(); }
    const VirtualShadowPlanStats& planStats() const { return planStats_; }

private:
    static bool pageExcluded(Page page,std::span<const Bounds> bounds){
        return std::any_of(bounds.begin(),bounds.end(),[&](const auto& b){return b.touches(page);});
    }
    struct SlotIdentity {
        Page page;
        uint64_t generation = 0;
        bool stale = false;
    };
    template<class Predicate>
    void invalidateIf(Predicate predicate) {
        for (auto& s : slots_) {
            if (!s.generation || !predicate(s.page)) continue;
            if (pages_.evict(s.page.key())) s = {};
            else s.stale = true; // pending: wait for actual completion
        }
    }
    gfx::VirtualTexturePageCache pages_;
    std::vector<SlotIdentity> slots_;
    std::vector<Request> scratch_;
    std::vector<Bounds> excluded_;
    bool coverageValid_=true;
    Frame frame_;
    VirtualShadowPlanStats planStats_;
};

} // namespace aiverse::render
