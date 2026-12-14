#pragma once
#include "Math3D.h"
#include "../gfx/Gfx.h"
#include <algorithm>
#include <cmath>
#include <string>
#include <array>
#include <cstdint>

namespace aiverse::render {
struct PostFrame;
// Cosmetic world-space data. Never authoritative visibility or PHYSIS state.
enum class FogShape { Sphere, Obb };
struct FogRegion {
    FogShape shape=FogShape::Sphere;
    float3 center{};
    float radius=10;
    float3 halfExtents{10,10,10};
    quat orientation{};
    float feather=1; // inward edge fade, world units
};
struct FogStructure {
    float amount=0; // zero preserves uniform density
    float3 scale{20,6,20}; // noise cell dimensions in world units
    float coverage=.65f, softness=.25f;
    float heightBase=0, heightFalloff=0; // world Y, inverse world units; zero disables
    float3 wind{}; // world units/second; presentation only
    float heightVariation=0; // world-unit displacement of the height profile
    float warp=0, edgeErosion=0; // domain distortion, boundary threshold erosion
};
struct FogVolume {
    uint32_t id=0; // nonzero, unique within fog volumes
    FogRegion region;
    float density=.1f; // extinction per world unit
    float3 color{.8f,.85f,.9f}; // linear scattering albedo
    FogStructure structure;
    bool fieldMask=false; // scale density by the FogFieldMask (fog of war 3D); ignored without a mask
};
struct FogReveal {
    uint32_t id=0; // separate namespace from fog volumes
    FogRegion region;
    float strength=1; // 0 unchanged, 1 fully clear
};
struct LocalFogSettings {
    bool enabled=false;
    float maxDistance=1000, ambient=.5f, anisotropy=.3f;
    float selfShadow=0, shadowDistance=30; // optical-depth sun march; opt-in
};
// Optional 2D density field over the ground for volumes with fieldMask (fog of war in 3D, docs/fog-of-war.md).
// field: R8, 0 = never seen, 0.5 = remembered, 1 = in sight; texel (x, z) covers world [origin + (x, z) * cell].
// Density multiplier: unexplored / explored / visible, interpolated along the field. Presentation only.
struct FogFieldMask {
    gfx::TextureHandle field;
    float originX=0, originZ=0, sizeX=0, sizeZ=0;   // world extent of the whole texture
    float unexplored=1, explored=.15f, visible=0;
    // Bank shape (height>0): the multiplier sets the local top of the layer instead of only thinning it, so
    // the layer is `height` tall over never-seen ground and slopes down into a wall at the sight edge.
    // Top = groundY + height * multiplier * (1 +- billow), soft over `softTop` of the height.
    float groundY=0, height=0, softTop=.35f, billow=.5f, billowScale=6;
    // Shroud (shroud=true): instead of a bank, a low layer `height` tall fading upwards, its density the multiplier,
    // plus smoke of `edge` strength on the sight boundary (field ~0.75, `edgeWidth` wide in field units).
    bool shroud=false;
    float edge=0, edgeWidth=.12f;
    // Optional ground height map (R8, linear): the layer follows the relief. Height at a point = groundMin +
    // texel * groundRange; the texture covers world [groundOriginX/Z, + groundSizeX/Z]. Invalid: flat groundY.
    gfx::TextureHandle ground;
    float groundOriginX=0, groundOriginZ=0, groundSizeX=0, groundSizeZ=0, groundMin=0, groundRange=0;
    bool valid()const{return field.valid()&&sizeX>0&&sizeZ>0;}
};
float fogRegionWeight(const FogRegion&,float3 point);
// Validated, bounded runtime ownership. Failed edits leave previous state intact.
class LocalFogScene {
public:
    static constexpr size_t capacity=8;
    bool upsert(FogVolume);
    bool upsert(FogReveal);
    bool removeVolume(uint32_t);
    bool removeReveal(uint32_t);
    void clear(){*this={};}
    const auto& volumes()const{return volumes_;}
    const auto& reveals()const{return reveals_;}
    float densityAt(float3,double seconds=0)const;
private:
    std::array<FogVolume,capacity> volumes_{};
    std::array<FogReveal,capacity> reveals_{};
};
class LocalFog {
public:
    void shutdown(gfx::Device&);
    bool draw(gfx::Device&,const PostFrame&,const LocalFogSettings&,const LocalFogScene&,int quality,
              gfx::TextureHandle source,gfx::TextureHandle depth,gfx::TextureHandle target,
              gfx::TextureHandle scratchDepth,gfx::BufferHandle triangle,double seconds=0,
              const FogFieldMask* mask=nullptr);
    const std::string& lastError()const{return error_;}
private:
    gfx::ShaderHandle shader_;
    gfx::PipelineHandle pipe_;
    bool failed_=false;
    std::string error_;
};
}
