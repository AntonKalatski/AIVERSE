// Shared stochastic tiling for repeating PBR ground maps (sediment, gravel,
// sand, soil). A repeating map sampled once per point answers with the exact
// tile period: the one-tile-lag autocorrelation of the shaded ground is 1.
// Blending a few rotated/shifted copies whose weights change only every few
// tiles (the legacy TerraWeave 4-tile detile) keeps that period locally
// (measured ~.89). This kernel uses a SUB-tile triangle lattice instead:
// each lattice site picks its own quarter turn and phase, three sites are
// blended with sharpened barycentric weights and the blend is rescaled
// around the map mean so the local contrast stays that of a single sample.
//
// Contract:
// - uv is in tile units: the map repeats every 1.0 (repeat sampler).
// - originSite is the integer lattice coordinate of local uv (0,0). Float
//   world callers pass 0. Callers that keep a large integer patch anchor
//   (TerraWeave: 4-tile patches) pass stochasticTilePatchOrigin(patch), so
//   site identities stay global and exact far from the render origin.
// - Lattice: grid = (1.75u - v, 2v). Sites are .571/.576 tiles apart at
//   60.2 degrees; a 4-tile patch maps to the integer offset (7x-4y, 8y).
// - Gradients are explicit: callers rotate the continuous UV gradients
//   (never derivatives of the per-site coordinates, which jump at edges).
// - Tangent-space normal XY sampled at a site is rotated back with
//   stochasticTileNormalXY; only XY of the blend is scaled by the gain.
// - Deterministic: integer hash of (site, seed); no time, no camera seed.
// Cost: 3 taps per channel (the legacy detile uses 4) plus one coarsest-mip
// read per channel for the mean.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace aiverse::render {

inline uint32_t stochasticTileHash(int32_t x,int32_t y,uint32_t seed) {
    uint32_t v=uint32_t(x)*0x9e3779b9u^uint32_t(y)*0x85ebca6bu^seed*0xc2b2ae35u;
    v^=v>>16u;v*=0x7feb352du;v^=v>>15u;v*=0x846ca68bu;return v^(v>>16u);
}
inline std::array<double,2> stochasticTileTurn(double x,double y,uint32_t turn) {
    switch(turn&3u){
        case 1u:return {-y,x};
        case 2u:return {-x,-y};
        case 3u:return {y,-x};
        default:return {x,y};
    }
}
inline std::array<int32_t,2> stochasticTilePatchOrigin(int32_t patchX,int32_t patchY) {
    return {int32_t(uint32_t(7)*uint32_t(patchX)-uint32_t(4)*uint32_t(patchY)),int32_t(uint32_t(8)*uint32_t(patchY))};
}
// Below 1/32 tile per pixel the blend keeps full single-sample contrast;
// above 1/8 tile per pixel the mip chain already averages, so the gain
// returns to 1 instead of amplifying filtered noise.
inline constexpr double kStochasticTileGainFadeStart=1.0/32.0,kStochasticTileGainFadeEnd=1.0/8.0;

struct StochasticTileChart {
    std::array<std::array<double,2>,3> uv{};   // rotated + shifted sample coordinates
    std::array<uint32_t,3> turn{};             // quarter turns applied to uv and gradients
    std::array<double,3> weight{};             // sum 1
    double gain=1;                             // contrast restoration around the map mean
};
inline StochasticTileChart stochasticTileChart(std::array<int32_t,2> originSite,double u,double v,
                                               double footprint,uint32_t seed) {
    StochasticTileChart c;
    const double gx=1.75*u-v,gy=2.0*v;
    const double cx=std::floor(gx),cy=std::floor(gy);
    double fx=gx-cx,fy=gy-cy;
    const bool upper=fx+fy>1.0;
    const int32_t cornerX=int32_t(cx)+(upper?1:0),cornerY=int32_t(cy)+(upper?1:0);
    const int32_t step=upper?-1:1;
    if(upper){fx=1.0-fx;fy=1.0-fy;}
    std::array<double,3> w{std::max(1.0-fx-fy,0.0),std::max(fx,0.0),std::max(fy,0.0)};
    double sum=0,squares=0;
    for(auto& x:w){x*=x;sum+=x;}
    for(auto& x:w){x/=std::max(sum,1e-6);squares+=x*x;}
    c.weight=w;
    const double g=1.0/std::sqrt(std::max(squares,1.0/3.0));
    double t=std::clamp((footprint-kStochasticTileGainFadeStart)/(kStochasticTileGainFadeEnd-kStochasticTileGainFadeStart),0.0,1.0);
    t=t*t*(3.0-2.0*t);
    c.gain=g+(1.0-g)*t;
    for(int i=0;i<3;++i){
        const int32_t sx=cornerX+(i==1?step:0),sy=cornerY+(i==2?step:0);
        const uint32_t h=stochasticTileHash(int32_t(uint32_t(originSite[0])+uint32_t(sx)),
                                            int32_t(uint32_t(originSite[1])+uint32_t(sy)),seed);
        const uint32_t turn=h>>30u;
        const double su=(double(sx)+0.5*double(sy))/1.75,sv=0.5*double(sy);
        const auto r=stochasticTileTurn(u-su,v-sv,turn);
        c.uv[i]={r[0]+double(h&32767u)/32768.0,r[1]+double((h>>15u)&32767u)/32768.0};
        c.turn[i]=turn;
    }
    return c;
}

} // namespace aiverse::render

