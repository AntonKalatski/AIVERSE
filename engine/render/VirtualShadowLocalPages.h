// Local-light addressing policy for the common virtual shadow atlas.
// A bank has up to 16 projection layers (existing RGBA8 feedback codec).
// One spot map = one layer; one point light can register six cube faces.
// Area is reserved for a future sampling/projection provider.
#pragma once
#include "VirtualShadowDepthAtlas.h"
#include "ShadowVisibilityProvider.h"
#include <array>
#include <cmath>
#include <tuple>

namespace aiverse::render {
enum class VirtualShadowLightKind : uint8_t { Directional,Spot,Point,Area };
struct VirtualShadowMapIdentity {
    uint64_t light=0,lifetime=0,projectionRevision=0;
    VirtualShadowLightKind kind=VirtualShadowLightKind::Spot;
    uint8_t face=0;
    ShadowSourceOwner owner=ShadowSourceOwner::Legacy;
    bool valid()const {
        return light&&lifetime&&projectionRevision&&owner<=ShadowSourceOwner::Luma&&
            ((kind==VirtualShadowLightKind::Spot&&face==0)||
             (kind==VirtualShadowLightKind::Point&&face<6));
    }
    bool operator==(const VirtualShadowMapIdentity&)const=default;
    bool operator<(const VirtualShadowMapIdentity& b)const{
        return std::tie(owner,light,lifetime,projectionRevision,kind,face)<
               std::tie(b.owner,b.light,b.lifetime,b.projectionRevision,b.kind,b.face);
    }
};
inline constexpr int kLocalShadowTiles=128,kLocalShadowLayers=16;
struct LocalShadowPage {
    VirtualShadowMapIdentity map{};
    int layer=-1,x=-1,y=-1;
    bool valid()const{
        return map.valid()&&layer>=0&&layer<kLocalShadowLayers&&
            x>=0&&x<kLocalShadowTiles&&y>=0&&y<kLocalShadowTiles;
    }
    bool operator==(const LocalShadowPage&)const=default;
    bool operator<(const LocalShadowPage& b)const{
        return std::tie(map,layer,y,x)<std::tie(b.map,b.layer,b.y,b.x);
    }
    gfx::VirtualPageKey key()const{return valid()?gfx::VirtualPageKey{0,x,y,layer}:gfx::VirtualPageKey{};}
};
struct LocalShadowFrame {
    std::array<VirtualShadowMapIdentity,kLocalShadowLayers> maps{};
    bool valid()const{
        bool any=false;
        for(size_t i=0;i<maps.size();++i){
            const auto& m=maps[i];
            if(m==VirtualShadowMapIdentity{})continue;
            if(!m.valid())return false;
            any=true;
            // Do not admit two projections/lifetimes for the same light face.
            for(size_t j=0;j<i;++j)
                if(maps[j].owner==m.owner&&maps[j].light==m.light&&
                   (maps[j].face==m.face||maps[j].lifetime!=m.lifetime||
                    maps[j].kind!=m.kind))return false;
        }
        return any;
    }
    bool contains(LocalShadowPage p)const{
        return p.valid()&&maps[size_t(p.layer)]==p.map;
    }
    LocalShadowPage fromKey(gfx::VirtualPageKey k)const{
        if(k.mip!=0||k.layer<0||k.layer>=kLocalShadowLayers)return {};
        LocalShadowPage p{maps[size_t(k.layer)],k.layer,k.x,k.y};
        return contains(p)?p:LocalShadowPage{};
    }
    LocalShadowPage pageAt(int layer,double u,double v)const{
        if(!std::isfinite(u)||!std::isfinite(v)||u<0||u>1||v<0||v>1)return {};
        return fromKey({0,std::min(int(u*kLocalShadowTiles),kLocalShadowTiles-1),
            std::min(int(v*kLocalShadowTiles),kLocalShadowTiles-1),layer});
    }
};
struct LocalShadowRequest{LocalShadowPage page;int priority=0;};
// Normalized projected rectangle, scoped to one exact light projection.
struct LocalShadowBounds{
    VirtualShadowMapIdentity map{};
    double minX=0,minY=0,maxX=0,maxY=0;
    bool valid()const{
        return map.valid()&&std::isfinite(minX)&&std::isfinite(minY)&&
            std::isfinite(maxX)&&std::isfinite(maxY)&&minX<=maxX&&minY<=maxY;
    }
    bool touches(LocalShadowPage p)const{
        return valid()&&p.valid()&&map==p.map&&
            maxX>=double(p.x)/kLocalShadowTiles&&minX<=double(p.x+1)/kLocalShadowTiles&&
            maxY>=double(p.y)/kLocalShadowTiles&&minY<=double(p.y+1)/kLocalShadowTiles;
    }
};
struct LocalShadowPagePolicy{
    using Page=LocalShadowPage;
    using Frame=LocalShadowFrame;
    using Bounds=LocalShadowBounds;
    using Request=LocalShadowRequest;
    static constexpr int tilesX=kLocalShadowTiles,tilesY=kLocalShadowTiles,layers=kLocalShadowLayers;
    static bool preserves(const Frame& old,const Frame& next,Page p){
        return old.contains(p)&&next.contains(p);
    }
    static Bounds rasterBounds(Page p){
        if(!p.valid())return {};
        return {p.map,double(p.x)/tilesX,double(p.y)/tilesY,
            double(p.x+1)/tilesX,double(p.y+1)/tilesY};
    }
};
using LocalShadowPageCache=VirtualShadowPageCache<LocalShadowPagePolicy>;
using LocalShadowDepthAtlas=VirtualShadowDepthAtlas<LocalShadowPagePolicy>;
using LocalShadowJob=VirtualShadowPageJob<LocalShadowPage>;

// Decode against captured map ownership, never just current layer number.
inline LocalShadowRequest localShadowFeedbackRequest(gfx::VirtualPageKey key,int priority,
        const LocalShadowFrame& captured,const LocalShadowFrame& current){
    if(!captured.valid()||!current.valid())return {};
    const auto p=captured.fromKey(key);
    return current.contains(p)?LocalShadowRequest{p,priority}:LocalShadowRequest{};
}
} // namespace aiverse::render
