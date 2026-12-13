// Explicit alternative direct-light path for ordinary opaque surfaces.
// All submitted lights fit in the packet, or the view uses the ordinary
// light-map path. Never subtract approximate light from an RGBA8 map.
#pragma once
#include "Lights.h"
#include "VirtualShadowLocalSampling.h"
#include <array>
#include <cstring>

namespace aiverse::render {
inline constexpr size_t kLocalVsmSurfaceLights=8;
// U6 remains owned by dynamic indirect GI or HDR environment. U7 is
// free only on the ordinary, non-VT, non-MACRO, non-auxiliary model route.
inline constexpr int kLocalVsmModelUniformSlot=7;
inline constexpr int kLocalVsmSurfaceAtlasSlot=25,kLocalVsmSurfaceTableSlot=26,kLocalVsmSurfaceSpotSlot=27;
// Reserve the same non-overlapping high slots for both directional modes.
inline constexpr int kCombinedVsmLocalAtlasSlot=29,kCombinedVsmLocalTableSlot=30,kCombinedVsmLocalSpotSlot=31;
inline constexpr int localVsmSurfaceAtlasSlot(bool combined){return combined?kCombinedVsmLocalAtlasSlot:kLocalVsmSurfaceAtlasSlot;}
inline constexpr int localVsmSurfaceTableSlot(bool combined){return combined?kCombinedVsmLocalTableSlot:kLocalVsmSurfaceTableSlot;}
inline constexpr int localVsmSurfaceSpotSlot(bool combined){return combined?kCombinedVsmLocalSpotSlot:kLocalVsmSurfaceSpotSlot;}
inline constexpr bool localVsmSurfaceSlotsFit(int slots,bool combined){return slots>localVsmSurfaceSpotSlot(combined);}
struct alignas(16) LocalVsmSurfaceLight {
    float4 positionRadius{},energyInner{},directionOuter{};
    float4 control{}; // x conventional spot fallback, y explicit Off
    LocalShadowSampleUniforms map{};
};
static_assert(sizeof(LocalVsmSurfaceLight)==480);
struct alignas(16) LocalVsmSurfaceUniforms {
    mat4 spotVP{};
    float4 spotInfo{}; // scale, offset, flip, texel
    float4 info{}; // count, admitted map lights, reserved
    std::array<LocalVsmSurfaceLight,kLocalVsmSurfaceLights> lights{};
};
static_assert(sizeof(LocalVsmSurfaceUniforms)==3936);
struct LocalVsmSurfacePacket {
    LocalVsmSurfaceUniforms uniforms{};
    gfx::TextureHandle atlas{},table{},spot{};
    uint64_t fence=0;
    bool valid()const{
        return fence&&atlas.valid()&&table.valid()&&spot.valid()&&
            uniforms.info.x>=1&&uniforms.info.x<=kLocalVsmSurfaceLights&&uniforms.info.y>=1&&
            uniforms.info.y<=uniforms.info.x;
    }
};
inline bool packLocalVsmSurfaceLights(std::span<const PointLight> lights,
        const LocalShadowRasterBank::Binding& b,const LocalShadowProjectionSet& set,
        uint64_t fence,int spotOrdinal,const mat4& spotVP,int spotSize,bool zeroToOne,bool flipY,
        gfx::TextureHandle spotTexture,LocalVsmSurfacePacket& out){
    out={};
    if(!b.valid()||b.split()||b.frameFence!=fence||b.frame.maps!=set.frame.maps||
       !set.valid()||!spotTexture.valid()||spotSize<1||lights.empty()||
       lights.size()>kLocalVsmSurfaceLights||spotOrdinal < -1||spotOrdinal>=int(lights.size()))return false;
    if(spotOrdinal>=0)for(float v:spotVP.m)if(!std::isfinite(v))return false;
    LocalVsmSurfacePacket p;
    p.fence=fence;p.atlas=b.atlas;p.table=b.table;p.spot=spotTexture;
    p.uniforms.spotVP=spotVP;
    p.uniforms.spotInfo={zeroToOne?1.f:.5f,zeroToOne?0.f:.5f,flipY?1.f:0.f,1.f/spotSize};
    p.uniforms.info.x=float(lights.size());
    for(size_t i=0;i<lights.size();++i){
        const auto& l=lights[i];
        if(!shadowModeValid(l.shadowMode)||!localShadowFinite(l.pos)||!localShadowFinite(l.color)||
           !localShadowFinite(l.dir)||!std::isfinite(l.radius)||l.radius<=.01f||
           !std::isfinite(l.intensity)||l.intensity<0||l.sourceRadius!=0||l.halfLength!=0||
           !std::isfinite(l.cosInner)||!std::isfinite(l.cosOuter)||
           (l.spot()&&(l.cosOuter>=l.cosInner||l.cosInner>1.f||l.cosOuter< -1.f)))return false;
        const auto energy=l.color*l.intensity;
        if(!localShadowFinite(energy)||energy.x<0||energy.y<0||energy.z<0)return false;
        auto& dst=p.uniforms.lights[i];
        dst.positionRadius={l.pos.x,l.pos.y,l.pos.z,l.radius};
        dst.energyInner={energy.x,energy.y,energy.z,l.cosInner};
        dst.directionOuter={l.dir.x,l.dir.y,l.dir.z,l.spot()?l.cosOuter:-2.f};
        dst.control={int(i)==spotOrdinal&&l.shadowMode!=ShadowVisibilityMode::Off?1.f:0.f,
            l.shadowMode==ShadowVisibilityMode::Off?1.f:0.f,0,0};
        if(!l.key||!l.virtualShadowLifetime||!shadowModeWantsMap(l.shadowMode))continue;
        if(std::count_if(lights.begin(),lights.end(),[&](const PointLight& other){return other.key==l.key;})!=1)continue;
        LocalShadowSampleUniforms u;
        if(!localShadowPackSampling(b,set,l.key,l.virtualShadowLifetime,fence,u,ShadowSourceOwner::Legacy))continue;
        bool same=true;
        for(size_t layer=0;layer<set.frame.maps.size();++layer){
            const auto& id=set.frame.maps[layer];
            if(!id.valid()||id.owner!=ShadowSourceOwner::Legacy||id.light!=l.key||id.lifetime!=l.virtualShadowLifetime)continue;
            LocalShadowProjection expected;
            const float nearPlane=std::clamp(l.radius*.001f,.001f,.05f);
            const bool ok=l.spot()?localShadowSpotProjection(id,l.pos,l.dir,l.cosOuter,nearPlane,l.radius,expected):
                localShadowPointProjection(id,l.pos,nearPlane,l.radius,expected);
            same&=ok&&localShadowSameProjection(expected,set.projections[layer]);
        }
        if(same){dst.map=u;p.uniforms.info.y+=1.f;}
    }
    if(!p.valid())return false;
    out=p;return true;
}
} // namespace aiverse::render
