// Path request scheduling (NAV stage 2e): a queue of grid path requests with priorities, a search budget per tick
// and a path cache. Many agents ask for paths at once; the scheduler spreads the work over ticks so no tick pays
// for all of them, serves repeated requests from the cache, and answers urgent requests first.
//
// Order: requests are served by effective priority (priority + waited ticks / agingTicks, so old requests are not
// starved), then submit tick, then id. Each tick spends up to budgetPerTick A* expansions across at most maxActive
// searches in that order; a search that runs out of budget keeps its state and continues next tick (GridAStarQuery,
// the same pops and path as gridAStar). Everything is integer and ordered, so the same request stream gives the same
// completions on every machine.
// Cache (GridPathCache): (start, goal) -> path, least recently used entries evicted first. Exact mode drops every
// entry on any grid or link change, so a hit equals a fresh search bit for bit. Cost mode keeps entries a change
// cannot make suboptimal (cells closed or made costlier off the path, links disabled that the path does not use):
// a hit then has the optimal cost but may be a different equal-cost path than a fresh search, and hits depend on the
// request history.
// Grid edits: call gridChanged / linkChanged; active searches restart on the new grid. A full active set finishes its
// searches before new requests start: raise maxActive so urgent requests can overtake started ones.
// GPU: takeBatch hands the next requests in the same order to a batch backend (GpuGridPathQueries kernel AStar, one
// thread per query, max expansions per query) and finishBatch records the results; tests/render/nav_gpu_scheduler
// checks the GPU completions equal the CPU scheduler's bit for bit.
#pragma once
#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <tuple>
#include <vector>
#include "GridLinks.h"
#include "GridPathfinding.h"

