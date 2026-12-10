// CPU-built, GPU-consumed BVH for the opt-in Metal GI reference backend.
// One contiguous 48-byte node and 64-byte triangle stream; both have stable
// C++/Metal layouts, with deterministic centroid splits and a bounded stack.
// This is NOT the final chunk-streamed GPU BVH: a snapshot still flattens
// changed geometry on publication. It removes per-ray O(all triangles) scans.
#pragma once
#include "GiChunkedGeometry.h"
#include "../spatial/SpatialPredicates.h"
#include "../spatial/MedianSplitHierarchy.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <span>
#include <vector>

namespace aiverse::render {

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
        result.buildTree(nullptr);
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
            result.buildTree(nullptr);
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
            result.buildTree(&order);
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
    // SPATIUM median-split hierarchy: stable centroid sort on the longest
    // node-bounds axis, leaves of <= kLeafSize, preorder node numbering.
    void buildTree(std::vector<uint32_t>* sourceOrder) {
        struct Ops {
            GiGpuBvh& bvh;
            std::vector<uint32_t>* sourceOrder;
            const GiGpuBvhTri& at(uint32_t i) const {
                return bvh.triangles[sourceOrder?(*sourceOrder)[i]:i];
            }
            uint32_t open(uint32_t first,uint32_t count,uint32_t depth) {
                if(depth>=kGpuStackCapacity-2)
                    throw std::invalid_argument("GPU GI BVH depth limit exceeded");
                float3 lo=low(at(first)),hi=high(at(first));
                for(uint32_t i=first+1;i<first+count;++i) {
                    lo=min3(lo,low(at(i)));
                    hi=max3(hi,high(at(i)));
                }
                const uint32_t index=uint32_t(bvh.nodes.size());
                bvh.nodes.push_back({{lo.x,lo.y,lo.z,0},{hi.x,hi.y,hi.z,0},{}});
                return index;
            }
            bool leaf(uint32_t node,uint32_t first,uint32_t count) {
                if(count>kLeafSize)return false;
                bvh.nodes[node].meta={0,0,first,count};
                return true;
            }
            int split(uint32_t node) const {
                const auto& n=bvh.nodes[node];
                const float3 ext=float3{n.hi.x,n.hi.y,n.hi.z}-float3{n.lo.x,n.lo.y,n.lo.z};
                int axisIndex=ext.x>=ext.y?0:1;
                if(ext.z>axis(ext,axisIndex))axisIndex=2;
                return axisIndex;
            }
            static float centroid(const GiGpuBvhTri& t,int k) {
                return axis(xyz(t.a)+xyz(t.b)+xyz(t.c),k);
            }
            void inner(uint32_t node,uint32_t left,uint32_t right) {
                bvh.nodes[node].meta={left,right,0,0};
            }
        };
        if(sourceOrder){
            struct IndexOps : Ops {
                auto less(uint32_t node,uint32_t,uint32_t) {
                    const int k=this->split(node);
                    const auto* tris=&this->bvh.triangles;
                    return [k,tris](uint32_t a,uint32_t b){return centroid((*tris)[a],k)<centroid((*tris)[b],k);};
                }
            } ops{{*this,sourceOrder}};
            spatial::buildMedianSplitHierarchy(std::span<uint32_t>(*sourceOrder),
                                               spatial::MedianPartition::StableSort,ops);
        }else{
            struct TriangleOps : Ops {
                auto less(uint32_t node,uint32_t,uint32_t) {
                    const int k=this->split(node);
                    return [k](const GiGpuBvhTri& a,const GiGpuBvhTri& b){return centroid(a,k)<centroid(b,k);};
                }
            } ops{{*this,nullptr}};
            spatial::buildMedianSplitHierarchy(std::span<GiGpuBvhTri>(triangles),
                                               spatial::MedianPartition::StableSort,ops);
        }
    }
};

} // namespace aiverse::render
