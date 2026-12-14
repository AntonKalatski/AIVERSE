// Capture the actual fallback terrain geometry before GPU upload discards
// CPU vertices. Only integer-centimetre compatible boundary profiles are
// certified; a clipped/non-grid edge that cannot be certified stays fallback.
#pragma once
#include "engine/render/GeometryClipmapCoverage.h"
#include "engine/world/TerraWeaveTerrainPatch.h"
#include <tuple>

namespace aiverse::terraweave {
struct TerraWeaveClipmapTileCertificate {
    render::GeometryClipmapSurfaceKind kind=render::GeometryClipmapSurfaceKind::Unknown;
    uint32_t triangles=0,drawCalls=0;
    std::array<std::vector<render::GeometryClipmapBoundaryPoint>,4> edges;
};

namespace clipmap_tile_detail {
inline bool samePoint(const Vec3& a,const Vec3& b) {
    return a.x==b.x&&a.y==b.y&&a.z==b.z;
}
inline std::optional<int64_t> exactCm(Real v,int64_t limit) {
    if(q16(v)< -limit*kQ16One/100-kQ16One||
       q16(v)>limit*kQ16One/100+kQ16One)return std::nullopt;
    const int64_t n=q16(v)*100;
    const int64_t cm=n>=0?(n+kQ16One/2)/kQ16One:(n-kQ16One/2)/kQ16One;
    if(cm< -limit||cm>limit||Real::fromRatio(cm,100)!=v)return std::nullopt;
    return cm;
}
inline bool regularGrid(const TerrainPatch& p) {
    if(p.clippedSurface||!validTerrainPatchTopology(p)||
       p.heightsCm.size()!=size_t(p.resolution)*p.resolution)return false;
    const uint32_t n=p.resolution;
    const Vec3 origin{Real::fromInt(int64_t(p.cell.x)*p.cellSizeMetres),{},
                      Real::fromInt(int64_t(p.cell.z)*p.cellSizeMetres)};
    const auto point=[&](uint32_t x,uint32_t z) {
        return origin+Vec3{Real::fromRatio(int64_t(x)*p.cellSizeMetres,n-1),
                           Real::fromRatio(p.heightsCm[size_t(z)*n+x],100),
                           Real::fromRatio(int64_t(z)*p.cellSizeMetres,n-1)};
    };
    size_t i=0;
    for(uint32_t z=0;z+1<n;++z)for(uint32_t x=0;x+1<n;++x) {
        const auto a=point(x,z),b=point(x+1,z),c=point(x+1,z+1),d=point(x,z+1);
        const auto& t=p.collision[i++];const auto& u=p.collision[i++];
        if(!samePoint(t.a,a)||!samePoint(t.b,c)||!samePoint(t.c,b)||
           !samePoint(u.a,a)||!samePoint(u.b,d)||!samePoint(u.c,c))return false;
    }
    return true;
}
}

inline TerraWeaveClipmapTileCertificate makeTerraWeaveClipmapTileCertificate(
        const TerrainPatch& visual,bool regularSourcePreserved=true) {
    using namespace render;
    using namespace clipmap_tile_detail;
    TerraWeaveClipmapTileCertificate out;
    if(visual.cell.y||visual.cellSizeMetres<16||visual.cellSizeMetres>4096||
       !validTerrainPatchTopology(visual))return out;
    const int64_t span=int64_t(visual.cellSizeMetres)*100;
    const int64_t x0=int64_t(visual.cell.x)*span,z0=int64_t(visual.cell.z)*span;
    if(x0< -100000000||z0< -100000000||x0>100000000-span||z0>100000000-span)return out;
    const bool flat=!visual.clippedSurface&&visual.resolution==2&&visual.heightsCm.size()==4&&
        std::all_of(visual.heightsCm.begin(),visual.heightsCm.end(),
                    [&](int32_t h){return h==visual.heightsCm.front();});
    out.triangles=flat?2:uint32_t(visual.collision.size());
    out.drawCalls=out.triangles?1:0; // logical primitive submission, not measured GPU draws
    const bool regular=regularGrid(visual);
    out.kind=visual.clippedSurface?GeometryClipmapSurfaceKind::ClippedOrVolume:
             flat?GeometryClipmapSurfaceKind::FlatQuad:
             regular&&regularSourcePreserved&&visual.resolution>2?
                 GeometryClipmapSurfaceKind::Heightfield:GeometryClipmapSurfaceKind::AuthoredMesh;
    // The existing flat-quad renderer uses these exact four corners.
    if(flat) {
        const auto h=visual.heightsCm.front();
        if(!clipmap_coverage_detail::validHeight(h))return out;
        for(size_t side=0;side<4;++side) {
            const int64_t lo=side<2?z0:x0;
            out.edges[side]={{lo,h},{lo+span,h}};
        }
        return out;
    }
    // For the verified regular triangulation, extract the actual authored
    // visual edge samples after the existing adaptive stitching operation.
    if(regular) {
        const uint32_t n=visual.resolution;
        for(size_t side=0;side<4;++side) {
            const int64_t lo=side<2?z0:x0;
            auto& profile=out.edges[side];
            profile.reserve(n);
            for(uint32_t i=0;i<n;++i) {
                const auto along=exactCm(Real::fromRatio(int64_t(i)*visual.cellSizeMetres,n-1),
                                         span);
                const uint32_t x=side==0?0:side==1?n-1:i;
                const uint32_t z=side==2?0:side==3?n-1:i;
                const auto h=visual.heightsCm[size_t(z)*n+x];
                if(!along||!clipmap_coverage_detail::validHeight(h)) {
                    profile.clear();break;
                }
                profile.push_back({lo+*along,h});
            }
            if(!clipmap_coverage_detail::validProfile(profile,lo,lo+span))profile.clear();
        }
        return out;
    }
    // Clipped terrain may still have a completely intact exterior edge.
    // Certify only a continuous, unambiguous chain of actual triangle edges.
    struct Segment {int64_t a=0,b=0;int32_t ha=0,hb=0;};
    std::array<std::vector<Segment>,4> edges;
    std::array<bool,4> invalid{};
    const Real xMin=Real::fromRatio(x0,100),xMax=Real::fromRatio(x0+span,100);
    const Real zMin=Real::fromRatio(z0,100),zMax=Real::fromRatio(z0+span,100);
    for(const auto& tri:visual.collision) {
        const Vec3 v[3]={tri.a,tri.b,tri.c};
        for(size_t i=0;i<3;++i) {
            const auto& a=v[i];const auto& b=v[(i+1)%3];
            const auto add=[&](size_t side,Real aa,Real bb) {
                if(invalid[side])return;
                const auto u=exactCm(aa,kWorldLimitCm),w=exactCm(bb,kWorldLimitCm);
                const auto ha=exactCm(a.y,clipmap_coverage_detail::maxHeightCm);
                const auto hb=exactCm(b.y,clipmap_coverage_detail::maxHeightCm);
                if(!u||!w||!ha||!hb||*u==*w||edges[side].size()>=1024) {
                    invalid[side]=true;return;
                }
                if(*u<*w)edges[side].push_back({*u,*w,int32_t(*ha),int32_t(*hb)});
                else edges[side].push_back({*w,*u,int32_t(*hb),int32_t(*ha)});
            };
            if(a.x==b.x&&a.x==xMin)add(0,a.z,b.z);
            if(a.x==b.x&&a.x==xMax)add(1,a.z,b.z);
            if(a.z==b.z&&a.z==zMin)add(2,a.x,b.x);
            if(a.z==b.z&&a.z==zMax)add(3,a.x,b.x);
        }
    }
    for(size_t side=0;side<4;++side) {
        if(invalid[side]||edges[side].empty())continue;
        auto& e=edges[side];
        std::sort(e.begin(),e.end(),[](const auto& a,const auto& b){
            return std::tie(a.a,a.b,a.ha,a.hb)<std::tie(b.a,b.b,b.ha,b.hb);
        });
        auto& profile=out.edges[side];
        const int64_t lo=side<2?z0:x0;
        int64_t cursor=lo;int32_t h=e.front().ha;
        profile.push_back({cursor,h});
        for(const auto& seg:e) {
            if(seg.a!=cursor||seg.ha!=h||seg.b<=cursor||seg.b>lo+span) {
                profile.clear();break;
            }
            cursor=seg.b;h=seg.hb;profile.push_back({cursor,h});
        }
        if(!clipmap_coverage_detail::validProfile(profile,lo,lo+span))profile.clear();
    }
    return out;
}
} // namespace aiverse::terraweave