namespace aiverse::nav {

enum class PathCacheMode : uint8_t { Off, Exact, Cost };

class GridPathCache {
    struct Entry { GridPath path; uint64_t lastUse = 0; };
    std::map<std::pair<uint32_t, uint32_t>, Entry> entries_;
    size_t capacity_ = 256;
    PathCacheMode mode_ = PathCacheMode::Exact;
    uint64_t clock_ = 0;
public:
    uint64_t hits = 0, misses = 0, evictions = 0, invalidated = 0;
    explicit GridPathCache(size_t capacity = 256, PathCacheMode mode = PathCacheMode::Exact) : capacity_(capacity), mode_(mode) {}
    PathCacheMode mode() const { return mode_; }
    size_t size() const { return entries_.size(); }
    const GridPath* find(uint32_t start, uint32_t goal) {
        if (mode_ == PathCacheMode::Off) return nullptr;
        auto it = entries_.find({start, goal});
        if (it == entries_.end()) { ++misses; return nullptr; }
        ++hits;
        it->second.lastUse = ++clock_;
        return &it->second.path;
    }
    void store(uint32_t start, uint32_t goal, const GridPath& p) {
        if (mode_ == PathCacheMode::Off || !capacity_) return;
        auto& e = entries_[{start, goal}];
        e.path = p; e.lastUse = ++clock_;
        while (entries_.size() > capacity_) {
            auto victim = entries_.begin();
            for (auto it = entries_.begin(); it != entries_.end(); ++it) if (it->second.lastUse < victim->second.lastUse) victim = it;
            entries_.erase(victim);
            ++evictions;
        }
    }
    void clear() { invalidated += entries_.size(); entries_.clear(); }
    // Cells changed on a grid `width` cells wide. opened: some cell became passable or cheaper (any cached path may now
    // be beaten). A closed cell breaks a path through it and every diagonal step of a path that cuts its corner.
    void cellsChanged(const std::vector<uint32_t>& cells, bool opened, uint32_t width) {
        if (mode_ != PathCacheMode::Cost || opened) { clear(); return; }
        std::vector<uint32_t> sorted(cells);
        std::sort(sorted.begin(), sorted.end());
        for (auto it = entries_.begin(); it != entries_.end();) {
            bool hit = false;
            const auto& pc = it->second.path.cells;
            auto has = [&](uint32_t c) { return std::binary_search(sorted.begin(), sorted.end(), c); };
            for (size_t i = 0; i < pc.size() && !hit; ++i) {
                hit = has(pc[i]);
                if (!hit && i + 1 < pc.size()) {
                    const uint32_t a = pc[i], b = pc[i + 1], ax = a % width, ay = a / width, bx = b % width, by = b / width;
                    const bool diag = ax != bx && ay != by && (ax + 1 == bx || bx + 1 == ax) && (ay + 1 == by || by + 1 == ay);
                    if (diag) hit = has(ay * width + bx) || has(by * width + ax);
                }
            }
            // a closed cell can't make an unreachable pair reachable; the closed start or goal itself is in cells
            if (!hit && !it->second.path.found()) hit = std::binary_search(sorted.begin(), sorted.end(), it->first.first) ||
                                                        std::binary_search(sorted.begin(), sorted.end(), it->first.second);
            if (hit) { it = entries_.erase(it); ++invalidated; } else ++it;
        }
    }
    // Link switched (link index as in GridLinks).
    void linkChanged(uint32_t link, bool enabled) {
        if (mode_ != PathCacheMode::Cost || enabled) { clear(); return; }
        for (auto it = entries_.begin(); it != entries_.end();) {
            bool uses = false;
            for (uint32_t v : it->second.path.viaLink) if (v == link + 1) { uses = true; break; }
            if (uses) { it = entries_.erase(it); ++invalidated; } else ++it;
        }
    }
};

struct PathSchedulerConfig {
    uint32_t budgetPerTick = 4096;   // A* expansions per tick (>= 1)
    uint32_t maxActive = 4;          // searches in flight
    uint32_t agingTicks = 30;        // +1 priority per this many waited ticks (0: no aging)
    size_t cacheEntries = 256;
    PathCacheMode cacheMode = PathCacheMode::Exact;
};
struct PathRequestInfo { uint32_t id = 0, start = 0, goal = 0; int32_t priority = 0; uint64_t submitTick = 0; };
struct PathCompletion {
    uint32_t id = 0;
    GridPath path;
    uint64_t submitTick = 0, doneTick = 0;
    uint32_t expansions = 0;   // over every tick of this request (0 for cache hits)
    bool cached = false;
};

class GridPathScheduler {
    struct Active { PathRequestInfo req; std::unique_ptr<GridAStarQuery> q; uint32_t expansions = 0; };
    const NavGrid* grid_ = nullptr;
    const GridLinks* links_ = nullptr;
    PathSchedulerConfig cfg_;
    GridPathCache cache_;
    std::vector<PathRequestInfo> pending_;
    std::vector<Active> active_;
    uint32_t nextId_ = 1;
    int64_t effective(const PathRequestInfo& r, uint64_t tick) const {
        const uint64_t waited = tick > r.submitTick ? tick - r.submitTick : 0;
        return int64_t(r.priority) + (cfg_.agingTicks ? int64_t(waited / cfg_.agingTicks) : 0);
    }
    bool before(const PathRequestInfo& a, const PathRequestInfo& b, uint64_t tick) const {
        const int64_t ea = effective(a, tick), eb = effective(b, tick);
        if (ea != eb) return ea > eb;
        if (a.submitTick != b.submitTick) return a.submitTick < b.submitTick;
        return a.id < b.id;
    }
    void sortPending(uint64_t tick) {
        std::sort(pending_.begin(), pending_.end(), [&](const PathRequestInfo& a, const PathRequestInfo& b) { return before(a, b, tick); });
    }
    void begin(Active& a) {
        a.q = std::make_unique<GridAStarQuery>();
        a.q->begin(*grid_, a.req.start, a.req.goal, links_);
    }
    // Cache hits among pending requests complete at once (no budget).
    void serveHits(uint64_t tick, std::vector<PathCompletion>& out) {
        for (auto it = pending_.begin(); it != pending_.end();) {
            if (const GridPath* p = cache_.find(it->start, it->goal)) {
                out.push_back({it->id, *p, it->submitTick, tick, 0, true});
                it = pending_.erase(it);
            } else ++it;
        }
    }
public:
    GridPathScheduler(const NavGrid& grid, const GridLinks* links = nullptr, PathSchedulerConfig cfg = {})
        : grid_(&grid), links_(links), cfg_(cfg), cache_(cfg.cacheEntries, cfg.cacheMode) {
        if (!cfg_.budgetPerTick) cfg_.budgetPerTick = 1;
        if (!cfg_.maxActive) cfg_.maxActive = 1;
    }
    const PathSchedulerConfig& config() const { return cfg_; }
    GridPathCache& cache() { return cache_; }
    size_t pending() const { return pending_.size(); }
    size_t active() const { return active_.size(); }

