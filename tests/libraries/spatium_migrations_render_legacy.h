// Verbatim legacy copies of the private BVH builders that SPATIUM stage 43
// replaced with spatial::buildMedianSplitHierarchy. Test-only: used by
// spatium_migrations_render.cpp to prove the migrated builders produce
// byte-identical hierarchies. Only the enclosing namespace was renamed and
// includes were made repository-relative.
#pragma once
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmisleading-indentation"
#endif
#include "engine/render/GiChunkedGeometry.h"
#include "engine/render/GiTraceGeometry.h"
#include "engine/render/GiUpdateScheduler.h"
#include "engine/render/LumaWeaveHybridSdfGpuGenerate.h"
#include "engine/render/LumaWeaveHybridSdfTriangle.h"
#include "engine/render/Math3D.h"
#include "engine/spatial/SpatialPredicates.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

// ---- verbatim legacy copy of engine/render/GiGpuBvh.h (before SPATIUM stage 43)
// CPU-built, GPU-consumed BVH for the opt-in Metal GI reference backend.
// One contiguous 48-byte node and 64-byte triangle stream; both have stable
// C++/Metal layouts, with deterministic centroid splits and a bounded stack.
// This is NOT the final chunk-streamed GPU BVH: a snapshot still flattens
// changed geometry on publication. It removes per-ray O(all triangles) scans.

namespace aiverse::render::legacy43_gi {

struct GiGpuBvhTri {
    float4 a{}, b{}, c{}, albedo{};
};
struct GiGpuBvhNode {
    float4 lo{}, hi{};
    // x=left, y=right, z=first triangle, w=leaf triangle count.
    // Internal nodes have w=0 and x/y valid; leaf nodes have w=1..4.
    std::array<uint32_t,4> meta{};
};
static_assert(sizeof(GiGpuBvhTri)==64 && sizeof(GiGpuBvhNode)==48,
              "GI GPU BVH C++/MSL layout changed");

class GiGpuBvh {
public:
    static constexpr size_t kMaxTriangles=8192; // legacy packet / individual BLAS
    static constexpr size_t kMaxPagedTriangles=65536; // explicit larger packet consumers only
    static constexpr uint32_t kLeafSize=4;
    static constexpr uint32_t kGpuStackCapacity=64;
    std::vector<GiGpuBvhTri> triangles;
    std::vector<GiGpuBvhNode> nodes;

    static GiGpuBvh build(const GiChunkedGeometrySnapshot& snapshot) {
        if (snapshot.triangleCount()>kMaxTriangles)
            throw std::invalid_argument("GPU GI BVH triangle budget exceeded");
        GiGpuBvh result;
        result.triangles.reserve(snapshot.triangleCount());
        snapshot.forEachTriangle([&](const StaticShadowGeometry::Triangle& tri,float3 color) {
            const auto finite=[](float3 v) {
                return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
            };
            if (!finite(tri.a) || !finite(tri.b) || !finite(tri.c) ||
                !finite(color) || color.x<0 || color.y<0 || color.z<0 ||
                color.x>10000 || color.y>10000 || color.z>10000)
                throw std::invalid_argument("invalid triangle in GPU GI BVH");
            result.triangles.push_back({
                {tri.a.x,tri.a.y,tri.a.z,0},
                {tri.b.x,tri.b.y,tri.b.z,0},
                {tri.c.x,tri.c.y,tri.c.z,0},
                {color.x,color.y,color.z,0}
            });
        });
        if (result.triangles.empty()) return result;
        result.nodes.reserve(result.triangles.size()*2);
        result.makeNode(0,uint32_t(result.triangles.size()),0);
        return result;
    }

    // Build a single chunk BLAS without re-reading any other chunk.
    static GiGpuBvh fromPackedTriangles(std::vector<GiGpuBvhTri> packed) {
        if (packed.size()>kMaxTriangles)
            throw std::invalid_argument("GPU GI packed BVH triangle budget exceeded");
        GiGpuBvh result;
        result.triangles=std::move(packed);
        if(!result.triangles.empty()) {
            result.nodes.reserve(result.triangles.size()*2);
            result.makeNode(0,uint32_t(result.triangles.size()),0);
        }
        return result;
    }

    // CPU reference build with exact source permutation for per-triangle
    // sidecars. Keep the existing GPU packet ABI and legacy BLAS cap unchanged.
    static GiGpuBvh fromPackedTrianglesWithSourceOrder(
            std::vector<GiGpuBvhTri> packed,std::vector<uint32_t>& sourceOrder) {
        if(packed.size()>kMaxPagedTriangles)
            throw std::invalid_argument("GPU GI reference triangle budget exceeded");
        GiGpuBvh result;
        result.triangles=std::move(packed);
        std::vector<uint32_t> order(result.triangles.size());
        std::iota(order.begin(),order.end(),uint32_t(0));
        if(!order.empty()) {
            result.nodes.reserve(order.size()*2);
            result.makeNode(0,uint32_t(order.size()),0,&order);
            std::vector<GiGpuBvhTri> sorted;
            sorted.reserve(order.size());
            for(uint32_t source:order)sorted.push_back(result.triangles[source]);
            result.triangles.swap(sorted);
        }
        sourceOrder.swap(order);
        return result;
    }

    struct RayHit {
        float distance=0;
        float3 normal{},albedo{};
        uint32_t trianglesVisited=0, nodesVisited=0;
    };

    RayHit trace(float3 origin,float3 dir,float limit) const {
        return traceAccepting(origin,dir,limit,
            [](uint32_t,float,float,float){return true;});
    }

    // Rejecting a geometric hit must NOT shorten the traversal distance.
    // Index is in final BVH order; u/v are weights for vertices b/c.
    template<class Accept>
    RayHit traceAccepting(float3 origin,float3 dir,float limit,Accept&& accept) const {
        return traceAdjusted(origin,dir,limit,0.f,[&](uint32_t i,float u,float v,float hit){
            return accept(i,u,v,hit)?hit:limit;
        });
    }

