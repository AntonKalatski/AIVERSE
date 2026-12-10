#pragma once
#include "engine/core/Fixed.h"
#include "engine/spatial/Spatial.h"
#include <map>
#include <set>
#include <vector>
#include <functional>
#include <cstdint>

namespace aiverse::world {
struct Cell {
    int32_t x=0, y=0, z=0;
    auto operator<=>(const Cell&) const = default;
};
struct Triangle { Vec3 a,b,c; };
struct Bounds { Vec3 min{}, max{}; };
bool overlaps(const Bounds& a, const Bounds& b);
// Segment slab query, including starting inside; t is a fraction in [0,1].
bool intersect(Vec3 start, Vec3 delta, const Bounds& box, Fixed& t, Vec3& normal);
struct Collider { uint32_t id=0; Bounds bounds; uint64_t generation=0; };
// Expected generation 0 means the ID must be absent. Existing triangles
// cannot be replaced by this box-only operation.
struct BoxUpdate { uint32_t id=0; uint64_t expectedGeneration=0; Bounds bounds{};
    // Optional caller-owned rigid group for relative-motion validation.
    // SpatialWorld itself does not persist or interpret this metadata.
    uint64_t rigidGroup=0;
};
struct Hit { bool hit=false; uint32_t id=0; Fixed fraction=1_fx; Vec3 normal{}; };
// Sparse cells; very large colliders use a bounded overflow list instead of filling millions of cells.
class SpatialWorld {
public:
    explicit SpatialWorld(int cellSize=32): cellSize_(cellSize>0?cellSize:32), index_(int64_t(cellSize_)*Fixed::kOne) {}
    bool add(Collider collider);
    // Exclusive owner phase only. Validate and allocate all new box/index
    // nodes before mutating live state; touch only affected memberships.
    // False leaves every live collider and mutation version unchanged.
    bool applyBoxBatch(const std::vector<BoxUpdate>& updates);
    bool addTriangle(uint32_t id,Triangle triangle);
    // True when addTriangle(nonzero id, triangle) would accept it.
    static bool validTriangle(const Triangle& triangle);
    Hit castCollider(uint32_t id,Vec3 start,Vec3 delta,Vec3 halfExtent={}) const;
    void remove(uint32_t id);
    void clear();
    // Host-only mutation identity, not a simulation tick or persisted value.
    // Caller holds the existing world reader/writer exclusion.
    uint64_t mutationVersion() const noexcept { return mutationVersion_; }
    uint64_t colliderGeneration(uint32_t id) const noexcept {
        const auto it=colliders_.find(id);
        return it==colliders_.end()?0:it->second.generation;
    }
    bool removeIfGeneration(uint32_t id,uint64_t generation) {
        if(!generation||colliderGeneration(id)!=generation)return false;
        remove(id);return true;
    }
    // For legacy full-world staging only: reject a copy if live state changed.
    bool publishCopyIfCurrent(SpatialWorld&& candidate,uint64_t expectedVersion);
    std::vector<uint32_t> query(Bounds bounds) const;
    bool blocked(Bounds bounds)const;
    Hit cast(Vec3 start, Vec3 delta, Vec3 halfExtent={}) const;
    const std::map<uint32_t,Collider>& colliders() const { return colliders_; }
    // A triangle's indexed AABB is not a solid support surface.
    bool isBoxCollider(uint32_t id)const{
        return colliders_.contains(id)&&!triangles_.contains(id);
    }
    Cell cell(Vec3 point) const;
private:
    using Index=lib::algorithms::OrderedSpatialGrid<3,uint32_t>;
    static Index::Bounds rawBounds(Bounds bounds);
    std::vector<uint32_t> castCandidates(Vec3 start,Vec3 end,Vec3 halfExtent,const Bounds& swept) const;
    static uint64_t nextMutationVersion();
    uint64_t mutationVersion_=0;
    int cellSize_;
    std::map<uint32_t,Collider> colliders_;
    Index index_; // derived bounds/memberships; colliders_ remains the owner
    std::map<uint32_t,Triangle> triangles_;
    // Monotone (never shrinks on remove): bounds SAT rounding for long casts.
    int64_t maxTriangleExtentRaw_=0;
};
// Presentation origin only: subtract in Fixed before converting to float. Simulation never rebases.
Vec3 relativeTo(Vec3 absolute, Cell origin, int cellSize);

// Host-side streaming scheduler. A failed load remains missing; required collision must be resident
// before simulation is allowed to enter a cell. Budget is per pump, all observers share residency.
class Streamer {
public:
    using Load = std::function<bool(Cell)>;
    using Unload = std::function<void(Cell)>;
    void desire(std::set<Cell> cells) { desired_=std::move(cells); }
    void pump(size_t budget, const Load& load, const Unload& unload);
    bool resident(Cell c) const { return resident_.contains(c); }
    const std::set<Cell>& loaded() const { return resident_; }
    bool ready() const;
private:
    std::set<Cell> desired_, resident_;
};
}
