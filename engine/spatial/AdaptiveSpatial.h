#pragma once
#include "Bvh.h"
#include "HierarchicalSpatial.h"
#include <variant>

namespace aiverse::lib::algorithms {

// CPU snapshot facade. The automatic policy is deterministic, not a measured
// performance guarantee. This index owns only derived bounds and IDs.
template<std::size_t N, class Id = uint64_t>
class AdaptiveSpatial {
public:
    using Tree = Bvh<N, Id>;
    using Tree4 = Bvh<N, Id, 4>;
    using Tree8 = Bvh<N, Id, 8>;
    using Grid = SpatialHash<N, Id>;
    using MultiGrid = HierarchicalSpatial<N, Id>;
    using Point = typename Tree::Point;
    using Bounds = typename Tree::Bounds;
    using Entry = typename Tree::Entry;
    enum class Backend { Auto, Flat, HashGrid, Bvh, HierarchicalGrid, Bvh4, Bvh8 };
    struct UpdateStats {
        std::size_t changedEntries = 0;
        std::size_t visitedBvhNodes = 0;
        bool rebuilt = false;
    };
    struct Config {
        Backend backend = Backend::Auto;
        int64_t cellSize = 64;
        std::size_t flatLimit = 64;
        std::size_t leafSize = 8;
        bool localQueries = false;
        std::size_t gridLevels = 16;
        // Explicit opt-in until comparative cost measurements are available.
        bool preferHierarchicalGrid = false;
        // 2 retains the old Auto policy; 4/8 opt into the wider tree.
        std::size_t preferredBvhWidth = 2;
        // Tree construction for Bvh/Bvh4/Bvh8 backends.
        BvhBuildPolicy bvhPolicy = BvhBuildPolicy::Median;
        // 0 disables. Otherwise update() rebuilds a BVH whose refitted cost
        // exceeds its build cost by this percentage (e.g. 150).
        uint32_t rebuildPercent = 0;
    };

private:
    using Flat = std::vector<Entry>;
    using Storage = std::variant<Flat, Grid, Tree, MultiGrid, Tree4, Tree8>;
    Storage storage_;
    std::size_t size_ = 0;
    Backend backend_ = Backend::Flat;
    uint32_t rebuildPercent_ = 0;

    static void validate(const Bounds& b) {
        for (std::size_t i = 0; i < N; ++i)
            if (b.min[i] > b.max[i])
                throw std::invalid_argument("invalid spatial bounds");
    }

    static typename Grid::Bounds gridBounds(const Bounds& b) {
        return {b.min, b.max};
    }

    static bool overlap(const Bounds& a, const Bounds& b) {
        for (std::size_t i = 0; i < N; ++i)
            if (a.max[i] < b.min[i] || b.max[i] < a.min[i])
                return false;
        return true;
    }

    static int64_t cell(int64_t x, int64_t size) {
        return x / size - (x % size < 0);
    }