    // Same base-triangle traversal for a bounded positive analytical
    // displacement along the ray. Query boxes and base intersections to
    // best+padding: an earlier analytical hit may have its base behind best.
    // The callback may only shorten a candidate, never move it behind base.
    template<class Adjust>
    RayHit traceAdjusted(float3 origin,float3 dir,float limit,float padding,Adjust&& adjust) const {
        RayHit out;
        out.distance=limit;
        if (nodes.empty()) return out;
        // Same iterative DFS as Metal. Total pending siblings <= max tree depth.
        std::array<uint32_t,kGpuStackCapacity> stack{};
        uint32_t top=0;
        stack[top++]=0;
        while(top) {
            const auto& node=nodes[stack[--top]];
            ++out.nodesVisited;
            if (!box(node,origin,dir,out.distance+padding)) continue;
            if (node.meta[3]) {
                const uint32_t end=node.meta[2]+node.meta[3];
                for (uint32_t i=node.meta[2];i<end;++i) {
                    const auto& tri=triangles[i];
                    ++out.trianglesVisited;
                    const float3 a{tri.a.x,tri.a.y,tri.a.z};
                    const float3 e1=float3{tri.b.x,tri.b.y,tri.b.z}-a;
                    const float3 e2=float3{tri.c.x,tri.c.y,tri.c.z}-a;
                    const float3 p=cross(dir,e2);
                    const float det=dot(e1,p);
                    if (std::abs(det)<1e-10f) continue;
                    const float inv=1.f/det;
                    const float3 s=origin-a;
                    const float u=dot(s,p)*inv;
                    constexpr float edgeEpsilon=5e-7f; // Roundoff at a shared triangle edge.
                    if(u < -edgeEpsilon || u > 1.f+edgeEpsilon) continue;
                    const float3 q=cross(s,e1);
                    const float v=dot(dir,q)*inv;
                    if(v < -edgeEpsilon || u+v > 1.f+edgeEpsilon) continue;
                    const float hit=dot(e2,q)*inv;
                    if(hit>.001f && hit<out.distance+padding) {
                        const float candidate=adjust(i,u,v,hit);
                        if(!(candidate>.001f&&candidate<=hit&&candidate<out.distance))continue;
                        out.distance=candidate;
                        out.normal=normalize(cross(e1,e2));
                        out.albedo={tri.albedo.x,tri.albedo.y,tri.albedo.z};
                    }
                }
            } else {
                const uint32_t children=node.meta[1]==UINT32_MAX?1u:2u;
                if (top+children>stack.size()) throw std::runtime_error("GPU GI BVH stack overflow");
                if (children==2u) stack[top++]=node.meta[1];
                stack[top++]=node.meta[0];
            }
        }
        return out;
    }

private:
    static float axis(float3 v,int k) {return k==0?v.x:k==1?v.y:v.z;}
    static float3 xyz(float4 v) {return {v.x,v.y,v.z};}
    static float3 low(const GiGpuBvhTri& t) {
        return min3(xyz(t.a),min3(xyz(t.b),xyz(t.c)));
    }
    static float3 high(const GiGpuBvhTri& t) {
        return max3(xyz(t.a),max3(xyz(t.b),xyz(t.c)));
    }
    static bool box(const GiGpuBvhNode& node,float3 origin,float3 direction,float maxDist) {
        return aiverse::spatial::rayAabbDirect(
            std::array<float,3>{node.lo.x,node.lo.y,node.lo.z},
            std::array<float,3>{node.hi.x,node.hi.y,node.hi.z},
            std::array<float,3>{origin.x,origin.y,origin.z},
            std::array<float,3>{direction.x,direction.y,direction.z},
            maxDist,1e-10f);
    }
    uint32_t makeNode(uint32_t first,uint32_t count,uint32_t depth,
                      std::vector<uint32_t>* sourceOrder=nullptr) {
        if(depth>=kGpuStackCapacity-2)
            throw std::invalid_argument("GPU GI BVH depth limit exceeded");
        const auto at=[&](uint32_t i)->const GiGpuBvhTri& {
            return triangles[sourceOrder?(*sourceOrder)[i]:i];
        };
        float3 lo=low(at(first)),hi=high(at(first));
        for(uint32_t i=first+1;i<first+count;++i) {
            lo=min3(lo,low(at(i)));
            hi=max3(hi,high(at(i)));
        }
        const uint32_t index=uint32_t(nodes.size());
        nodes.push_back({{lo.x,lo.y,lo.z,0},{hi.x,hi.y,hi.z,0},{}});
        if(count<=kLeafSize) {
            nodes[index].meta={0,0,first,count};
            return index;
        }
        const float3 ext=hi-lo;
        int split=ext.x>=ext.y?0:1;
        if(ext.z>axis(ext,split))split=2;
        const auto centroid=[split](const GiGpuBvhTri& t) {
            return axis(xyz(t.a)+xyz(t.b)+xyz(t.c),split);
        };
        const uint32_t half=count/2;
        if(sourceOrder){
            std::stable_sort(sourceOrder->begin()+first,sourceOrder->begin()+first+count,
                [&](uint32_t a,uint32_t b){return centroid(triangles[a])<centroid(triangles[b]);});
        }else{
            std::stable_sort(triangles.begin()+first,triangles.begin()+first+count,
                [&](const auto& a,const auto& b){return centroid(a)<centroid(b);});
        }
        const uint32_t left=makeNode(first,half,depth+1,sourceOrder);
        const uint32_t right=makeNode(first+half,count-half,depth+1,sourceOrder);
        nodes[index].meta={left,right,0,0};
        return index;
    }
};

} // namespace aiverse::render

// ---- verbatim legacy copy of engine/render/GiGpuChunkBvhCache.h (before SPATIUM stage 43)
// CPU-side per-chunk GPU BVH cache. Rebuilds triangle BLAS only for chunks whose
// immutable source pointer changed; packs a small top-level BVH over chunk roots.
// The returned GiGpuBvh uses the existing Metal 48-byte node/64-byte triangle ABI.
// A publish still uploads the combined buffers; per-chunk persistent GPU pages are
// a later stage and MUST be fenced before relocation or reuse.

namespace aiverse::render::legacy43_gi {

class GiGpuChunkBvhCache {
public:
    struct Stats {
        size_t chunks=0, reused=0, rebuilt=0, removed=0;
        size_t triangles=0, packedNodes=0;
    };

    Stats refresh(const GiChunkedGeometrySnapshot& snapshot,
                  size_t maxTriangles=GiGpuBvh::kMaxTriangles) {
        if (!maxTriangles||maxTriangles>GiGpuBvh::kMaxPagedTriangles||
            snapshot.triangleCount()>maxTriangles)
            throw std::invalid_argument("GPU GI combined chunk triangle budget exceeded");
        std::map<uint64_t,std::shared_ptr<const Entry>> candidate;
        Stats stats;
        snapshot.forEachChunkShared([&](uint64_t id,GiBounds bounds,
                                  const std::shared_ptr<const StaticShadowGeometry>& geometry) {
            auto old=entries_.find(id);
            if (old!=entries_.end() && old->second->source==geometry) {
                candidate.emplace(id,old->second);
                ++stats.reused;
            } else {
                if(geometry->triangles.size()>GiGpuBvh::kMaxTriangles)
                    throw std::invalid_argument("GPU GI individual chunk BLAS budget exceeded");
                std::vector<GiGpuBvhTri> packed;
                packed.reserve(geometry->triangles.size());
                for(const auto& tri:geometry->triangles) {
                    const float3 color=tri.surface<geometry->albedos.size()
                        ? geometry->albedos[tri.surface] : float3{};
                    packed.push_back({{tri.a.x,tri.a.y,tri.a.z,0},
                                      {tri.b.x,tri.b.y,tri.b.z,0},
                                      {tri.c.x,tri.c.y,tri.c.z,0},
                                      {color.x,color.y,color.z,0}});
                }
                auto entry=std::make_shared<Entry>();
                entry->source=geometry;
                entry->bounds=bounds;
                entry->blas=GiGpuBvh::fromPackedTriangles(std::move(packed));
                candidate.emplace(id,std::move(entry));
                ++stats.rebuilt;
            }
        });
        for(const auto& [id,entry]:entries_)
            if(candidate.find(id)==candidate.end())++stats.removed;
        stats.chunks=candidate.size();
        stats.triangles=snapshot.triangleCount();
        // Transactional state swap: build/validation failures do not evict old BLAS.
        entries_.swap(candidate);
        return stats;
    }

    size_t chunkCount() const { return entries_.size(); }
    // Strongly owned source is retained even after the builder and old
    // GiChunkedGeometrySnapshot are destroyed, until the cache entry retires.
    std::shared_ptr<const StaticShadowGeometry> chunkSource(uint64_t id) const {
        auto it=entries_.find(id);
        return it==entries_.end()?nullptr:it->second->source;
    }

