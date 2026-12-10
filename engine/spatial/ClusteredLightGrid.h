#pragma once
#include "GpuQueryTypes.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

namespace aiverse::spatial {

// Clustered (froxel) light assignment, SPATIUM stage 44. CPU reference and
// fast CPU binner; GpuClusteredLights.h runs the same test on the GPU.
//
// View space: x right, y up, the camera looks down -z; view depth d = -z > 0.
// The frustum is split into tilesX x tilesY uniform NDC tiles and `slices`
// exponential depth slices. Slice k spans depth [d_k, d_{k+1}] with
//   d_k = near * (far/near)^(k/slices),  d_0 = near, d_slices = far exactly.
// Shading lookup of a view depth d:
//   slice = floor(log2(d) * scale + bias), scale = slices / log2(far/near),
//   bias = -slices * log2(near) / log2(far/near)   (clusterSliceScaleBias)
// clamped to [0, slices-1]. Cluster index = x + tilesX*(y + tilesY*slice),
// tile x from NDC u in [-1,1]: floor((u+1)/2*tilesX).
// The cluster AABB is the view-space box of the 8 corners of its frustum
// chunk (a conservative superset of the chunk; x/y extents are linear in d).
// Bounds are cooked on the CPU in double and uploaded, so CPU and GPU test
// identical boxes.
//
// Lights (view space): sphere lights (centre, radius) and spot lights (apex,
// unit axis, range, half angle). A spot is tested against its tight bounding
// sphere AND a cone-vs-sphere cull against the cluster AABB's bounding sphere
// (axis cross product, no catastrophic cancellation). Spots wider than 90
// degrees are treated as sphere lights of radius `range`.
//
// Conservativeness: each test is inflated by margin m = kClusterLightMargin *
// marginScale * (sum of the magnitudes involved). marginScale 1 is the
// published reference and what the GPU uses; rounding differences between
// devices are ~100x smaller than m, so GPU lists satisfy
//   exact(marginScale 0) <= GPU <= reference(marginScale 2)  (as sets).
// The margin also covers lookup rounding of up to ~1e-5 of the view distance.
//
// Output CSR: ranges[c] = {offset, count} with offset the exclusive prefix of
// the full counts and count the full count; indices hold each cluster's light
// indices in ascending order. Only indices at positions < capacity are
// stored; overflow = total > capacity. A consumer must treat a cluster with
// offset+count > capacity as truncated (fall back to all lights).
inline constexpr float kClusterLightMargin=1e-5f;
inline constexpr uint32_t kClusterMaxClusters=1u<<16;  // clusters*lights < 2^32
inline constexpr uint32_t kClusterMaxLights=65535u;
inline constexpr uint32_t kClusterMaxCapacity=1u<<28;

struct ClusterGridConfig {
    uint32_t tilesX=16,tilesY=9,slices=24;
    float nearZ=0.1f,farZ=1000.f;               // positive view depths
    float tanHalfFovX=1.7777778f,tanHalfFovY=1.f; // |x|/d and |y|/d at the NDC edge
    uint32_t capacity=1u<<16;                   // global light-index list capacity
    uint32_t clusters()const{return tilesX*tilesY*slices;}
};
inline bool validClusterGridConfig(const ClusterGridConfig& c){
    const auto fin=[](float v){return std::isfinite(v);};
    return c.tilesX&&c.tilesY&&c.slices&&c.tilesX<=4096&&c.tilesY<=4096&&c.slices<=4096&&
           uint64_t(c.tilesX)*c.tilesY*c.slices<=kClusterMaxClusters&&c.capacity<=kClusterMaxCapacity&&
           fin(c.nearZ)&&fin(c.farZ)&&c.nearZ>0&&c.farZ>c.nearZ&&double(c.farZ)/c.nearZ<=1e9&&
           fin(c.tanHalfFovX)&&fin(c.tanHalfFovY)&&c.tanHalfFovX>0&&c.tanHalfFovY>0&&
           c.tanHalfFovX<=1e4f&&c.tanHalfFovY<=1e4f&&c.farZ<=1e9f;
}

// 64-byte light record (GPU ABI).
struct alignas(16) GpuClusterLight {
    std::array<float,4> sphere{}; // xyz bounding-sphere centre, w radius
    std::array<float,4> apex{};   // spot: xyz apex, w range
    std::array<float,4> axis{};   // spot: xyz unit axis, w cos(half angle)
    std::array<float,4> cone{};   // x sin(half angle), y kind (0 sphere, 1 spot), zw 0
};
static_assert(sizeof(GpuClusterLight)==64);

inline GpuClusterLight makeClusterSphereLight(std::array<float,3> centre,float radius){
    GpuClusterLight l;
    l.sphere={centre[0],centre[1],centre[2],radius};
    l.apex={centre[0],centre[1],centre[2],radius};
    l.axis={0,0,-1,-1};
    return l;
}
// halfAngle in radians; axis need not be normalised (zero axis -> sphere).
inline GpuClusterLight makeClusterSpotLight(std::array<float,3> apex,std::array<float,3> axis,float range,float halfAngle){
    const double len=std::sqrt(double(axis[0])*axis[0]+double(axis[1])*axis[1]+double(axis[2])*axis[2]);
    constexpr double kHalfPi=1.5707963267948966;
    if(!(len>0)||!(halfAngle>=0)||!(double(halfAngle)<kHalfPi))return makeClusterSphereLight(apex,range);
    const double ax=axis[0]/len,ay=axis[1]/len,az=axis[2]/len,c=std::cos(double(halfAngle)),s=std::sin(double(halfAngle));
    double offset,radius;
    if(c>=0.70710678118654752){radius=double(range)/(2*c);offset=radius;}
    else{offset=double(range)*c;radius=double(range)*s;}
    GpuClusterLight l;
    l.sphere={float(apex[0]+ax*offset),float(apex[1]+ay*offset),float(apex[2]+az*offset),float(radius*(1+1e-6))};
    l.apex={apex[0],apex[1],apex[2],range};
    l.axis={float(ax),float(ay),float(az),float(c)};
    l.cone={float(s),1,0,0};
    return l;
}
inline bool validClusterLight(const GpuClusterLight& l){
    for(int k=0;k<4;++k)if(!std::isfinite(l.sphere[k])||!std::isfinite(l.apex[k])||!std::isfinite(l.axis[k])||!std::isfinite(l.cone[k]))return false;
    for(int k=0;k<3;++k)if(std::fabs(l.sphere[k])>1e9f||std::fabs(l.apex[k])>1e9f)return false;
    return l.sphere[3]>=0&&l.sphere[3]<=1e9f&&l.apex[3]>=0&&l.apex[3]<=1e9f&&(l.cone[1]==0||l.cone[1]==1);
}

inline double clusterSliceDepth(const ClusterGridConfig& c,uint32_t k){
    if(k==0)return c.nearZ;
    if(k>=c.slices)return c.farZ;
    return double(c.nearZ)*std::pow(double(c.farZ)/double(c.nearZ),double(k)/double(c.slices));
}
inline std::array<float,2> clusterSliceScaleBias(const ClusterGridConfig& c){
    const double l=std::log2(double(c.farZ)/c.nearZ);
    return {float(c.slices/l),float(-double(c.slices)*std::log2(double(c.nearZ))/l)};
}
inline uint32_t clusterSliceOf(const ClusterGridConfig& c,float depth){
    const auto sb=clusterSliceScaleBias(c);
    const float s=std::floor(std::log2(std::max(depth,1e-30f))*sb[0]+sb[1]);
    return s<0?0u:s>=float(c.slices)?c.slices-1:uint32_t(s);
}
// NDC u,v in [-1,1], positive view depth.
inline uint32_t clusterIndexOf(const ClusterGridConfig& c,float u,float v,float depth){
    auto tile=[](float t,uint32_t n){const float f=std::floor((t+1)*0.5f*float(n));return f<0?0u:f>=float(n)?n-1:uint32_t(f);};
    return tile(u,c.tilesX)+c.tilesX*(tile(v,c.tilesY)+c.tilesY*clusterSliceOf(c,depth));
}

// View-space AABBs (GpuBounds, w = 0), index x + tilesX*(y + tilesY*slice).
inline std::vector<GpuBounds> buildClusterBounds(const ClusterGridConfig& c){
    std::vector<GpuBounds> out;
    if(!validClusterGridConfig(c))return out;
    out.resize(c.clusters());
    auto extent=[](double t0,double t1,double tanHalf,double d0,double d1,float& lo,float& hi){
        const double v[4]={t0*tanHalf*d0,t0*tanHalf*d1,t1*tanHalf*d0,t1*tanHalf*d1};
        lo=float(std::min(std::min(v[0],v[1]),std::min(v[2],v[3])));
        hi=float(std::max(std::max(v[0],v[1]),std::max(v[2],v[3])));
        // float rounding must not shrink the box
        if(double(lo)>std::min(std::min(v[0],v[1]),std::min(v[2],v[3])))lo=std::nextafter(lo,-INFINITY);
        if(double(hi)<std::max(std::max(v[0],v[1]),std::max(v[2],v[3])))hi=std::nextafter(hi,INFINITY);
    };
    for(uint32_t k=0;k<c.slices;++k){
        const double d0=clusterSliceDepth(c,k),d1=clusterSliceDepth(c,k+1);
        float zlo=float(-d1),zhi=float(-d0);
        if(double(zlo)>-d1)zlo=std::nextafter(zlo,-INFINITY);
        if(double(zhi)<-d0)zhi=std::nextafter(zhi,INFINITY);
        for(uint32_t y=0;y<c.tilesY;++y){
            float ylo,yhi;
            extent(-1+2.0*y/c.tilesY,-1+2.0*(y+1)/c.tilesY,c.tanHalfFovY,d0,d1,ylo,yhi);
            for(uint32_t x=0;x<c.tilesX;++x){
                float xlo,xhi;
                extent(-1+2.0*x/c.tilesX,-1+2.0*(x+1)/c.tilesX,c.tanHalfFovX,d0,d1,xlo,xhi);
                out[x+c.tilesX*(y+c.tilesY*k)]={{xlo,ylo,zlo,0},{xhi,yhi,zhi,0}};
            }
        }
    }
    return out;
}

// The shared conservative test. Same float operation order as the shaders
// (gpu_cluster_detail::kTest); no FMA-sensitive cancellation.
inline bool clusterLightTouches(const GpuBounds& b,const GpuClusterLight& l,float marginScale=1.f){
    const float m=kClusterLightMargin*marginScale;
    // Sphere vs AABB, closest point.
    const float r=l.sphere[3];
    float scale=r,dist2=0;
    for(int k=0;k<3;++k){
        const float c=l.sphere[k];
        const float d=std::min(std::max(c,b.lo[k]),b.hi[k])-c;
        dist2+=d*d;
        scale+=std::fabs(c);
    }
    const float rr=r+m*scale;
    if(dist2>rr*rr)return false;
    if(l.cone[1]==0)return true;
    // Spot: cone vs the AABB's bounding sphere.
    float vx=(b.lo[0]+b.hi[0])*0.5f-l.apex[0],vy=(b.lo[1]+b.hi[1])*0.5f-l.apex[1],vz=(b.lo[2]+b.hi[2])*0.5f-l.apex[2];
    const float ex=(b.hi[0]-b.lo[0])*0.5f,ey=(b.hi[1]-b.lo[1])*0.5f,ez=(b.hi[2]-b.lo[2])*0.5f;
    const float rs=std::sqrt(ex*ex+ey*ey+ez*ez);
    const float ax=l.axis[0],ay=l.axis[1],az=l.axis[2];
    const float along=vx*ax+vy*ay+vz*az;
    const float cx=vy*az-vz*ay,cy=vz*ax-vx*az,cz=vx*ay-vy*ax;
    const float perp=std::sqrt(cx*cx+cy*cy+cz*cz);
    const float mc=m*(std::fabs(vx)+std::fabs(vy)+std::fabs(vz)+rs+l.apex[3]);
    const float range=l.apex[3];
    if(along>range+rs+mc)return false;          // beyond the range
    if(along<-(rs+mc))return false;             // behind the apex
    if(l.axis[3]*perp-along*l.cone[0]>rs+mc)return false; // outside the cone angle
    return true;
}

struct ClusterLightLists {
    std::vector<std::array<uint32_t,2>> ranges; // per cluster {offset, full count}
    std::vector<uint32_t> indices;              // min(total, capacity) entries
    uint32_t total=0;
    bool overflow=false;
    bool valid=false;
    // Light list of cluster c (stored part only).
    std::span<const uint32_t> cluster(uint32_t c)const{
        const auto [o,n]=ranges[c];
        if(o>=indices.size())return {};
        return {indices.data()+o,std::min<size_t>(n,indices.size()-o)};
    }
    bool truncated(uint32_t c)const{return uint64_t(ranges[c][0])+ranges[c][1]>indices.size();}
};
inline bool validClusterInput(const ClusterGridConfig& c,std::span<const GpuClusterLight> lights){
    if(!validClusterGridConfig(c)||lights.size()>kClusterMaxLights)return false;
    for(const auto& l:lights)if(!validClusterLight(l))return false;
    return true;
}
inline void finishClusterLists(ClusterLightLists& out,const std::vector<std::vector<uint32_t>>& bins,uint32_t capacity){
    out.ranges.resize(bins.size());
    uint64_t total=0;
    for(size_t c=0;c<bins.size();++c){out.ranges[c]={uint32_t(total),uint32_t(bins[c].size())};total+=bins[c].size();}
    out.total=uint32_t(total);out.overflow=total>capacity;
    out.indices.clear();out.indices.reserve(std::min<uint64_t>(total,capacity));
    for(const auto& b:bins)for(uint32_t i:b){if(out.indices.size()==capacity)break;out.indices.push_back(i);}
    out.valid=true;
}

// Brute-force oracle: every cluster against every light, O(clusters*lights).
inline ClusterLightLists clusterLightsReference(const ClusterGridConfig& c,std::span<const GpuClusterLight> lights,
                                                float marginScale=1.f){
    ClusterLightLists out;
    if(!validClusterInput(c,lights))return out;
    const auto bounds=buildClusterBounds(c);
    std::vector<std::vector<uint32_t>> bins(bounds.size());
    for(size_t k=0;k<bounds.size();++k)
        for(uint32_t i=0;i<lights.size();++i)if(clusterLightTouches(bounds[k],lights[i],marginScale))bins[k].push_back(i);
    finishClusterLists(out,bins,c.capacity);
    return out;
}

// Fast CPU binner: per light, prefilter slices/rows/columns whose AABB extent
// overlaps the light's inflated bounding box, then apply the exact same
// clusterLightTouches. Output is identical to clusterLightsReference.
inline ClusterLightLists buildClusterLights(const ClusterGridConfig& c,std::span<const GpuClusterLight> lights,
                                            float marginScale=1.f){
    ClusterLightLists out;
    if(!validClusterInput(c,lights))return out;
    const auto bounds=buildClusterBounds(c);
    std::vector<std::vector<uint32_t>> bins(bounds.size());
    const uint32_t X=c.tilesX,Y=c.tilesY;
    const float m=kClusterLightMargin*marginScale;
    for(uint32_t i=0;i<lights.size();++i){
        const auto& l=lights[i];
        const float r=l.sphere[3];
        float scale=r;for(int k=0;k<3;++k)scale+=std::fabs(l.sphere[k]);
        // Necessary condition of the closest-point test, padded for rounding.
        const double pad=double(r+m*scale)*1.001+1e-22+1e-6*double(scale);
        double lo[3],hi[3];
        for(int k=0;k<3;++k){lo[k]=l.sphere[k]-pad;hi[k]=l.sphere[k]+pad;}
        for(uint32_t z=0;z<c.slices;++z){
            const auto& zb=bounds[X*Y*z];
            if(zb.hi[2]<lo[2]||zb.lo[2]>hi[2])continue;
            for(uint32_t y=0;y<Y;++y){
                const auto& yb=bounds[X*(y+Y*z)];
                if(yb.hi[1]<lo[1]||yb.lo[1]>hi[1])continue;
                // x extents are monotonic in x: binary search the first column.
                uint32_t a=0,e=X;
                while(a<e){const uint32_t mid=(a+e)/2;if(bounds[mid+X*(y+Y*z)].hi[0]<lo[0])a=mid+1;else e=mid;}
                for(uint32_t x=a;x<X;++x){
                    const uint32_t cell=x+X*(y+Y*z);
                    if(bounds[cell].lo[0]>hi[0])break;
                    if(clusterLightTouches(bounds[cell],l,marginScale))bins[cell].push_back(i);
                }
            }
        }
    }
    finishClusterLists(out,bins,c.capacity);
    return out;
}

} // namespace aiverse::spatial