    // Bound replication for Auto. Explicit HashGrid remains available even
    // for large entries; the existing grid handles its oversized fallback.
    static bool cheapGrid(const Flat& entries, int64_t cellSize) {
        constexpr uint64_t maxCells = 8;
        for (const auto& entry : entries) {
            uint64_t count = 1;
            for (std::size_t i = 0; i < N; ++i) {
                const auto lo = cell(entry.bounds.min[i], cellSize);
                const auto hi = cell(entry.bounds.max[i], cellSize);
                const auto span = uint64_t(hi) - uint64_t(lo);
                if (span >= maxCells || count > maxCells / (span + 1))
                    return false;
                count *= span + 1;
            }
        }
        return true;
    }

public:
    // Rebuild is transactional for validation errors. No writes may overlap
    // queries; const readers may use independent output buffers concurrently.
    void build(std::span<const Entry> input, Config config = {}) {
        if (config.cellSize <= 0 || !config.leafSize || !config.gridLevels ||
            config.gridLevels > MultiGrid::maxLevels ||
            (config.preferredBvhWidth != 2 && config.preferredBvhWidth != 4 && config.preferredBvhWidth != 8))
            throw std::invalid_argument("invalid spatial configuration");
        // Explicit tree routes already validate and sort inside Bvh::build.
        // Avoid a redundant copy/sort for deterministic pinned consumers.
        if (config.backend == Backend::Bvh || config.backend == Backend::Bvh4 ||
            config.backend == Backend::Bvh8) {
            Storage next;
            if (config.backend == Backend::Bvh)
                next.template emplace<Tree>().build(input, config.leafSize, config.bvhPolicy);
            else if (config.backend == Backend::Bvh4)
                next.template emplace<Tree4>().build(input, config.leafSize, config.bvhPolicy);
            else
                next.template emplace<Tree8>().build(input, config.leafSize, config.bvhPolicy);
            storage_ = std::move(next);
            rebuildPercent_ = config.rebuildPercent;
            size_ = input.size();
            backend_ = config.backend;
            return;
        }
        Flat sorted(input.begin(), input.end());
        for (const auto& e : sorted) validate(e.bounds);
        std::sort(sorted.begin(), sorted.end(),
                  [](const Entry& a, const Entry& b) { return a.id < b.id; });
        for (std::size_t i = 1; i < sorted.size(); ++i)
            if (sorted[i - 1].id == sorted[i].id)
                throw std::invalid_argument("duplicate spatial id");
        auto selected = config.backend;
        if (selected == Backend::Auto) {
            if (sorted.size() <= config.flatLimit)
                selected = Backend::Flat;
            else if (config.localQueries && cheapGrid(sorted, config.cellSize))
                selected = Backend::HashGrid;
            else if (config.localQueries && config.preferHierarchicalGrid)
                selected = Backend::HierarchicalGrid;
            else
                selected = config.preferredBvhWidth == 4 ? Backend::Bvh4 :
                           config.preferredBvhWidth == 8 ? Backend::Bvh8 : Backend::Bvh;
        }
        const auto count = sorted.size();
        Storage next;
        switch (selected) {
        case Backend::Flat:
            next.template emplace<Flat>(std::move(sorted));
            break;
        case Backend::HashGrid: {
            auto& grid = next.template emplace<Grid>(config.cellSize);
            for (const auto& e : sorted) grid.upsert(e.id, gridBounds(e.bounds));
            break;
        }
        case Backend::HierarchicalGrid: {
            auto& grid = next.template emplace<MultiGrid>(config.cellSize, config.gridLevels);
            for (const auto& e : sorted) grid.upsert(e.id, gridBounds(e.bounds));
            break;
        }
        case Backend::Bvh:
            next.template emplace<Tree>().build(sorted, config.leafSize, config.bvhPolicy);
            break;
        case Backend::Bvh4:
            next.template emplace<Tree4>().build(sorted, config.leafSize, config.bvhPolicy);
            break;
        case Backend::Bvh8:
            next.template emplace<Tree8>().build(sorted, config.leafSize, config.bvhPolicy);
            break;
        default:
            throw std::invalid_argument("invalid spatial backend");
        }
        storage_ = std::move(next);
        size_ = count;
        backend_ = selected;
        rebuildPercent_ = config.rebuildPercent;
    }