    const GiGpuBvh* chunkBvh(uint64_t id) const {
        auto it=entries_.find(id);
        return it==entries_.end()?nullptr:&it->second->blas;
    }

    // Small-scene GPU packet: TLAS internal nodes + single-child chunk references
    // followed by cached BLAS nodes. The Metal shader skips a missing second
    // child marked UINT32_MAX. Top-level root index stays 0.
    GiGpuBvh pack() const {
        GiGpuBvh result;
        if(entries_.empty())return result;
        struct ChunkRef {
            uint64_t id=0;
            GiBounds bounds{};
        };
        std::vector<ChunkRef> refs;
        refs.reserve(entries_.size());
        size_t totalTriangles=0,totalBlasNodes=0;
        for(const auto& [id,entry]:entries_) {
            if(entry->blas.nodes.empty())continue;
            refs.push_back({id,entry->bounds});
            totalTriangles+=entry->blas.triangles.size();
            totalBlasNodes+=entry->blas.nodes.size();
        }
        if(refs.empty())return result;
        if(totalTriangles>GiGpuBvh::kMaxTriangles)
            throw std::invalid_argument("GPU GI packed chunk triangle budget exceeded");
        result.triangles.reserve(totalTriangles);
        result.nodes.reserve(2*refs.size()+totalBlasNodes);

        // First reserve a deterministic TLAS tree; remember leaf to chunk mappings.
        std::vector<std::pair<uint32_t,uint64_t>> leaves;
        const auto coord=[](float3 v,int i) {
            return i==0?v.x:i==1?v.y:v.z;
        };
        const auto buildTlas=[&](auto&& self,size_t first,size_t count)->uint32_t {
            GiBounds bounds=refs[first].bounds;
            for(size_t i=1;i<count;++i) {
                bounds.min=min3(bounds.min,refs[first+i].bounds.min);
                bounds.max=max3(bounds.max,refs[first+i].bounds.max);
            }
            const uint32_t id=uint32_t(result.nodes.size());
            result.nodes.push_back({{bounds.min.x,bounds.min.y,bounds.min.z,0},
                                    {bounds.max.x,bounds.max.y,bounds.max.z,0},{}});
            if(count==1) {
                // Fix up root reference once BLAS offsets are known.
                result.nodes[id].meta={0,UINT32_MAX,0,0};
                leaves.emplace_back(id,refs[first].id);
                return id;
            }
            const float3 extent=bounds.max-bounds.min;
            int axis=extent.x>=extent.y?0:1;
            if(extent.z>coord(extent,axis))axis=2;
            std::stable_sort(refs.begin()+first,refs.begin()+first+count,
                [&](const auto& a,const auto& b) {
                    float ca=coord(a.bounds.min,axis)+coord(a.bounds.max,axis);
                    float cb=coord(b.bounds.min,axis)+coord(b.bounds.max,axis);
                    return ca==cb?a.id<b.id:ca<cb;
                });
            const size_t half=count/2;
            const auto left=self(self,first,half);
            const auto right=self(self,first+half,count-half);
            result.nodes[id].meta={left,right,0,0};
            return id;
        };
        buildTlas(buildTlas,0,refs.size());

        for(const auto& [id,entry]:entries_) {
            const auto& blas=entry->blas;
            if(blas.nodes.empty())continue;
            const auto nodeStart=uint32_t(result.nodes.size());
            const auto triStart=uint32_t(result.triangles.size());
            for(auto n:blas.nodes) {
                if(n.meta[3]!=0) n.meta[2]+=triStart;
                else {
                    n.meta[0]+=nodeStart;
                    n.meta[1]+=nodeStart;
                }
                result.nodes.push_back(n);
            }
            result.triangles.insert(result.triangles.end(),
                                    blas.triangles.begin(),blas.triangles.end());
            for(const auto& [leaf,leafId]:leaves)
                if(leafId==id)result.nodes[leaf].meta[0]=nodeStart;
        }
        return result;
    }

private:
    struct Entry {
        std::shared_ptr<const StaticShadowGeometry> source;
        GiBounds bounds{};
        GiGpuBvh blas;
    };
    std::map<uint64_t,std::shared_ptr<const Entry>> entries_;
};

} // namespace aiverse::render

// ---- verbatim legacy copy of engine/render/GiChunkedGeometry.h (before SPATIUM stage 43)
// Immutable GI ray-query snapshot of individually replaceable world chunks.
// StaticShadowGeometry BVHs are built ONLY for changed chunks; publishing a snapshot
// rebuilds the small top-level BVH, sharing untouched chunk allocations.
// Suitable for terrain tiles, fallen-tree proxies, buildings and cave segments.
// This is render-presentation data, not an authoritative ECS state.

namespace aiverse::render::legacy43_chunked {

// Declared here so the friend below names this namespace's builder: MSVC otherwise binds it to
// aiverse::render::GiChunkedGeometryBuilder from the enclosing namespace (C2248 on chunks_/rebuild).
class GiChunkedGeometryBuilder;

class GiChunkedGeometrySnapshot {
public:
    struct Chunk {
        uint64_t id = 0;
        GiBounds bounds{};
        std::shared_ptr<const StaticShadowGeometry> geometry;
        uint32_t triangles = 0;
    };
    struct QueryStats { uint32_t nodes = 0, chunks = 0; };

    GiTraceGeometryView traceView() const { return {this, &queryView}; }
    size_t chunkCount() const { return chunks_.size(); }
    size_t triangleCount() const {
        size_t total = 0;
        for (const auto& c : chunks_) total += c.triangles;
        return total;
    }

    // Stable immutable chunk enumeration; use geometry pointer identity for
    // incremental CPU BVH cache reuse across consecutive scene publications.
    // The callback MUST NOT mutate the borrowed source geometry.
    template<class Fn> void forEachChunk(Fn&& visitor) const {
        for (const auto& chunk : chunks_)
            visitor(chunk.id, chunk.bounds, *chunk.geometry);
    }

    // Strong immutable ownership for asynchronous GPU BLAS caches. The
    // callback receives shared_ptr<const ...> without extending its lifetime
    // past the caller unless it explicitly keeps a copy.
    template<class Fn> void forEachChunkShared(Fn&& visitor) const {
        for (const auto& chunk : chunks_)
            visitor(chunk.id, chunk.bounds, chunk.geometry);
    }

    // Immutable resident subset, reusing the exact cached per-chunk BVH
    // pointers. No triangle regeneration, no source mutation, stable IDs.
    template<class Predicate>
    GiChunkedGeometrySnapshot filteredChunks(Predicate&& admit) const {
        GiChunkedGeometrySnapshot result;
        result.chunks_.reserve(chunks_.size());
        for (const Chunk& chunk:chunks_)
            if (admit(chunk.id,chunk.bounds,chunk.triangles))
                result.chunks_.push_back(chunk);
        result.rebuild();
        return result;
    }

    // Offline/scene-change-only extraction for small GPU reference scenes.
    // Stable chunk-ID order; per-chunk geometry retains original surface/material IDs.
    // Production GPU BVH/clipmap path must NOT flatten large worlds per frame.
    template<class Fn> void forEachTriangle(Fn&& visitor) const {
        for (const auto& chunk : chunks_) {
            for (const auto& t : chunk.geometry->triangles) {
                const auto& albedos = chunk.geometry->albedos;
                const float3 color = t.surface < albedos.size()
                    ? albedos[t.surface] : float3{};
                visitor(t, color);
            }
        }
    }