    uint32_t submit(uint32_t start, uint32_t goal, int32_t priority, uint64_t tick) {
        const uint32_t id = nextId_++;
        pending_.push_back({id, start, goal, priority, tick});
        return id;
    }
    bool cancel(uint32_t id) {
        for (auto it = pending_.begin(); it != pending_.end(); ++it) if (it->id == id) { pending_.erase(it); return true; }
        for (auto it = active_.begin(); it != active_.end(); ++it) if (it->req.id == id) { active_.erase(it); return true; }
        return false;
    }
    bool setPriority(uint32_t id, int32_t priority) {
        for (auto& r : pending_) if (r.id == id) { r.priority = priority; return true; }
        for (auto& a : active_) if (a.req.id == id) { a.req.priority = priority; return true; }
        return false;
    }
    // The grid changed (cells whose cost changed; opened: some became passable or cheaper).
    void gridChanged(const std::vector<uint32_t>& cells, bool opened) {
        cache_.cellsChanged(cells, opened, grid_->width);
        for (auto& a : active_) { a.expansions += a.q->expanded(); begin(a); }   // restart on the new grid
    }
    // A link was switched in the GridLinks this scheduler searches with.
    void linkChanged(uint32_t link, bool enabled) {
        cache_.linkChanged(link, enabled);
        for (auto& a : active_) { a.expansions += a.q->expanded(); begin(a); }
    }

    // One tick: cache hits, then up to budgetPerTick expansions in priority order.
    std::vector<PathCompletion> tick(uint64_t tick) {
        std::vector<PathCompletion> out;
        serveHits(tick, out);
        sortPending(tick);
        uint32_t budget = cfg_.budgetPerTick;
        for (;;) {
            // fill the active set from the best pending requests
            while (active_.size() < cfg_.maxActive && !pending_.empty()) {
                if (const GridPath* p = cache_.find(pending_.front().start, pending_.front().goal)) {   // finished earlier this tick
                    out.push_back({pending_.front().id, *p, pending_.front().submitTick, tick, 0, true});
                    pending_.erase(pending_.begin());
                    continue;
                }
                Active a;
                a.req = pending_.front();
                pending_.erase(pending_.begin());
                begin(a);
                active_.push_back(std::move(a));
            }
            if (active_.empty() || !budget) break;
            std::stable_sort(active_.begin(), active_.end(), [&](const Active& a, const Active& b) { return before(a.req, b.req, tick); });
            Active& a = active_.front();
            if (!a.q->step(budget)) break;   // budget spent on the most urgent search
            PathCompletion c{a.req.id, a.q->result(), a.req.submitTick, tick, a.expansions + a.q->expanded(), false};
            const uint32_t s = a.req.start, g = a.req.goal;
            cache_.store(s, g, c.path);
            out.push_back(std::move(c));
            active_.erase(active_.begin());
            if (cache_.mode() != PathCacheMode::Off) {   // requests for the same pair are served from the cache now
                const GridPath p = out.back().path;   // a copy: out grows below
                for (auto it = active_.begin(); it != active_.end();)
                    if (it->req.start == s && it->req.goal == g) { ++cache_.hits; out.push_back({it->req.id, p, it->req.submitTick, tick, 0, true}); it = active_.erase(it); }
                    else ++it;
                for (auto it = pending_.begin(); it != pending_.end();)
                    if (it->start == s && it->goal == g) { ++cache_.hits; out.push_back({it->id, p, it->submitTick, tick, 0, true}); it = pending_.erase(it); }
                    else ++it;
            }
        }
        return out;
    }

    // Batch backend (GPU): cache hits complete at once into `hits`; up to `max` further requests leave the queue in
    // scheduling order (requests already in flight on the CPU stay there). Call again after finishBatch until it
    // returns nothing: repeats of a batched request are then served from the cache, as tick() would.
    std::vector<PathRequestInfo> takeBatch(uint64_t tick, size_t max, std::vector<PathCompletion>& hits) {
        serveHits(tick, hits);
        sortPending(tick);
        std::vector<PathRequestInfo> batch;
        std::vector<PathRequestInfo> rest;
        for (const auto& r : pending_) {
            bool repeat = false;   // a repeat of a batched request waits for its cached result (as tick() serves it)
            for (const auto& b : batch) repeat |= b.start == r.start && b.goal == r.goal;
            if (batch.size() < max && !repeat) batch.push_back(r); else rest.push_back(r);
        }
        pending_ = std::move(rest);
        return batch;
    }
    PathCompletion finishBatch(const PathRequestInfo& r, GridPath path, uint32_t expansions, uint64_t tick) {
        cache_.store(r.start, r.goal, path);
        return {r.id, std::move(path), r.submitTick, tick, expansions, false};
    }
};

} // namespace aiverse::nav