    // Update existing IDs at an exclusive publication barrier. Validate the
    // complete batch first. Membership changes use build(); Auto keeps the
    // selected backend until an explicit rebuild. Allocation failures in the
    // existing hash grid are not a transactional recovery guarantee.
    UpdateStats update(std::span<const Entry> changes) {
        if (auto* tree = std::get_if<Tree>(&storage_)) {
            const auto stats = tree->refitChanged(changes);
            const bool rebuilt = stats.changedEntries && tree->rebuildIfDegraded(rebuildPercent_);
            return {stats.changedEntries, stats.visitedNodes, rebuilt};
        }
        if (auto* tree = std::get_if<Tree4>(&storage_)) {
            const auto stats = tree->refitChanged(changes);
            const bool rebuilt = stats.changedEntries && tree->rebuildIfDegraded(rebuildPercent_);
            return {stats.changedEntries, stats.visitedNodes, rebuilt};
        }
        if (auto* tree = std::get_if<Tree8>(&storage_)) {
            const auto stats = tree->refitChanged(changes);
            const bool rebuilt = stats.changedEntries && tree->rebuildIfDegraded(rebuildPercent_);
            return {stats.changedEntries, stats.visitedNodes, rebuilt};
        }
        Flat sorted(changes.begin(), changes.end());
        for (const auto& e : sorted) validate(e.bounds);
        std::sort(sorted.begin(), sorted.end(),
                  [](const Entry& a, const Entry& b) { return a.id < b.id; });
        for (std::size_t i = 1; i < sorted.size(); ++i)
            if (sorted[i - 1].id == sorted[i].id)
                throw std::invalid_argument("duplicate spatial id");

        UpdateStats stats;
        if (auto* flat = std::get_if<Flat>(&storage_)) {
            std::vector<std::size_t> positions;
            positions.reserve(sorted.size());
            for (const auto& e : sorted) {
                auto it = std::lower_bound(flat->begin(), flat->end(), e.id,
                    [](const Entry& a, const Id& id) { return a.id < id; });
                if (it == flat->end() || !(it->id == e.id))
                    throw std::invalid_argument("unknown spatial id");
                positions.push_back(static_cast<std::size_t>(it - flat->begin()));
            }
            for (std::size_t i = 0; i < sorted.size(); ++i) {
                auto& b = (*flat)[positions[i]].bounds;
                const auto& next = sorted[i].bounds;
                if (b.min == next.min && b.max == next.max) continue;
                b = next;
                ++stats.changedEntries;
            }
        } else {
            auto apply = [&](auto& grid) {
                for (const auto& e : sorted)
                    if (!grid.contains(e.id))
                        throw std::invalid_argument("unknown spatial id");
                for (const auto& e : sorted)
                    if (grid.updateExisting(e.id, gridBounds(e.bounds)))
                        ++stats.changedEntries;
            };
            if (auto* grid = std::get_if<Grid>(&storage_)) apply(*grid);
            else apply(std::get<MultiGrid>(storage_));
        }
        return stats;
    }

    // Inclusive integer AABB; sorted, unique IDs for every backend.
    void query(const Bounds& bounds, std::vector<Id>& out) const {
        validate(bounds);
        if (const auto* flat = std::get_if<Flat>(&storage_)) {
            out.clear();
            for (const auto& e : *flat)
                if (overlap(bounds, e.bounds)) out.push_back(e.id);
        } else if (const auto* grid = std::get_if<Grid>(&storage_)) {
            grid->query(gridBounds(bounds), out);
        } else if (const auto* multi = std::get_if<MultiGrid>(&storage_)) {
            multi->query(gridBounds(bounds), out);
        } else if (const auto* tree4 = std::get_if<Tree4>(&storage_)) {
            tree4->query(bounds, out);
        } else if (const auto* tree8 = std::get_if<Tree8>(&storage_)) {
            tree8->query(bounds, out);
        } else {
            std::get<Tree>(storage_).query(bounds, out);
        }
    }

    void queryPoint(const Point& point, std::vector<Id>& out) const {
        query({point, point}, out);
    }

    void queryBatch(std::span<const Bounds> queries,
                    std::vector<std::size_t>& offsets,
                    std::vector<Id>& ids) const {
        offsets.clear();
        ids.clear();
        offsets.push_back(0);
        std::vector<Id> scratch;
        for (const auto& b : queries) {
            query(b, scratch);
            ids.insert(ids.end(), scratch.begin(), scratch.end());
            offsets.push_back(ids.size());
        }
    }

    std::size_t size() const noexcept { return size_; }
    Backend backend() const noexcept { return backend_; }
};

template<class Id = uint64_t> using AdaptiveSpatial2D = AdaptiveSpatial<2, Id>;
template<class Id = uint64_t> using AdaptiveSpatial3D = AdaptiveSpatial<3, Id>;

} // namespace aiverse::lib::algorithms