    // Stable chunk ownership is useful when verifying incremental rebuilds.
    const StaticShadowGeometry* findChunk(uint64_t id) const {
        auto it = std::lower_bound(chunks_.begin(), chunks_.end(), id,
            [](const Chunk& c, uint64_t key) { return c.id < key; });
        return it != chunks_.end() && it->id == id ? it->geometry.get() : nullptr;
    }

    // Closest BVH hit, with surface normal and diffuse albedo from the chosen chunk.
    // This matches StaticShadowGeometry::distance, allowing a single GI tracer to
    // evaluate an immutable full-scene snapshot or this incremental chunk snapshot.
    float distance(float3 origin, float3 direction, float limit,
                   float3* normal = nullptr, float3* albedo = nullptr,
                   QueryStats* stats = nullptr) const {
        if (normal) *normal = {};
        if (albedo) *albedo = {};
        if (stats) *stats = {};
        if (nodes_.empty() || limit <= 0) return limit;
        float3 hitNormal{}, hitAlbedo{};
        const float closest = visit(0, origin, direction, limit,
                                    hitNormal, hitAlbedo, stats);
        if (normal) *normal = hitNormal;
        if (albedo) *albedo = hitAlbedo;
        return closest;
    }

private:
    friend class GiChunkedGeometryBuilder;
    static float queryView(const void* user, float3 origin, float3 direction,
                           float limit, float3* normal, float3* albedo) {
        return static_cast<const GiChunkedGeometrySnapshot*>(user)->distance(
            origin,direction,limit,normal,albedo);
    }
    struct Node {
        GiBounds bounds{};
        uint32_t left = 0, right = 0;
        uint32_t first = 0, count = 0; // count > 0 = leaf, first indexes order_
    };

    static GiBounds unite(GiBounds a, GiBounds b) {
        return {min3(a.min,b.min),max3(a.max,b.max)};
    }
    static float component(float3 v, int axis) {
        return axis == 0 ? v.x : axis == 1 ? v.y : v.z;
    }
    static bool rayHitsBox(const GiBounds& bounds, float3 p, float3 dir, float limit) {
        float entry = 0, exit = limit;
        for (int axis = 0; axis < 3; ++axis) {
            const float o = component(p,axis), d = component(dir,axis);
            const float mn = component(bounds.min,axis), mx = component(bounds.max,axis);
            if (std::abs(d) < 1e-9f) {
                if (o < mn || o > mx) return false;
                continue;
            }
            float t0 = (mn-o)/d, t1 = (mx-o)/d;
            if (t0 > t1) std::swap(t0,t1);
            entry = std::max(entry,t0);
            exit = std::min(exit,t1);
            if (entry > exit) return false;
        }
        return true;
    }

    uint32_t build(uint32_t first, uint32_t count) {
        const uint32_t index = uint32_t(nodes_.size());
        nodes_.emplace_back();
        GiBounds bounds = chunks_[order_[first]].bounds;
        for (uint32_t i=1;i<count;++i)
            bounds = unite(bounds,chunks_[order_[first+i]].bounds);
        nodes_[index].bounds = bounds;
        if (count <= 4) {
            nodes_[index].first = first;
            nodes_[index].count = count;
            return index;
        }
        const float3 extent = bounds.max - bounds.min;
        int axis = extent.x > extent.y ? 0 : 1;
        if (extent.z > component(extent,axis)) axis = 2;
        auto start = order_.begin() + first, middle = start + count/2;
        std::nth_element(start,middle,start+count,
            [&](uint32_t ia,uint32_t ib) {
                const auto& a=chunks_[ia], &b=chunks_[ib];
                const float ca=component(a.bounds.min,axis)+component(a.bounds.max,axis);
                const float cb=component(b.bounds.min,axis)+component(b.bounds.max,axis);
                return ca == cb ? a.id < b.id : ca < cb;
            });
        const uint32_t left = build(first,count/2);
        const uint32_t right = build(first+count/2,count-count/2);
        nodes_[index].left = left;
        nodes_[index].right = right;
        return index;
    }

    float visit(uint32_t index,float3 p,float3 dir,float limit,
                float3& normal,float3& albedo,QueryStats* stats) const {
        const auto& node=nodes_[index];
        if (stats) ++stats->nodes;
        if (!rayHitsBox(node.bounds,p,dir,limit)) return limit;
        if (node.count) {
            for (uint32_t i=0;i<node.count;++i) {
                const auto& chunk=chunks_[order_[node.first+i]];
                if (!rayHitsBox(chunk.bounds,p,dir,limit)) continue;
                if (stats) ++stats->chunks;
                float3 hitNormal{},hitAlbedo{};
                const float hit=chunk.geometry->distance(p,dir,limit,&hitNormal,&hitAlbedo);
                if (hit < limit) {
                    limit = hit;
                    normal = hitNormal;
                    albedo = hitAlbedo;
                }
            }
            return limit;
        }
        limit=visit(node.left,p,dir,limit,normal,albedo,stats);
        return visit(node.right,p,dir,limit,normal,albedo,stats);
    }

    void rebuild() {
        order_.resize(chunks_.size());
        std::iota(order_.begin(),order_.end(),uint32_t(0));
        nodes_.clear();
        if (!order_.empty()) build(0,uint32_t(order_.size()));
    }

    std::vector<Chunk> chunks_; // sorted by stable id
    std::vector<uint32_t> order_;
    std::vector<Node> nodes_;
};

class GiChunkedGeometryBuilder {
public:
    // Replacing exactly one chunk rebuilds only that chunk's triangle BVH.
    // Empty triangle input removes the chunk. All source coordinates are world-space.
    void replace(uint64_t id, std::vector<StaticShadowGeometry::Triangle> triangles,
                 std::vector<float3> albedos) {
        if (triangles.empty()) { chunks_.erase(id); return; }
        if (triangles.size() > 1000000u)
            throw std::invalid_argument("GI geometry chunk triangle budget exceeded");
        for(const auto& v:albedos) {
            if (!finite(v) || v.x<0 || v.y<0 || v.z<0 ||
                v.x>10000 || v.y>10000 || v.z>10000)
                throw std::invalid_argument("invalid GI geometry chunk albedo");
        }
        float3 lo{1e30f,1e30f,1e30f}, hi{-1e30f,-1e30f,-1e30f};
        for (const auto& t:triangles) {
            if (!finite(t.a) || !finite(t.b) || !finite(t.c) ||
                (!albedos.empty() && t.surface >= albedos.size()))
                throw std::invalid_argument("invalid GI triangle");
            lo=min3(lo,min3(t.a,min3(t.b,t.c)));
            hi=max3(hi,max3(t.a,max3(t.b,t.c)));
        }
        // Build before publication. Failures leave the previous chunk untouched.
        auto geometry=std::make_shared<StaticShadowGeometry>();
        geometry->triangles=std::move(triangles);
        geometry->albedos=std::move(albedos);
        geometry->build();
        const uint32_t triangleCount=uint32_t(geometry->triangles.size());
        chunks_[id]={id,{lo,hi},std::move(geometry),triangleCount};
    }

    bool remove(uint64_t id) { return chunks_.erase(id)!=0; }
    size_t chunkCount() const { return chunks_.size(); }