// Shader text (string literals, so they concatenate with other literal
// shader blocks). Same arithmetic as the C++ reference above.
#define AIVERSE_STOCHASTIC_TILE_GLSL R"GLSL(
struct AvStochasticChart { vec2 uv[3]; uvec3 turn; vec3 weight; float gain; };
uint avStochasticHash(ivec2 site,uint seed) {
    uint v=uint(site.x)*0x9e3779b9u^uint(site.y)*0x85ebca6bu^seed*0xc2b2ae35u;
    v^=v>>16u;v*=0x7feb352du;v^=v>>15u;v*=0x846ca68bu;return v^(v>>16u);
}
vec2 avStochasticTurn(vec2 p,uint turn) {
    return turn==1u?vec2(-p.y,p.x):(turn==2u?-p:(turn==3u?vec2(p.y,-p.x):p));
}
vec2 avStochasticNormalXY(vec2 xy,uint turn) {return avStochasticTurn(xy,(4u-turn)&3u);}
// "patch" is a reserved word in GLSL ES 3.00 and a keyword in GLSL 4.50
// (WebGL2, Android GLES and the Vulkan translator reject the whole program),
// so the parameter is patchCell; the MSL twin keeps the same text.
ivec2 avStochasticPatchOrigin(ivec2 patchCell) {return ivec2(7*patchCell.x-4*patchCell.y,8*patchCell.y);}
AvStochasticChart avStochasticChart(ivec2 originSite,vec2 uv,float footprint,uint seed) {
    AvStochasticChart c;
    vec2 grid=vec2(1.75*uv.x-uv.y,2.0*uv.y);
    vec2 cell=floor(grid);vec2 f=grid-cell;
    bool upper=f.x+f.y>1.0;
    ivec2 corner=ivec2(cell)+(upper?ivec2(1):ivec2(0));
    int stepSign=upper?-1:1;
    if(upper)f=1.0-f;
    vec3 w=max(vec3(1.0-f.x-f.y,f.x,f.y),vec3(0.0));w*=w;
    w/=max(dot(w,vec3(1.0)),1e-6);
    c.weight=w;
    float g=inversesqrt(max(dot(w,w),1.0/3.0));
    c.gain=mix(g,1.0,smoothstep(0.03125,0.125,footprint));
    for(int i=0;i<3;++i) {
        ivec2 site=corner+(i==1?ivec2(stepSign,0):(i==2?ivec2(0,stepSign):ivec2(0)));
        uint h=avStochasticHash(originSite+site,seed);
        uint turn=h>>30u;
        vec2 siteUv=vec2((float(site.x)+0.5*float(site.y))/1.75,0.5*float(site.y));
        c.uv[i]=avStochasticTurn(uv-siteUv,turn)+vec2(float(h&32767u),float((h>>15u)&32767u))/32768.0;
        c.turn[i]=turn;
    }
    return c;
}
vec4 avStochasticResolve(AvStochasticChart c,vec4 blended,vec4 mean) {return mean+(blended-mean)*c.gain;}
)GLSL"

#define AIVERSE_STOCHASTIC_TILE_MSL R"MSL(
struct AvStochasticChart { float2 uv[3]; uint3 turn; float3 weight; float gain; };
static uint avStochasticHash(int2 site,uint seed) {
    uint v=uint(site.x)*0x9e3779b9u^uint(site.y)*0x85ebca6bu^seed*0xc2b2ae35u;
    v^=v>>16u;v*=0x7feb352du;v^=v>>15u;v*=0x846ca68bu;return v^(v>>16u);
}
static float2 avStochasticTurn(float2 p,uint turn) {
    return turn==1u?float2(-p.y,p.x):(turn==2u?-p:(turn==3u?float2(p.y,-p.x):p));
}
static float2 avStochasticNormalXY(float2 xy,uint turn) {return avStochasticTurn(xy,(4u-turn)&3u);}
static int2 avStochasticPatchOrigin(int2 patchCell) {return int2(7*patchCell.x-4*patchCell.y,8*patchCell.y);}
static AvStochasticChart avStochasticChart(int2 originSite,float2 uv,float footprint,uint seed) {
    AvStochasticChart c;
    float2 grid=float2(1.75*uv.x-uv.y,2.0*uv.y);
    float2 cell=floor(grid);float2 f=grid-cell;
    bool upper=f.x+f.y>1.0;
    int2 corner=int2(cell)+(upper?int2(1):int2(0));
    int stepSign=upper?-1:1;
    if(upper)f=1.0-f;
    float3 w=max(float3(1.0-f.x-f.y,f.x,f.y),float3(0.0));w*=w;
    w/=max(dot(w,float3(1.0)),1e-6);
    c.weight=w;
    float g=rsqrt(max(dot(w,w),1.0/3.0));
    c.gain=mix(g,1.0,smoothstep(0.03125,0.125,footprint));
    for(int i=0;i<3;++i) {
        int2 site=corner+(i==1?int2(stepSign,0):(i==2?int2(0,stepSign):int2(0)));
        uint h=avStochasticHash(originSite+site,seed);
        uint turn=h>>30u;
        float2 siteUv=float2((float(site.x)+0.5*float(site.y))/1.75,0.5*float(site.y));
        c.uv[i]=avStochasticTurn(uv-siteUv,turn)+float2(float(h&32767u),float((h>>15u)&32767u))/32768.0;
        c.turn[i]=turn;
    }
    return c;
}
static float4 avStochasticResolve(AvStochasticChart c,float4 blended,float4 mean) {return mean+(blended-mean)*c.gain;}
)MSL"
