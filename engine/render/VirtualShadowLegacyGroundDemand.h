// Bounded CPU discovery for the legacy XZ light map. The scene-depth GPU
// feedback describes different receivers and is still used by Luma.
// Request complete PCF footprints (including point-face seams) at a
// stratified subset of real light-map texel centers; never claim coverage.
#pragma once
#include "Lights.h"
#include "VirtualShadowLocalSampling.h"
#include <map>

namespace aiverse::render {
inline constexpr int kLegacyShadowGroundSamplesPerAxis=8;
inline bool legacyLocalShadowGroundRequests(std::span<const PointLight> lights,
        const LocalShadowProjectionSet& set,float originX,float originZ,float extent,int mapSize,
        std::vector<LocalShadowRequest>& out){
    out.clear();
    if(!set.valid()||lights.size()>LightSystem::kMaxLights||
       !std::isfinite(originX)||!std::isfinite(originZ)||!std::isfinite(extent)||
       extent<=0||mapSize<=0||mapSize>4096)return false;
    try{
        std::map<LocalShadowPage,int> demand;
        for(const auto& l:lights){
            if(!l.key||!l.virtualShadowLifetime||!shadowModeWantsMap(l.shadowMode)||
               !localShadowFinite(l.pos)||!std::isfinite(l.radius)||l.radius<=0||
               l.sourceRadius!=0||l.halfLength!=0||!std::isfinite(l.groundY))continue;
            LocalShadowSampleUniforms u{};
            for(auto& face:u.faces)face.params.w=-1;
            unsigned mask=0;bool same=true;
            const auto kind=l.spot()?VirtualShadowLightKind::Spot:VirtualShadowLightKind::Point;
            for(size_t layer=0;layer<set.frame.maps.size();++layer){
                const auto& id=set.frame.maps[layer];
                if(!id.valid()||id.owner!=ShadowSourceOwner::Legacy||id.light!=l.key||
                   id.lifetime!=l.virtualShadowLifetime||id.kind!=kind)continue;
                const auto& p=set.projections[layer];
                const float n=std::clamp(l.radius*.001f,.001f,.05f);
                LocalShadowProjection expected;
                const bool ok=l.spot()?localShadowSpotProjection(id,l.pos,l.dir,l.cosOuter,n,l.radius,expected):
                    localShadowPointProjection(id,l.pos,n,l.radius,expected);
                if(!ok||!localShadowSameProjection(p,expected)){same=false;break;}
                auto& f=u.faces[id.face];
                f.right={p.right.x,p.right.y,p.right.z,0};
                f.up={p.up.x,p.up.y,p.up.z,0};
                f.forward={p.forward.x,p.forward.y,p.forward.z,0};
                f.params={p.nearPlane,p.farPlane,p.halfTangent,float(layer)};
                mask|=1u<<id.face;
            }
            if(!same||mask!=(l.spot()?1u:63u))continue;
            if(std::count_if(lights.begin(),lights.end(),[&](const PointLight& other){return other.key==l.key;})!=1)continue;
            u.position={l.pos.x,l.pos.y,l.pos.z,l.spot()?1.f:2.f};
            const double texel=double(extent)/mapSize;
            auto interval=[&](double center,double origin,int& lo,int& hi){
                const double a=(center-l.radius-origin)/texel-.5;
                const double b=(center+l.radius-origin)/texel-.5;
                if(b<0||a>mapSize-1)return false;
                lo=int(std::ceil(std::clamp(a,0.,double(mapSize-1))));
                hi=int(std::floor(std::clamp(b,0.,double(mapSize-1))));
                return lo<=hi;
            };
            int x0=0,x1=0,y0=0,y1=0;
            if(!interval(l.pos.x,originX,x0,x1)||!interval(l.pos.z,originZ,y0,y1))continue;
            const int nx=std::min(kLegacyShadowGroundSamplesPerAxis,x1-x0+1);
            const int ny=std::min(kLegacyShadowGroundSamplesPerAxis,y1-y0+1);
            const float h=std::max(l.pos.y-(l.groundY>-1e8f?l.groundY:l.pos.y-1.f),.1f);
            const float gy=l.pos.y-h+.05f;
            for(int j=0;j<ny;++j)for(int i=0;i<nx;++i){
                const int ix=x0+((2*i+1)*(x1-x0+1))/(2*nx);
                const int iy=y0+((2*j+1)*(y1-y0+1))/(2*ny);
                const float3 world{float(originX+(ix+.5)*texel),gy,float(originZ+(iy+.5)*texel)};
                const auto delta=world-l.pos;
                const float radial=length(delta);
                const float planar=(delta.x*delta.x+delta.z*delta.z)/(l.radius*l.radius);
                if(!(planar<1.f)||!std::isfinite(radial)||radial<=0)continue;
                if(l.spot()&&(radial>=l.radius||dot(delta*(1.f/radial),l.dir)<=l.cosOuter))continue;
                const int face=l.spot()?0:localShadowPointFace(delta);
                if(face<0)continue;
                float2 uv{};float depth=0;
                if(!localShadowProjectDelta(u.faces[size_t(face)],delta,uv,depth)||
                   uv.x<0||uv.x>1||uv.y<0||uv.y>1)continue;
                const float cx=uv.x*kLocalShadowResolution-.5f,cy=uv.y*kLocalShadowResolution-.5f;
                const int bx=int(std::floor(cx)),by=int(std::floor(cy));
                std::array<LocalShadowPage,16> footprint{};size_t count=0;bool valid=true;
                for(int y=-1;y<=2&&valid;++y)for(int x=-1;x<=2;++x){
                    const int tx=bx+x,ty=by+y;
                    if(!(std::max(0.f,2.f-std::abs(float(tx)-cx))*std::max(0.f,2.f-std::abs(float(ty)-cy))>0))continue;
                    const auto tap=localShadowFilterTap(u,face,tx,ty,radial,depth);
                    if(!tap.valid()){valid=false;break;}
                    const LocalShadowPage p{set.frame.maps[size_t(tap.layer)],tap.layer,
                        tap.x/kVirtualShadowPageTexels,tap.y/kVirtualShadowPageTexels};
                    if(!set.frame.contains(p)){valid=false;break;}
                    if(std::find(footprint.begin(),footprint.begin()+count,p)==footprint.begin()+count)
                        footprint[count++]=p;
                }
                if(!valid)continue;
                const int priority=1+int(255.f*(1.f-planar));
                for(size_t k=0;k<count;++k){
                    auto& rank=demand[footprint[k]];
                    rank=std::min(65535,rank+priority);
                }
            }
        }
        if(demand.size()>kVirtualShadowMaxRequests)return false;
        out.reserve(demand.size());
        for(const auto& [p,priority]:demand)out.push_back({p,priority});
        return true;
    }catch(...){out.clear();return false;}
}
} // namespace aiverse::render