    GiChunkedGeometrySnapshot publish() const {
        GiChunkedGeometrySnapshot snapshot;
        snapshot.chunks_.reserve(chunks_.size());
        for (const auto& [id, chunk]:chunks_) snapshot.chunks_.push_back(chunk);
        snapshot.rebuild();
        return snapshot;
    }

private:
    static bool finite(float3 v) {
        return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
    }
    std::map<uint64_t,GiChunkedGeometrySnapshot::Chunk> chunks_;
};

} // namespace aiverse::render

// ---- verbatim legacy copy of engine/render/StaticPointShadows.h (before SPATIUM stage 43)

namespace aiverse::render::legacy43_shadow {
struct StaticPointShadow {
    int resolution=0;
    float bias=.025f;
    float3 emitterNormal{}; // Nonzero: diffuse-only hemisphere emitter for a baked bounce.
    std::vector<float> distances;
    std::vector<float3> normals; // Hit-plane normals allow receiver-plane depth correction.
    std::vector<float> squares;  // Nonempty: probe visibility moments (distances = mean, squares = mean square).
};
// Load-time acceleration structure for immutable opaque geometry. Two-sided occlusion.
class StaticShadowGeometry {
public:
    struct Triangle { float3 a,b,c; uint32_t surface=0; };
    std::vector<Triangle> triangles;
    std::vector<float3> albedos;
    static float3 cubeDirection(int face,float u,float v) {
        switch(face){case 0:return normalize(float3{1,v,-u});case 1:return normalize(float3{-1,v,u});
        case 2:return normalize(float3{u,1,-v});case 3:return normalize(float3{u,-1,v});
        case 4:return normalize(float3{u,v,1});default:return normalize(float3{-u,v,-1});}
    }
    void build(){nodes_.clear();if(!triangles.empty())split(0,uint32_t(triangles.size()));}
    float distance(float3 origin,float3 direction,float limit,float3* normal=nullptr,float3* albedo=nullptr) const {
        float3 n{};uint32_t surface=~0u;
        float hit=nodes_.empty()?limit:trace(0,origin,direction,limit,n,surface);
        if(normal)*normal=n;
        if(albedo)*albedo=surface<albedos.size()?albedos[surface]:float3{};
        return hit;
    }
    StaticPointShadow bake(float3 origin,float radius,int resolution) const {
        if(resolution<4||resolution>256||!std::isfinite(radius)||radius<=0)throw std::runtime_error("invalid point shadow bake");
        StaticPointShadow out;out.resolution=resolution;out.distances.reserve(size_t(6*resolution*resolution));
        out.normals.reserve(size_t(6*resolution*resolution));
        for(int face=0;face<6;++face)for(int y=0;y<resolution;++y)for(int x=0;x<resolution;++x){
            float3 normal;out.distances.push_back(distance(origin,cubeDirection(face,2*(x+.5f)/resolution-1,2*(y+.5f)/resolution-1),radius,&normal));out.normals.push_back(normal);
        }
        return out;
    }
    // Probe visibility as distance moments over sub x sub rays per cube texel (Chebyshev at runtime).
    // A single centre ray per 22-degree texel turns finite blockers into infinite half-spaces and
    // cuts sharp bands into nearby receivers; averaged moments give soft, filterable partial occlusion.
    StaticPointShadow bakeMoments(float3 origin,float radius,int resolution,int sub=4) const {
        if(resolution<4||resolution>64||sub<1||sub>8||!std::isfinite(radius)||radius<=0)throw std::runtime_error("invalid probe visibility bake");
        StaticPointShadow out;out.resolution=resolution;const size_t texels=size_t(6*resolution*resolution);
        out.distances.reserve(texels);out.squares.reserve(texels);
        for(int face=0;face<6;++face)for(int y=0;y<resolution;++y)for(int x=0;x<resolution;++x){
            double mean=0,square=0;
            for(int j=0;j<sub*sub;++j){
                float u=2*(x+(j%sub+.5f)/sub)/resolution-1,v=2*(y+(j/sub+.5f)/sub)/resolution-1;
                double d=std::min(distance(origin,cubeDirection(face,u,v),radius),radius);mean+=d;square+=d*d;
            }
            out.distances.push_back(float(mean/(sub*sub)));out.squares.push_back(float(square/(sub*sub)));
        }
        return out;
    }
private:
    struct Node {float3 lo,hi;uint32_t begin=0,count=0,left=0,right=0;};
    std::vector<Node> nodes_;
    static float axis(float3 p,int a){return a==0?p.x:a==1?p.y:p.z;}
    static float3 min3(float3 a,float3 b){return {std::min(a.x,b.x),std::min(a.y,b.y),std::min(a.z,b.z)};}
    static float3 max3(float3 a,float3 b){return {std::max(a.x,b.x),std::max(a.y,b.y),std::max(a.z,b.z)};}
    uint32_t split(uint32_t begin,uint32_t count){
        Node n;n.lo={1e30f,1e30f,1e30f};n.hi={-1e30f,-1e30f,-1e30f};n.begin=begin;n.count=count;
        for(uint32_t i=begin;i<begin+count;++i){const auto& t=triangles[i];n.lo=min3(n.lo,min3(t.a,min3(t.b,t.c)));n.hi=max3(n.hi,max3(t.a,max3(t.b,t.c)));}
        uint32_t index=uint32_t(nodes_.size());nodes_.push_back(n);
        if(count>8){
            auto extent=n.hi-n.lo;int a=extent.x>extent.y?0:1;if(extent.z>axis(extent,a))a=2;
            auto mid=begin+count/2;
            std::nth_element(triangles.begin()+begin,triangles.begin()+mid,triangles.begin()+begin+count,[a](const Triangle& x,const Triangle& y){return axis(x.a+x.b+x.c,a)<axis(y.a+y.b+y.c,a);});
            auto left=split(begin,count/2),right=split(mid,count-count/2);
            nodes_[index].left=left;nodes_[index].right=right;nodes_[index].count=0;
        }
        return index;
    }
    static bool hitBox(const Node& n,float3 o,float3 d,float limit){
        float lo=0,hi=limit;
        for(int a=0;a<3;++a){float v=axis(d,a),p=axis(o,a),mn=axis(n.lo,a),mx=axis(n.hi,a);
            if(std::abs(v)<1e-10f){if(p<mn||p>mx)return false;continue;}
            float x=(mn-p)/v,y=(mx-p)/v;if(x>y)std::swap(x,y);lo=std::max(lo,x);hi=std::min(hi,y);if(lo>hi)return false;}
        return true;
    }
    float trace(uint32_t index,float3 o,float3 d,float limit,float3& normal,uint32_t& surface) const {
        const auto& n=nodes_[index];if(!hitBox(n,o,d,limit))return limit;
        if(!n.count){limit=trace(n.left,o,d,limit,normal,surface);return trace(n.right,o,d,limit,normal,surface);}
        for(uint32_t i=n.begin;i<n.begin+n.count;++i){const auto& t=triangles[i];auto e1=t.b-t.a,e2=t.c-t.a,p=cross(d,e2);float det=dot(e1,p);
            if(std::abs(det)<1e-10f)continue;
            float inv=1/det;auto s=o-t.a;float u=dot(s,p)*inv;if(u<0||u>1)continue;
            auto q=cross(s,e1);float v=dot(d,q)*inv;if(v<0||u+v>1)continue;
            float hit=dot(e2,q)*inv;if(hit>.001f&&hit<limit){limit=hit;normal=normalize(cross(e1,e2));surface=t.surface;}
        }
        return limit;
    }
};
}

// ---- verbatim legacy copy of engine/render/LumaWeaveHybridSdfBvh.h (before SPATIUM stage 43)
namespace aiverse::render::hybrid::legacy43_hybrid {
struct SdfBounds {
 SdfVec3 lo{INFINITY,INFINITY,INFINITY},hi{-INFINITY,-INFINITY,-INFINITY};
 void add(SdfVec3 p){lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};}
 double distance2(SdfVec3 p)const{
  auto d=[](double x,double a,double b){return std::max({a-x,x-b,0.0});};
  double x=d(p.x,lo.x,hi.x),y=d(p.y,lo.y,hi.y),z=d(p.z,lo.z,hi.z);return x*x+y*y+z*z;
 }
};
struct alignas(16) SdfGpuNode {float lo[4],hi[4];uint32_t links[4];};
static_assert(sizeof(SdfGpuNode)==48);
struct SdfGpuBvhPacket {std::vector<SdfGpuNode> nodes;std::vector<SdfGpuTriangle> triangles;double coordinateError{};SdfVec3 origin{};bool originKnown{};};
class SdfBvh {
 struct Node {SdfBounds bounds;uint32_t first{},count{},left{},right{};};
 std::vector<Node> nodes_;
 std::vector<SdfTriangle> triangles_;
 std::vector<uint32_t> order_;
 uint32_t buildNode(uint32_t first,uint32_t count){
  Node n{};n.first=first;n.count=count;
  for(uint32_t i=first;i<first+count;++i){const auto& t=triangles_[order_[i]];n.bounds.add(t.a);n.bounds.add(t.b);n.bounds.add(t.c);}
  uint32_t id=uint32_t(nodes_.size());nodes_.push_back(n);
  if(count<=8)return id;
  auto e=n.bounds.hi-n.bounds.lo;unsigned axis=e.x>=e.y&&e.x>=e.z?0:e.y>=e.z?1:2;
  auto center=[&](uint32_t i){const auto& t=triangles_[i];auto c=t.a*(1.0/3)+t.b*(1.0/3)+t.c*(1.0/3);return axis==0?c.x:axis==1?c.y:c.z;};
  uint32_t mid=first+count/2;
  std::nth_element(order_.begin()+first,order_.begin()+mid,order_.begin()+first+count,[&](uint32_t a,uint32_t b){double x=center(a),y=center(b);return x==y?a<b:x<y;});
  auto left=buildNode(first,mid-first),right=buildNode(mid,first+count-mid);
  nodes_[id].left=left;nodes_[id].right=right;nodes_[id].count=0;return id;
 }
public:
 bool build(const std::vector<SdfTriangle>& triangles,uint64_t budget){
  uint64_t n=triangles.size();
  if(!n||n>UINT32_MAX/2||n>budget/(sizeof(SdfTriangle)+sizeof(uint32_t)+2*sizeof(Node)))return false;
  auto valid=[](SdfVec3 p){return p.finite()&&std::max({std::abs(p.x),std::abs(p.y),std::abs(p.z)})<=1e9;};
  for(const auto& t:triangles)if(!valid(t.a)||!valid(t.b)||!valid(t.c))return false;
  SdfBvh next;next.triangles_=triangles;next.order_.resize(n);next.nodes_.reserve(2*n);
  std::iota(next.order_.begin(),next.order_.end(),0u);next.buildNode(0,uint32_t(n));
  nodes_.swap(next.nodes_);triangles_.swap(next.triangles_);order_.swap(next.order_);return true;
 }
 // Refit preserves original triangle indices and tree topology.
 double qualityCost()const{
  if(nodes_.empty())return 0;
  auto area=[](const SdfBounds& b){auto e=b.hi-b.lo;return 2*(e.x*e.y+e.y*e.z+e.z*e.x);};
  double root=area(nodes_[0].bounds);
  if(!(root>0))return double(triangles_.size());
  double cost=0;
  for(const auto& n:nodes_)cost+=area(n.bounds)/root*(n.count?double(n.count):1.0);
  return cost;
 }
 bool refit(const std::vector<SdfTriangle>& triangles){
  if(nodes_.empty()||triangles.size()!=triangles_.size())return false;
  auto valid=[](SdfVec3 p){return p.finite()&&std::max({std::abs(p.x),std::abs(p.y),std::abs(p.z)})<=1e9;};
  for(const auto& t:triangles)if(!valid(t.a)||!valid(t.b)||!valid(t.c))return false;
  std::copy(triangles.begin(),triangles.end(),triangles_.begin());
  for(size_t i=nodes_.size();i>0;--i){
   auto& n=nodes_[i-1];SdfBounds b;
   if(n.count){for(uint32_t j=n.first;j<n.first+n.count;++j){
    const auto& t=triangles_[order_[j]];b.add(t.a);b.add(t.b);b.add(t.c);
   }}else{
    const auto& a=nodes_[n.left].bounds;const auto& c=nodes_[n.right].bounds;
    b.add(a.lo);b.add(a.hi);b.add(c.lo);b.add(c.hi);
   }
   n.bounds=b;
  }
  return true;
 }
 std::optional<SdfGpuBvhPacket> exportGpu(SdfVec3 origin,uint64_t budget)const{
  if(nodes_.empty()||!origin.finite())return std::nullopt;
  uint64_t nb=uint64_t(nodes_.size())*sizeof(SdfGpuNode),tb=uint64_t(triangles_.size())*sizeof(SdfGpuTriangle);
  if(nb>budget||tb>budget-nb)return std::nullopt;
  SdfGpuBvhPacket p;p.origin=origin;p.originKnown=true;p.nodes.reserve(nodes_.size());p.triangles.reserve(triangles_.size());
  auto convert=[&](SdfVec3 v,float* dst){v=v-origin;double a[3]={v.x,v.y,v.z};double e=0;
   for(int i=0;i<3;++i){if(!std::isfinite(a[i])||std::abs(a[i])>1e6)return false;dst[i]=float(a[i]);double d=double(dst[i])-a[i];e+=d*d;}
   dst[3]=0;p.coordinateError=std::max(p.coordinateError,std::sqrt(e));return true;};
  for(const auto& n:nodes_){SdfGpuNode g{};if(!convert(n.bounds.lo,g.lo)||!convert(n.bounds.hi,g.hi))return std::nullopt;
   for(int i=0;i<3;++i){g.lo[i]=std::nextafter(g.lo[i],-INFINITY);g.hi[i]=std::nextafter(g.hi[i],INFINITY);}
   g.links[0]=n.first;g.links[1]=n.count;g.links[2]=n.left;g.links[3]=n.right;p.nodes.push_back(g);}
  for(auto i:order_){const auto& t=triangles_[i];SdfGpuTriangle g{};if(!convert(t.a,g.a)||!convert(t.b,g.b)||!convert(t.c,g.c))return std::nullopt;p.triangles.push_back(g);}
  return p;
 }
 // Exhausted query is unknown, not a conservative distance.
 std::optional<double> nearest(SdfVec3 p,uint32_t visitLimit)const{
  if(nodes_.empty()||!p.finite()||std::max({std::abs(p.x),std::abs(p.y),std::abs(p.z)})>1e9)return std::nullopt;
  uint32_t stack[64]={0},size=1,visits=0;double best=INFINITY;
  while(size){
   if(visits++>=visitLimit)return std::nullopt;
   const auto& n=nodes_[stack[--size]];
   if(n.bounds.distance2(p)>best)continue;
   if(n.count){for(uint32_t i=n.first;i<n.first+n.count;++i){double d=sdfTriangleDistance2(p,triangles_[order_[i]]);if(!std::isfinite(d))return std::nullopt;best=std::min(best,d);}}
   else{
    if(size+2>64)return std::nullopt;
    bool leftNear=nodes_[n.left].bounds.distance2(p)<=nodes_[n.right].bounds.distance2(p);
    stack[size++]=leftNear?n.right:n.left;stack[size++]=leftNear?n.left:n.right;
   }
  }
  return std::isfinite(best)?std::optional<double>(std::sqrt(best)):std::nullopt;
 }
};
}

// ---- verbatim legacy copy of engine/bake/MeshDistanceQueries.h (before SPATIUM stage 43)
// Reusable offline double precision mesh distance and winding queries.
// No rendering, ECS, GPU or light-baker target dependency.

namespace aiverse::bake::legacy43_mesh {
struct MeshDistanceQueryStats {
    uint64_t nodeVisits=0,distanceTests=0,rayTests=0,solidAngleTests=0;
    uint64_t rayRetries=0,exactFallbacks=0;
    uint64_t work()const{return nodeVisits+distanceTests+rayTests+solidAngleTests;}
};
namespace distance_detail {
struct D3 {
    double x=0,y=0,z=0;
    D3 operator+(D3 b)const{return {x+b.x,y+b.y,z+b.z};}
    D3 operator-(D3 b)const{return {x-b.x,y-b.y,z-b.z};}
    D3 operator*(double k)const{return {x*k,y*k,z*k};}
};
inline D3 d(render::float3 p){return {p.x,p.y,p.z};}
inline double dot(D3 a,D3 b){return a.x*b.x+a.y*b.y+a.z*b.z;}
inline D3 cross(D3 a,D3 b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
inline double len2(D3 p){return dot(p,p);}
inline double length(D3 p){return std::sqrt(len2(p));}
inline bool validPoint(render::float3 p){
    return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z)&&
        std::abs(p.x)<=1e6f&&std::abs(p.y)<=1e6f&&std::abs(p.z)<=1e6f;
}
struct Tri { D3 a,b,c; };
// Closest-point triangle Voronoi regions, double precision offline.
inline double distance2(D3 p,const Tri& t){
    const D3 ab=t.b-t.a,ac=t.c-t.a,ap=p-t.a;
    const double d1=dot(ab,ap),d2=dot(ac,ap);
    if(d1<=0&&d2<=0)return len2(ap);
    const D3 bp=p-t.b;
    const double d3=dot(ab,bp),d4=dot(ac,bp);
    if(d3>=0&&d4<=d3)return len2(bp);
    const double vc=d1*d4-d3*d2;
    if(vc<=0&&d1>=0&&d3<=0)return len2(ap-ab*(d1/(d1-d3)));
    const D3 cp=p-t.c;
    const double d5=dot(ab,cp),d6=dot(ac,cp);
    if(d6>=0&&d5<=d6)return len2(cp);
    const double vb=d5*d2-d1*d6;
    if(vb<=0&&d2>=0&&d6<=0)return len2(ap-ac*(d2/(d2-d6)));
    const double va=d3*d6-d5*d4;
    if(va<=0&&d4-d3>=0&&d5-d6>=0)
        return len2(bp-(t.c-t.b)*((d4-d3)/((d4-d3)+(d5-d6))));
    const double inv=1/(va+vb+vc);
    return len2(ap-ab*(vb*inv)-ac*(vc*inv));
}
inline double solidAngle(D3 p,const Tri& t){
    const D3 a=t.a-p,b=t.b-p,c=t.c-p;
    const double la=length(a),lb=length(b),lc=length(c);
    return 2*std::atan2(dot(a,cross(b,c)),
        la*lb*lc+dot(a,b)*lc+dot(b,c)*la+dot(c,a)*lb);
}

struct QueryWork {
    MeshDistanceQueryStats stats;
    uint64_t limit=0;
    bool charge(uint64_t& counter){
        if(stats.work()>=limit)return false;
        ++counter;return true;
    }
};
inline double component(D3 p,unsigned axis){return axis==0?p.x:axis==1?p.y:p.z;}
struct DistanceBox {
    D3 lo{1e30,1e30,1e30},hi{-1e30,-1e30,-1e30};
    void add(D3 p){
        lo={std::min(lo.x,p.x),std::min(lo.y,p.y),std::min(lo.z,p.z)};
        hi={std::max(hi.x,p.x),std::max(hi.y,p.y),std::max(hi.z,p.z)};
    }
    void add(const DistanceBox& b){add(b.lo);add(b.hi);}
    double lower2(D3 p)const{
        const auto gap=[](double x,double a,double b){return std::max({a-x,x-b,0.0});};
        return len2({gap(p.x,lo.x,hi.x),gap(p.y,lo.y,hi.y),gap(p.z,lo.z,hi.z)});
    }
    bool rayPossible(D3 p,unsigned axis)const{
        for(unsigned a=0;a<3;++a){
            const double v=component(p,a),mn=component(lo,a),mx=component(hi,a);
            const double tol=1e-12*(1+std::max({std::abs(v),std::abs(mn),std::abs(mx)}));
            if(v>mx+tol||(a!=axis&&v<mn-tol))return false;
        }
        return true;
    }
};
inline DistanceBox bounds(const Tri& t){DistanceBox b;b.add(t.a);b.add(t.b);b.add(t.c);return b;}

// Query only a validated closed consistently oriented mesh. A ray touching
// a projected edge/vertex or numerically ambiguous plane is never counted
// by an arbitrary half-open convention: retry a different axis, then use
// the original exhaustive solid-angle winding if all axes are ambiguous.
enum class RayCrossing { Miss, Positive, Negative, Ambiguous };
inline RayCrossing orientedCrossing(D3 p,const Tri& tri,unsigned axis,const DistanceBox& box){
    if(!box.rayPossible(p,axis))return RayCrossing::Miss;
    const unsigned u=(axis+1)%3,v=(axis+2)%3;
    const double ax=component(tri.a,u)-component(p,u),ay=component(tri.a,v)-component(p,v);
    const double bx=component(tri.b,u)-component(p,u),by=component(tri.b,v)-component(p,v);
    const double cx=component(tri.c,u)-component(p,u),cy=component(tri.c,v)-component(p,v);
    const double wa=bx*cy-by*cx,wb=cx*ay-cy*ax,wc=ax*by-ay*bx;
    const double det=wa+wb+wc;
    const double scale=std::max({std::abs(ax),std::abs(ay),std::abs(bx),std::abs(by),std::abs(cx),std::abs(cy)});
    const double tol=std::max(1e-30,scale*scale*1e-12);
    if(std::abs(det)<=tol)return RayCrossing::Ambiguous;
    const double sign=det>0?1.0:-1.0;
    if(wa*sign < -tol||wb*sign < -tol||wc*sign < -tol)return RayCrossing::Miss;
    const double hit=(wa*(component(tri.a,axis)-component(p,axis))+
                      wb*(component(tri.b,axis)-component(p,axis))+
                      wc*(component(tri.c,axis)-component(p,axis)))/det;
    const double hitTol=1e-12*(1+std::max({std::abs(component(p,axis)),
        std::abs(component(box.lo,axis)),std::abs(component(box.hi,axis))}));
    if(hit < -hitTol)return RayCrossing::Miss;
    if(hit<=hitTol||wa*sign<=tol||wb*sign<=tol||wc*sign<=tol)return RayCrossing::Ambiguous;
    return det>0?RayCrossing::Positive:RayCrossing::Negative;
}

// Balanced median BVH with deterministic triangle-index tie breaks. Build
// work is bounded by the caller's triangle cap, queries by QueryWork.
class MeshDistanceBvh final {
    struct Node {DistanceBox box;uint32_t begin=0,count=0,left=0,right=0;};
    const std::vector<Tri>& tris_;
    std::vector<DistanceBox> boxes_;
    std::vector<uint32_t> order_;
    std::vector<Node> nodes_;
    uint32_t build(uint32_t begin,uint32_t end){
        const uint32_t id=uint32_t(nodes_.size());nodes_.push_back({});
        DistanceBox box,centroids;
        for(uint32_t i=begin;i<end;++i){
            const auto& b=boxes_[order_[i]];
            box.add(b);centroids.add((b.lo+b.hi)*0.5);
        }
        nodes_[id].box=box;
        const uint32_t count=end-begin;
        if(count<=4){nodes_[id].begin=begin;nodes_[id].count=count;return id;}
        const D3 span=centroids.hi-centroids.lo;
        const unsigned axis=span.x>=span.y&&span.x>=span.z?0u:span.y>=span.z?1u:2u;
        const uint32_t middle=begin+count/2;
        std::nth_element(order_.begin()+begin,order_.begin()+middle,order_.begin()+end,
            [&](uint32_t a,uint32_t b){
                const double x=component(boxes_[a].lo+boxes_[a].hi,axis);
                const double y=component(boxes_[b].lo+boxes_[b].hi,axis);
                return x<y||(x==y&&a<b);
            });
        const uint32_t left=build(begin,middle),right=build(middle,end);
        nodes_[id].left=left;nodes_[id].right=right;return id;
    }
    bool nearest(uint32_t id,D3 p,double& best,QueryWork& work)const{
        if(!work.charge(work.stats.nodeVisits))return false;
        const auto& n=nodes_[id];
        if(n.box.lower2(p)>best*(1+1e-12)+1e-24)return true;
        if(n.count){
            for(uint32_t i=n.begin;i<n.begin+n.count;++i){
                if(!work.charge(work.stats.distanceTests))return false;
                best=std::min(best,distance2(p,tris_[order_[i]]));
            }
            return true;
        }
        auto left=n.left,right=n.right;
        if(nodes_[right].box.lower2(p)<nodes_[left].box.lower2(p))std::swap(left,right);
        return nearest(left,p,best,work)&&nearest(right,p,best,work);
    }
    bool ray(uint32_t id,D3 p,unsigned axis,int& winding,bool& ambiguous,QueryWork& work)const{
        if(!work.charge(work.stats.nodeVisits))return false;
        const auto& n=nodes_[id];
        if(!n.box.rayPossible(p,axis))return true;
        if(n.count){
            for(uint32_t i=n.begin;i<n.begin+n.count;++i){
                if(!work.charge(work.stats.rayTests))return false;
                const auto index=order_[i];
                const auto crossing=orientedCrossing(p,tris_[index],axis,boxes_[index]);
                if(crossing==RayCrossing::Ambiguous){ambiguous=true;return true;}
                if(crossing==RayCrossing::Positive)++winding;
                if(crossing==RayCrossing::Negative)--winding;
            }
            return true;
        }
        if(!ray(n.left,p,axis,winding,ambiguous,work))return false;
        return ambiguous||ray(n.right,p,axis,winding,ambiguous,work);
    }
public:
    explicit MeshDistanceBvh(const std::vector<Tri>& tris):tris_(tris){
        boxes_.reserve(tris.size());for(const auto& t:tris)boxes_.push_back(bounds(t));
        order_.resize(tris.size());std::iota(order_.begin(),order_.end(),0u);
        nodes_.reserve(tris.size()*2);
        if(!tris.empty())build(0,uint32_t(tris.size()));
    }
    bool nearestSquared(D3 p,double& best,QueryWork& work)const{
        best=std::numeric_limits<double>::infinity();
        return !nodes_.empty()&&nearest(0,p,best,work);
    }
    bool inside(D3 p,bool& result,QueryWork& work,bool& windingInvalid)const{
        windingInvalid=false;
        if(nodes_.empty())return false;
        for(unsigned axis=0;axis<3;++axis){
            int winding=0;bool ambiguous=false;
            if(!ray(0,p,axis,winding,ambiguous,work))return false;
            if(!ambiguous){result=winding!=0;return true;}
            ++work.stats.rayRetries;
        }
        ++work.stats.exactFallbacks;
        double angle=0;
        for(const auto& tri:tris_){
            if(!work.charge(work.stats.solidAngleTests))return false;
            angle+=solidAngle(p,tri);
        }
        constexpr double fourPi=12.56637061435917295385;
        const double winding=std::abs(angle/fourPi);
        if(!std::isfinite(winding)||std::abs(winding-std::round(winding))>0.05){
            windingInvalid=true;return false;
        }
        result=winding>0.5;return true;
    }
};
} // distance_detail
} // aiverse::bake

// ---- verbatim legacy copy of buildSurfaceRayVirtualBvh (engine/render/MacroSurfaceRayVirtualBvh.h)
namespace aiverse::render::macro::legacy43 {
inline bool buildSurfaceRayVirtualBvh(std::span<const SurfaceRayVirtualBounds> faces,SurfaceRayVirtualBvh& out)noexcept{
    out={};if(faces.empty()||faces.size()>maxSurfaceRayVirtualFaces)return false;
    std::array<uint32_t,maxSurfaceRayVirtualFaces> ids{};
    for(uint32_t i=0;i<faces.size();++i){if(!validSurfaceRayVirtualBounds(faces[i]))return false;ids[i]=i;}
    const auto emit=[&](auto&& self,uint32_t first,uint32_t last)->void{
        const uint32_t at=out.count++;auto& node=out.nodes[at];node.bounds=faces[ids[first]];
        for(uint32_t i=first+1;i<last;++i)for(uint32_t k=0;k<3;++k){node.bounds.lo[k]=std::min(node.bounds.lo[k],faces[ids[i]].lo[k]);node.bounds.hi[k]=std::max(node.bounds.hi[k],faces[ids[i]].hi[k]);}
        if(last-first==1){node.face=ids[first]+1u;node.skip=out.count;return;}
        uint32_t axis=0;
        for(uint32_t k=1;k<3;++k)if(double(node.bounds.hi[k])-node.bounds.lo[k]>double(node.bounds.hi[axis])-node.bounds.lo[axis])axis=k;
        std::sort(ids.begin()+first,ids.begin()+last,[&](uint32_t a,uint32_t b){const double x=double(faces[a].lo[axis])+faces[a].hi[axis],y=double(faces[b].lo[axis])+faces[b].hi[axis];return x==y?a<b:x<y;});
        const uint32_t mid=first+(last-first)/2u;self(self,first,mid);self(self,mid,last);node.skip=out.count;
    };
    emit(emit,0,uint32_t(faces.size()));return out.count==2u*faces.size()-1u;
}
}

#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
