// Terrain shader (GameTerrainRender): the lit shader of Shaders.h (sun + soft shadows AIVERSE_*_SHADOW +
// point lights / clouds AIVERSE_*_LIGHTS + fog + ACES) with terrain-only inputs. Three quality tiers,
// selected by prepending "#define TERRAIN_TIER n" (GLSL after the backend's #version line, MSL
// before the includes):
//   0 Low     vertex colours only - exactly the classic look (weak Mali / Adreno / PowerVR)
//   1 Medium  + splat textures (4 layers, per-cell weights) and a cliff texture on walls / slopes
//   2 High    + normal maps per layer and triplanar cliffs
//
// Vertex: pos, nrm, col (UByte4N), morph (Float2: x = height on the next coarser LOD; CDLOD morph).
//   col.a == 1: static colour. col.a = m/255 with m in 1..15: the colour is the average of the cells
//   around the vertex's grid corner selected by the bit mask m (bit i: cell (X-1 + (i&1), Y-1 + (i>>1)));
//   the vertex shader adds the dynamic tint of those cells (resource fields, creep) read from
//   tex3 - so geometry never changes during a match.
//
//   U0 (per chunk): vec4 lod (x morph start, y morph end (camera distance), z map w, w map h)
//                   vec4 mode (x specular, y splat on, z normal maps on, w vision fog on)
//                   vec4 scale (world units per repeat of layers 0..3)
//                   vec4 cliff (x cliff scale, y splat strength, z slope start, w slope end (1 - n.y))
//                   vec4 fog (x alpha explored, y alpha unexplored); vec4 tint[4] (layer tints, w: has normal map)
//                   vec4 cliffTint (rgb, w: has normal map)
//   U1 / U2 / tex0 / tex1: as the lit shader (Renderer3D::bindLitFrame)
//                   vec4 cover (x on, y snow lift, z ice top height, w snow slope limit), vec4 coverColor (rgb, a specular),
//                   vec4 iceColor (rgb, a specular): season cover (terrain.cover, docs/game-format.md § Season cover)
//                   vec4 coverLevel (x snow level, y ice level, z snow range, w ice range; range 0 = amount mode)
//                   vec4 coverBand (xy snow smoothstep band, zw ice band; threshold mode: byte 1..127 = threshold)
//   tex2 cell colour (RGBA8, W x H, vertex stage)   tex3 dynamic (r field mix, g ore 0/0.5/1, b creep, a season cover:
//                   bits 0..6 amount 0..127, bit 7 the cell is water (ice) else land (snow); vertex stage)
//   tex4 splat weights (RGBA8 per cell, linear)     tex5..8 layer albedo   tex9..12 layer normals
//   tex13 cliff albedo  tex14 cliff normal          tex15 vision (R8 per cell: 0 unexplored, .5 explored, 1 visible)
//   tex18 height field of the drawn surface (16-bit, traced terrain shadows; Renderer3D::bindTrace)
//   U3 + tex19 / tex20: baked terrain lightmap + shadow mask (Renderer3D::bindBakedTerrain, BakedShaders.h; agent-lightbake)
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "../../render/WebShaderSource.h"
#include "../../render/Shaders.h"
#include "../../render/BakedShaders.h"
#include "../../render/TerrainPbrShaders.h"
#include "../../render/GiDynamicShaders.h"
#include "../../render/StochasticTileSampling.h"
#include "../FogStyle.h"

namespace aiverse::game::shaders {

#define AIVERSE_TERRAIN_GLSL_U0 \
    "layout(std140) uniform U0 { vec4 t_lod; vec4 t_mode; vec4 t_scale; vec4 t_cliff; vec4 t_fog; vec4 t_tint[4]; vec4 t_cliffTint; vec4 t_fogColor; vec4 t_fogGrid; vec4 t_detail; vec4 t_rock; vec4 t_blend; vec4 t_pbr; vec4 t_cover; vec4 t_coverColor; vec4 t_iceColor; vec4 t_coverLevel; vec4 t_coverBand; vec4 t_fs[7]; };\n"

AIVERSE_WEB_SHADER_SOURCE(kTerrainVS,
    AIVERSE_TERRAIN_GLSL_U0 AIVERSE_GLSL_FRAME
    R"(
uniform highp sampler2D tex2;
uniform highp sampler2D tex3;
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec3 a_nrm;
layout(location = 2) in vec4 a_col;
layout(location = 3) in vec2 a_morph;
out vec3 v_nrm;
out vec3 v_wpos;
out vec3 v_col;
out vec3 v_dyn;
out vec4 v_cover;
void main() {
    vec3 p = a_pos;
    float dist = length(u_camPos.xyz - p);
    float k = clamp((dist - t_lod.x) / max(t_lod.y - t_lod.x, 0.001), 0.0, 1.0);
    p.y = mix(p.y, a_morph.x, k);
    vec3 dyn = vec3(0.0);
    int mask = int(a_col.a * 255.0 + 0.5);
    if (mask > 0 && mask < 16) {
        ivec2 X = ivec2(floor(a_pos.xz + 0.5));
        ivec2 hi = ivec2(t_lod.zw) - 1;
        float n = 0.0;
        for (int i = 0; i < 4; ++i) {
            if ((mask & (1 << i)) == 0) continue;
            ivec2 cell = clamp(X + ivec2(i & 1, i >> 1) - 1, ivec2(0), hi);
            vec4 d = texelFetch(tex3, cell, 0);
            vec3 cc = texelFetch(tex2, cell, 0).rgb;
            vec3 cp = cc;
            if (d.r > 0.0) {
                vec3 ore = d.g < 0.25 ? vec3(0.86, 0.62, 0.20) : d.g < 0.75 ? vec3(0.30, 0.78, 0.86) : vec3(0.80, 0.36, 0.76);
                cp = cp * (1.0 - d.r) + ore * d.r;
            }
            if (d.b > 0.5) cp = cp * 0.45 + vec3(0.36, 0.16, 0.34) * 0.55;
            dyn += cp - cc;
            n += 1.0;
        }
        dyn /= max(n, 1.0);
    }
    // Season cover (tex3.a): bilinear over the four cell centres around the vertex. Land cells lift
    // the surface by their snow depth, water cells raise it to the ice top (a flat frozen surface).
    vec4 cover = vec4(0.0, 0.0, -1.0, 0.0);   // x snow depth 0..1, y ice 0..1, z snow margin (threshold mode)
    vec3 nrm = a_nrm;
    if (t_cover.x > 0.5) {
        vec2 q = a_pos.xz - 0.5;
        ivec2 c0 = ivec2(floor(q));
        vec2 fr = q - vec2(c0);
        ivec2 hi = ivec2(t_lod.zw) - 1;
        cover.z = 0.0;
        for (int i = 0; i < 4; ++i) {
            ivec2 o = ivec2(i & 1, i >> 1);
            int b = int(texelFetch(tex3, clamp(c0 + o, ivec2(0), hi), 0).a * 255.0 + 0.5);
            float wt = (o.x == 1 ? fr.x : 1.0 - fr.x) * (o.y == 1 ? fr.y : 1.0 - fr.y);
            int a = b & 127;
            float v = float(a) / 127.0, m = -1.0;
            if (b >= 128) {
                if (t_coverLevel.w > 0.0) v = a == 0 ? 0.0 : smoothstep(t_coverBand.z, t_coverBand.w, t_coverLevel.y - float(a - 1) / 126.0 * t_coverLevel.w);
                cover.y += wt * v;
            } else {
                if (t_coverLevel.z > 0.0) {
                    m = a == 0 ? -1.0 : t_coverLevel.x - float(a - 1) / 126.0 * t_coverLevel.z;
                    v = a == 0 ? 0.0 : smoothstep(t_coverBand.x, t_coverBand.y, m);
                }
                cover.x += wt * v;
            }
            cover.z += wt * m;
        }
        p.y += t_cover.y * cover.x;
        float ice = clamp(cover.y, 0.0, 1.0);   // world.js footing: mix(ground, iceTop, ice)
        if (p.y < t_cover.z) p.y = mix(p.y, t_cover.z, ice);
        nrm = normalize(mix(nrm, vec3(0.0, 1.0, 0.0), ice));
    }
    v_cover = cover;
    v_wpos = p;
    v_nrm = nrm;
    v_col = a_col.rgb;
    v_dyn = dyn;
    gl_Position = u_viewProj * vec4(p, 1.0);
}
)");

AIVERSE_WEB_SHADER_SOURCE(kTerrainFS,
    // Fallback for callers that omit the define: GLSL ES treats an undefined
    // identifier in #if as an error ("unexpected token after conditional expression").
    "#ifndef TERRAIN_GL_NORMAL_ATLAS\n#define TERRAIN_GL_NORMAL_ATLAS 0\n#endif\n"
    AIVERSE_TERRAIN_GLSL_U0 AIVERSE_GLSL_FRAME AIVERSE_GLSL_SHADOW AIVERSE_GLSL_LIGHTS AIVERSE_GLSL_TRACE_AT("tex18")
    AIVERSE_GLSL_BAKED_TERRAIN("U3", "tex19", "tex20")
    // The built-in terrain owns tex13 (cliff albedo). Remap the shared L1
    // GI sampler to tex21 only for this explicit Metal/Vulkan permutation.
    "#if defined(DYNAMIC_GI_TERRAIN_COMPACT)\n"
    AIVERSE_GLSL_DYNAMIC_GI_AT("tex8")
    "#else\n"
    AIVERSE_GLSL_DYNAMIC_GI_AT("tex21")
    "#endif\n"
    AIVERSE_GLSL_TERRAIN_PBR
    AIVERSE_STOCHASTIC_TILE_GLSL
    AIVERSE_FOG_STYLE_GLSL
    R"(
uniform sampler2D tex4;
uniform sampler2D tex5;
uniform sampler2D tex6;
uniform sampler2D tex7;
#if !defined(DYNAMIC_GI_TERRAIN_COMPACT)
uniform sampler2D tex8; // compact GI helper already declares tex8
#endif
uniform sampler2D tex9;
uniform sampler2D tex10;
uniform sampler2D tex11;
uniform sampler2D tex12;
uniform sampler2D tex13;
uniform sampler2D tex14;
uniform mediump sampler2D tex15;
#if TERRAIN_DETAIL
uniform sampler2D tex16;   // detail normals: rg = n.xz, b = cavity, a = macro variation
uniform sampler2D tex17;   // detail splat weights
#endif

#if TERRAIN_TIER >= 1
// World-space volume noise avoids stretched texels on cliffs and needs no asset downloads.
float groundHash(vec3 p) {
    p = fract(p * 0.1031);
    p += dot(p, p.yzx + 33.33);
    return fract((p.x + p.y) * p.z);
}
float groundNoise(vec3 p) {
    vec3 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(groundHash(i), groundHash(i + vec3(1,0,0)), f.x),
                   mix(groundHash(i + vec3(0,1,0)), groundHash(i + vec3(1,1,0)), f.x), f.y),
               mix(mix(groundHash(i + vec3(0,0,1)), groundHash(i + vec3(1,0,1)), f.x),
                   mix(groundHash(i + vec3(0,1,1)), groundHash(i + vec3(1,1,1)), f.x), f.y), f.z);
}
float groundBand(vec3 p, float scale) {
    vec3 q = p * scale;
    float footprint = max(length(dFdx(q)), length(dFdy(q)));
    // Fade subpixel frequencies instead of sharpening them into sparkling noise at a distance.
    return (groundNoise(q) - 0.5) * (1.0 - smoothstep(0.35, 1.0, footprint));
}
#endif

in vec3 v_nrm;
in vec3 v_wpos;
in vec3 v_col;
in vec3 v_dyn;
in vec4 v_cover;
out vec4 o_color;

#if TERRAIN_TIER >= 2
vec3 unpackN(vec4 t) { return t.xyz * 2.0 - 1.0; }
// normal map on a surface whose texture is projected on the xz plane (Gram-Schmidt tangent frame)
vec3 planarNormal(vec3 n, vec3 tn) {
    vec3 T = normalize(vec3(1.0, 0.0, 0.0) - n * n.x);
    vec3 B = cross(T, n);
    return normalize(T * tn.x - B * tn.y + n * tn.z);
}
#if TERRAIN_GL_NORMAL_ATLAS
// Atlas uses four repeatable padded 2D tiles. t_blend.w contains the
// content-tile UV scale. Explicit gradients avoid derivatives of fract()
// at wrap seams (which otherwise select a wrong high mip).
vec4 terrainLayerSample(int layer, vec2 uv) {
    float tileScale=t_blend.w;
    float inset=(0.5-tileScale)*0.5;
    vec2 quadrant=vec2(float(layer % 2),float(layer / 2))*0.5;
    vec2 atlasUv=quadrant+vec2(inset)+fract(uv)*tileScale;
    return textureGrad(tex9,atlasUv,
        dFdx(uv)*tileScale,dFdy(uv)*tileScale);
}
vec3 terrainLayerNormal(int layer, vec2 uv) { return unpackN(terrainLayerSample(layer,uv)); }
#endif
#endif

#if TERRAIN_TIER >= 1
// Splat layer reads. Layers flagged "stochastic" (bit i of t_pbr.z, High tier
// only) use the shared sub-tile lattice (StochasticTileSampling.h): no
// tile-period response. Same chart (uv, seed = layer) for albedo and normal.
bool terrainLayerStochastic(int layer) {
#if TERRAIN_TIER >= 2
    return ((int(t_pbr.z+0.5)>>layer)&1)!=0;
#else
    return false;
#endif
}
vec4 terrainSplatAlbedo(sampler2D t,int layer,vec2 uv,vec2 dx,vec2 dy) {
#if TERRAIN_TIER >= 2
    if(terrainLayerStochastic(layer)) {
        AvStochasticChart c=avStochasticChart(ivec2(0),uv,max(length(dx),length(dy)),uint(layer));
        vec4 v=vec4(0.0);
        for(int i=0;i<3;++i)v+=c.weight[i]*textureGrad(t,c.uv[i],avStochasticTurn(dx,c.turn[i]),avStochasticTurn(dy,c.turn[i]));
        return clamp(avStochasticResolve(c,v,textureLod(t,vec2(0.5),32.0)),0.0,1.0);
    }
#endif
    return texture(t,uv);
}
#endif
#if TERRAIN_TIER >= 2
#if TERRAIN_GL_NORMAL_ATLAS
vec4 terrainLayerSampleGrad(int layer,vec2 uv,vec2 dx,vec2 dy) {
    float tileScale=t_blend.w;
    float inset=(0.5-tileScale)*0.5;
    vec2 quadrant=vec2(float(layer % 2),float(layer / 2))*0.5;
    return textureGrad(tex9,quadrant+vec2(inset)+fract(uv)*tileScale,dx*tileScale,dy*tileScale);
}
#endif
// xyz: unpacked tangent normal, w: roughness (packed PBR).
vec4 terrainSplatNormal(sampler2D t,int layer,vec2 uv,vec2 dx,vec2 dy) {
    if(terrainLayerStochastic(layer)) {
        AvStochasticChart c=avStochasticChart(ivec2(0),uv,max(length(dx),length(dy)),uint(layer));
        vec4 v=vec4(0.0);
        for(int i=0;i<3;++i) {
            vec2 sdx=avStochasticTurn(dx,c.turn[i]),sdy=avStochasticTurn(dy,c.turn[i]);
#if TERRAIN_GL_NORMAL_ATLAS
            vec4 r=terrainLayerSampleGrad(layer,c.uv[i],sdx,sdy);
#else
            vec4 r=textureGrad(t,c.uv[i],sdx,sdy);
#endif
            vec3 tn=unpackN(r);tn.xy=avStochasticNormalXY(tn.xy,c.turn[i]);
            v+=c.weight[i]*vec4(tn,r.a);
        }
        v.xy*=c.gain;
        return v;
    }
#if TERRAIN_GL_NORMAL_ATLAS
    vec4 r=terrainLayerSample(layer,uv);
#else
    vec4 r=texture(t,uv);
#endif
    return vec4(unpackN(r),r.a);
}
#endif

void main() {
    vec3 n = normalize(v_nrm);
    vec3 albedoS = v_col;
    vec3 geoN = n;
    float pbrAO=1.0, pbrRough=t_pbr.y;                                        // surface normal for slope tests
#if TERRAIN_DETAIL
    // per-pixel normal of the detail surface (cheap: one fetch, every tier)
    // outside the map (apron, border walls) the clamped edge texels would stretch into streaks: fade to
    // the geometric normal and to a heavily blurred (high mip) edge material within a few cells
    vec2 outD = max(max(-v_wpos.xz, v_wpos.xz - t_lod.zw), vec2(0.0));
    float outF = clamp(max(outD.x, outD.y) * 0.5, 0.0, 1.0);
    float outB = outF * 7.0;
    vec4 dn = texture(tex16, v_wpos.xz * t_detail.xy + t_detail.zw, outB);
    vec2 nxz = dn.rg * 2.0 - 1.0;
    vec3 dN = normalize(vec3(nxz.x, sqrt(max(1.0 - dot(nxz, nxz), 0.0)), nxz.y));
    bool wall = n.y < 0.3 && min(min(v_wpos.x, v_wpos.z), min(t_lod.z - v_wpos.x, t_lod.w - v_wpos.z)) < 0.02;
    if (!wall) n = normalize(mix(dN, n, outF));   // the border walls keep their geometric normal
    dn.b = mix(dn.b, 0.5, outF);
    geoN = n;
    float macroV = (dn.a - 0.5) * t_blend.y;
    float cavity = mix(1.0, 0.55 + 0.9 * dn.b, t_blend.z);
    // automatic rock on steep slopes (vertex-colour tiers and games without a cliff texture)
    float rockW = smoothstep(t_cliff.z, t_cliff.w, 1.0 - n.y) * t_rock.w;
    albedoS = mix(albedoS, t_rock.rgb * (0.85 + 0.3 * dn.a), rockW);
    albedoS *= (1.0 + macroV) * cavity;
#endif
)" R"(
#if TERRAIN_TIER >= 1
    if (t_mode.y > 0.5) {
#if TERRAIN_DETAIL
        vec4 w = texture(tex17, v_wpos.xz * t_detail.xy + t_detail.zw, outB);
#else
        vec4 w = texture(tex4, v_wpos.xz / t_lod.zw);
#endif
        w /= max(w.r + w.g + w.b + w.a, 0.0001);
)" R"(        vec2 p = v_wpos.xz;
        vec2 pdx = dFdx(p), pdy = dFdy(p);   // continuous gradients for stochastic layers
        vec3 s = vec3(0.0);
#if TERRAIN_DETAIL
        // height-based blending: each layer's brightness acts as its height, the transition band keeps
        // the higher material (pebbles over sand) instead of a linear cross-fade
        vec3 c0 = terrainSplatAlbedo(tex5,0,p / t_scale.x,pdx / t_scale.x,pdy / t_scale.x).rgb * t_tint[0].rgb, c1 = terrainSplatAlbedo(tex6,1,p / t_scale.y,pdx / t_scale.y,pdy / t_scale.y).rgb * t_tint[1].rgb;
        vec3 c2 = terrainSplatAlbedo(tex7,2,p / t_scale.z,pdx / t_scale.z,pdy / t_scale.z).rgb * t_tint[2].rgb, c3 = terrainSplatAlbedo(tex8,3,p / t_scale.w,pdx / t_scale.w,pdy / t_scale.w).rgb * t_tint[3].rgb;
#if TERRAIN_TIER >= 2
        // second, rotated sample at 1/3.7 scale against visible tiling
        mat2 rot = mat2(0.8, 0.6, -0.6, 0.8);
        vec2 q = rot * p / 3.7;
        c0 = mix(c0, texture(tex5, q / t_scale.x).rgb * t_tint[0].rgb, terrainLayerStochastic(0) ? 0.0 : 0.35);
        c1 = mix(c1, texture(tex6, q / t_scale.y).rgb * t_tint[1].rgb, terrainLayerStochastic(1) ? 0.0 : 0.35);
        c2 = mix(c2, texture(tex7, q / t_scale.z).rgb * t_tint[2].rgb, terrainLayerStochastic(2) ? 0.0 : 0.35);
        c3 = mix(c3, texture(tex8, q / t_scale.w).rgb * t_tint[3].rgb, terrainLayerStochastic(3) ? 0.0 : 0.35);
#endif
        vec4 hb = w + t_blend.x * (vec4(dot(c0, vec3(0.33)), dot(c1, vec3(0.33)), dot(c2, vec3(0.33)), dot(c3, vec3(0.33))) - 0.5);
        float hm = max(max(hb.r, hb.g), max(hb.b, hb.a)) - 0.25 * (1.0 - 0.5 * t_blend.x);
        vec4 bw = max(hb - hm, vec4(0.0)) * step(vec4(0.002), w);
        bw /= max(bw.r + bw.g + bw.b + bw.a, 0.0001);
        w = mix(w, bw, t_blend.x);
        s = w.r * c0 + w.g * c1 + w.b * c2 + w.a * c3;
#else
        if (w.r > 0.002) s += w.r * terrainSplatAlbedo(tex5,0,p / t_scale.x,pdx / t_scale.x,pdy / t_scale.x).rgb * t_tint[0].rgb;
        if (w.g > 0.002) s += w.g * terrainSplatAlbedo(tex6,1,p / t_scale.y,pdx / t_scale.y,pdy / t_scale.y).rgb * t_tint[1].rgb;
        if (w.b > 0.002) s += w.b * terrainSplatAlbedo(tex7,2,p / t_scale.z,pdx / t_scale.z,pdy / t_scale.z).rgb * t_tint[2].rgb;
        if (w.a > 0.002) s += w.a * terrainSplatAlbedo(tex8,3,p / t_scale.w,pdx / t_scale.w,pdy / t_scale.w).rgb * t_tint[3].rgb;
#endif
#if TERRAIN_TIER >= 2
        if (t_mode.z > 0.5) {
            vec3 tn = vec3(0.0, 0.0, 0.001);
            if (w.r > 0.002) tn += w.r * mix(vec3(0.0, 0.0, 1.0), terrainSplatNormal(tex9,0,p / t_scale.x,pdx / t_scale.x,pdy / t_scale.x).xyz, t_tint[0].w);
            if (w.g > 0.002) tn += w.g * mix(vec3(0.0, 0.0, 1.0), terrainSplatNormal(tex10,1,p / t_scale.y,pdx / t_scale.y,pdy / t_scale.y).xyz, t_tint[1].w);
            if (w.b > 0.002) tn += w.b * mix(vec3(0.0, 0.0, 1.0), terrainSplatNormal(tex11,2,p / t_scale.z,pdx / t_scale.z,pdy / t_scale.z).xyz, t_tint[2].w);
            if (w.a > 0.002) tn += w.a * mix(vec3(0.0, 0.0, 1.0), terrainSplatNormal(tex12,3,p / t_scale.w,pdx / t_scale.w,pdy / t_scale.w).xyz, t_tint[3].w);
            n = planarNormal(n, normalize(tn));
        }
#endif

#if TERRAIN_TIER >= 2
        if(t_pbr.x>0.5 && t_pbr.w>0.5) {
            pbrAO=dot(w,vec4(terrainSplatAlbedo(tex5,0,p / t_scale.x,pdx / t_scale.x,pdy / t_scale.x).a,terrainSplatAlbedo(tex6,1,p / t_scale.y,pdx / t_scale.y,pdy / t_scale.y).a,terrainSplatAlbedo(tex7,2,p / t_scale.z,pdx / t_scale.z,pdy / t_scale.z).a,terrainSplatAlbedo(tex8,3,p / t_scale.w,pdx / t_scale.w,pdy / t_scale.w).a));
            vec4 roughs=vec4(terrainSplatNormal(tex9,0,p / t_scale.x,pdx / t_scale.x,pdy / t_scale.x).w,terrainSplatNormal(tex10,1,p / t_scale.y,pdx / t_scale.y,pdy / t_scale.y).w,terrainSplatNormal(tex11,2,p / t_scale.z,pdx / t_scale.z,pdy / t_scale.z).w,terrainSplatNormal(tex12,3,p / t_scale.w,pdx / t_scale.w,pdy / t_scale.w).w);
            pbrRough=dot(w,mix(vec4(t_pbr.y),roughs,vec4(t_tint[0].w,t_tint[1].w,t_tint[2].w,t_tint[3].w)));
        }
#endif
        float slope = 1.0 - abs(geoN.y);
        float cw = smoothstep(t_cliff.z, t_cliff.w, slope);
        if (cw > 0.002) {
            vec3 an = abs(geoN);
            vec3 q = v_wpos / t_cliff.x;
#if TERRAIN_TIER >= 2
            // triplanar: three projections blended by the normal
            vec3 bw = pow(an, vec3(4.0));
            bw /= bw.x + bw.y + bw.z;
            vec3 c = texture(tex13, q.zy).rgb * bw.x + texture(tex13, q.xz).rgb * bw.y + texture(tex13, q.xy).rgb * bw.z;
            if (t_cliffTint.w > 0.5) { // UDN-blended triplanar normal
                vec3 nn = geoN;
                vec3 tx = unpackN(texture(tex14, q.zy)), ty = unpackN(texture(tex14, q.xz)), tz = unpackN(texture(tex14, q.xy));
                vec3 wn = normalize(vec3(0.0, tx.y, tx.x) * bw.x + vec3(ty.x, 0.0, ty.y) * bw.y + vec3(tz.x, tz.y, 0.0) * bw.z + nn);
                n = normalize(mix(n, wn, cw));
            }
#else
            // one projection along the dominant axis
            vec2 uv = an.x > an.z ? (an.y > an.x ? q.xz : q.zy) : (an.y > an.z ? q.xz : q.xy);
            vec3 c = texture(tex13, uv).rgb;
#endif
#if TERRAIN_TIER >= 2
            if(t_pbr.x>0.5 && t_pbr.w>0.5) {
                float ca=texture(tex13,q.zy).a*bw.x+texture(tex13,q.xz).a*bw.y+texture(tex13,q.xy).a*bw.z;
                float cr=t_cliffTint.w>0.5 ? texture(tex14,q.zy).a*bw.x+texture(tex14,q.xz).a*bw.y+texture(tex14,q.xy).a*bw.z : t_pbr.y;
                pbrAO=mix(pbrAO,ca,cw);pbrRough=mix(pbrRough,cr,cw);
            }
#endif
            s = mix(s, c * t_cliffTint.rgb, cw);
        }
#if TERRAIN_DETAIL
        s *= (1.0 + macroV) * cavity;
#endif
        albedoS = mix(albedoS, s, t_cliff.y);
    }
#endif
#if TERRAIN_TIER >= 1
    if (t_mode.y < 0.5) {
        // Retain the game's palette, adding soil grain only when no authored splat layers exist.
        float broad = groundBand(v_wpos, 0.7);
        float grain = groundBand(v_wpos + vec3(17.0, 3.0, 29.0), 4.0);
        float detail = broad * 0.12 + grain * 0.18;
#if TERRAIN_TIER >= 2
        detail += groundBand(v_wpos + vec3(7.0, 19.0, 11.0), 12.0) * 0.10;
        // Surface-gradient bump: follows arbitrary slopes without a projected tangent seam.
        vec3 dpdx = dFdx(v_wpos), dpdy = dFdy(v_wpos);
        vec3 rx = cross(dpdy, n), ry = cross(n, dpdx);
        float det = dot(dpdx, rx);
        vec3 grad = (dFdx(grain) * rx + dFdy(grain) * ry) * sign(det) / max(abs(det), 1e-6);
        grad *= 0.016;
        grad /= max(1.0, length(grad) / 0.10);
        n = normalize(n - grad);
#endif
        albedoS *= 1.0 + detail;
    }
#endif
    float specK = t_mode.x;
    if (t_cover.x > 0.5) { // season cover: snow over land, ice over water (terrain.cover)
        float edge = 0.0;
#if TERRAIN_TIER >= 1
        edge = groundBand(v_wpos, 1.3) * 0.35 + groundBand(v_wpos + vec3(5.0, 0.0, 9.0), 5.0) * 0.15;
#endif
        // threshold mode: the colour follows the deposition margin with ragged static edges (JS forest.js coat),
        // amount mode: the amount itself
        float m = v_cover.z + edge * 0.6;
        float snowW = t_coverLevel.z > 0.0
            ? smoothstep(0.0, 0.12, t_coverLevel.x) * (0.18 * smoothstep(-0.17, 0.03, m) + 0.82 * smoothstep(-0.055, 0.065, m))
            : smoothstep(0.04, 0.42, v_cover.x + edge * min(v_cover.x * 4.0, 1.0));
        snowW *= 1.0 - smoothstep(t_cover.w, t_cover.w + 0.2, 1.0 - geoN.y);
        float iceW = smoothstep(0.05, 0.45, v_cover.y);
        albedoS = mix(albedoS, t_coverColor.rgb * (1.0 + edge * 0.12), snowW);
        n = normalize(mix(n, geoN, snowW * 0.6));
        albedoS = mix(albedoS, t_iceColor.rgb * (1.0 + edge * 0.2), iceW);
        n = normalize(mix(n, vec3(0.0, 1.0, 0.0), iceW));
        specK = mix(mix(specK, t_coverColor.a, snowW), t_iceColor.a, iceW);
    }
    vec3 alb = albedoS + v_dyn;
    vec3 base = alb * alb;                                // ~sRGB -> linear
    vec3 L = normalize(u_sunDir.xyz);
    vec3 V = normalize(u_camPos.xyz - v_wpos);
    float ndl = max(dot(n, L), 0.0);
#if defined(DYNAMIC_GI_TERRAIN_COMPACT)
    // Low-end mobile: no high-slot traced height texture. Preserve the
    // standard sun shadow and clouds, never sample unbound tex18.
    float sh = ndl > 0.0 ? shadowAt(v_wpos, n) : 1.0;
#else
    float sh = ndl > 0.0 ? min(shadowAt(v_wpos, n), terrainShadow(v_wpos)) : 1.0;
#endif
    sh *= cloudShade(v_wpos);
    vec3 sun = rtsDecodeScene(u_sunColor.rgb) * u_sunDir.w;
    vec3 sky = rtsDecodeScene(u_skyColor.rgb), ground = rtsDecodeScene(u_groundColor.rgb);
    vec3 amb = mix(ground, sky, n.y * 0.5 + 0.5);
#if !defined(DYNAMIC_GI_TERRAIN_COMPACT)
    { vec3 bl; if (bakedTerrain(v_wpos, sun * ndl, sh, bl)) amb = bl; }   // baked lightmap (agent-lightbake)
#endif
    vec3 H = normalize(L + V);
    float spec = pow(max(dot(n, H), 0.0), 40.0) * specK;
    float rim = pow(1.0 - max(dot(n, V), 0.0), 3.0) * 0.25;
    vec3 col = base * (amb + sun * ndl * sh) + sun * spec * sh + amb * rim * base;
    if(t_pbr.x>0.5) {
        col=terrainDielectricPbr(base,n,L,V,sun,amb,sh,pbrRough,pbrAO);
        col+=base*0.96*dynamicLight(v_wpos,n,V,0.0);
    } else col += base * dynamicLight(v_wpos, n, V, t_mode.x);
#if defined(DYNAMIC_GI_TERRAIN)
    col += base * dynamicGiAt(v_wpos,n);
#endif
    float dist = length(u_camPos.xyz - v_wpos);
    col = mix(col, rtsDecodeScene(u_fog.rgb), 1.0 - exp(-dist * u_fog.w));
    col = rtsToneScene(col, u_skyColor.w > 0.5); // ACES fit
    vec3 outc = rtsEncodeScene(col);
    if (t_mode.w > 0.5) { // fog of war of heightfield maps (the flat fog sheet would cut the relief)
        vec2 uv = v_wpos.xz / t_lod.zw;
        {   // past the map edge too: ground out there is never explored (docs/fog-of-war.md "Past the map edge")
            bool hard = t_fogColor.w > 0.5;                                   // hard cells (GameFog style)
            if (hard) uv = (floor(v_wpos.xz) + 0.5) / t_lod.zw;
            float v = hard ? texture(tex15, uv).r : aiverseFogSample(tex15, uv);  // 0 unexplored, 0.5 explored, 1 visible (faded + blurred by GameFog)
            vec2 oo = max(max(-uv, uv - vec2(1.0)), vec2(0.0)) * t_lod.zw;
            float outside = max(oo.x, oo.y);
            v *= hard ? step(outside, 0.0) : 1.0 - smoothstep(0.0, 1.5, outside);
            outc = aiverseFogGrade(outc, v, t_fs[0], t_fs[1], t_fs[2], t_fs[3], t_fs[4], t_fs[5], t_fs[6]);   // FogStyle.h
            vec4 fcv = aiverseFogCover(v, v_wpos.xz, gl_FragCoord.xy, true, t_fs[0], t_fs[1], t_fs[2], t_fs[3], t_fs[4], t_fs[5], t_fs[6]);
            float a = fcv.a;
            vec3 fc = fcv.rgb;
            if (t_fogGrid.a > 0.0 && outside <= 0.0 && (t_fog.z > 0.5 || a > 0.01)) {
                vec2 fw = fract(v_wpos.xz);
                float g = t_fogGrid.a * (1.0 - smoothstep(0.015, 0.05, min(min(fw.x, 1.0 - fw.x), min(fw.y, 1.0 - fw.y))));
                fc = mix(fc, t_fogGrid.rgb, g / max(a + g, 0.001)); a = max(a, g);
            }
            outc = mix(outc, AIVERSE_HDR != 0 ? rtsSrgbDecode(fc) : fc, a);
        }
    }
    o_color = vec4(outc, 1.0);
}
)");

#if !AIVERSE_MSL_SOURCE_KEPT  // engine/gfx/MetalShaderSource.h: web and size-optimised non-Apple builds
// WebGL has no Metal backend. Keep a non-null placeholder for shared descriptors.
inline constexpr const char* kTerrainMSL = "";
#else
inline const char* kTerrainMSL =
    "#include <metal_stdlib>\nusing namespace metal;\n"
    "struct TU0 { float4 lod; float4 mode; float4 scale; float4 cliff; float4 fog; float4 tint[4]; float4 cliffTint; float4 fogColor; float4 fogGrid; float4 detail; float4 rock; float4 blend; float4 pbr; float4 cover; float4 coverColor; float4 iceColor; float4 coverLevel; float4 coverBand; float4 fs[7]; };\n"
    AIVERSE_MSL_FRAME AIVERSE_MSL_SHADOW AIVERSE_MSL_LIGHTS AIVERSE_MSL_TRACE AIVERSE_MSL_BAKED_TERRAIN AIVERSE_MSL_TERRAIN_PBR AIVERSE_MSL_DYNAMIC_GI
    AIVERSE_STOCHASTIC_TILE_MSL
    AIVERSE_FOG_STYLE_MSL
    R"(

#if TERRAIN_TIER >= 1
// World-space volume noise avoids stretched texels on cliffs and needs no asset downloads.
float groundHash(float3 p) {
    p = (p * 0.1031 - floor(p * 0.1031));
    p += dot(p, p.yzx + 33.33);
    return ((p.x + p.y) * p.z - floor((p.x + p.y) * p.z));
}
float groundNoise(float3 p) {
    float3 i = floor(p), f = (p - floor(p));
    f = f * f * (3.0 - 2.0 * f);
    return mix(mix(mix(groundHash(i), groundHash(i + float3(1,0,0)), f.x),
                   mix(groundHash(i + float3(0,1,0)), groundHash(i + float3(1,1,0)), f.x), f.y),
               mix(mix(groundHash(i + float3(0,0,1)), groundHash(i + float3(1,0,1)), f.x),
                   mix(groundHash(i + float3(0,1,1)), groundHash(i + float3(1,1,1)), f.x), f.y), f.z);
}
float groundBand(float3 p, float scale) {
    float3 q = p * scale;
    float footprint = max(length(dfdx(q)), length(dfdy(q)));
    // Fade subpixel frequencies instead of sharpening them into sparkling noise at a distance.
    return (groundNoise(q) - 0.5) * (1.0 - smoothstep(0.35, 1.0, footprint));
}
#endif

struct VIn { float3 pos [[attribute(0)]]; float3 nrm [[attribute(1)]]; float4 col [[attribute(2)]]; float2 morph [[attribute(3)]]; };
struct VOut { float4 pos [[position]]; float3 nrm; float3 wpos; float3 col; float3 dyn; float4 cover; };
vertex VOut vs_main(VIn in [[stage_in]], constant TU0& u [[buffer(1)]], constant U1& f [[buffer(2)]],
                    texture2d<float> tex2 [[texture(2)]], texture2d<float> tex3 [[texture(3)]]) {
    VOut o;
    float3 p = in.pos;
    float dist = length(f.camPos.xyz - p);
    float k = clamp((dist - u.lod.x) / max(u.lod.y - u.lod.x, 0.001), 0.0, 1.0);
    p.y = mix(p.y, in.morph.x, k);
    float3 dyn = float3(0.0);
    int mask = int(in.col.a * 255.0 + 0.5);
    if (mask > 0 && mask < 16) {
        int2 X = int2(floor(in.pos.xz + 0.5));
        int2 hi = int2(u.lod.zw) - 1;
        float n = 0.0;
        for (int i = 0; i < 4; ++i) {
            if ((mask & (1 << i)) == 0) continue;
            int2 cell = clamp(X + int2(i & 1, i >> 1) - 1, int2(0), hi);
            float4 d = tex3.read(uint2(cell));
            float3 cc = tex2.read(uint2(cell)).rgb;
            float3 cp = cc;
            if (d.r > 0.0) {
                float3 ore = d.g < 0.25 ? float3(0.86, 0.62, 0.20) : d.g < 0.75 ? float3(0.30, 0.78, 0.86) : float3(0.80, 0.36, 0.76);
                cp = cp * (1.0 - d.r) + ore * d.r;
            }
            if (d.b > 0.5) cp = cp * 0.45 + float3(0.36, 0.16, 0.34) * 0.55;
            dyn += cp - cc;
            n += 1.0;
        }
        dyn /= max(n, 1.0);
    }
    float4 cover = float4(0.0, 0.0, -1.0, 0.0);   // x snow depth 0..1, y ice 0..1, z snow margin (threshold mode)
    float3 nrm = in.nrm;
    if (u.cover.x > 0.5) {
        float2 q = in.pos.xz - 0.5;
        int2 c0 = int2(floor(q));
        float2 fr = q - float2(c0);
        int2 hi = int2(u.lod.zw) - 1;
        cover.z = 0.0;
        for (int i = 0; i < 4; ++i) {
            int2 o2 = int2(i & 1, i >> 1);
            int b = int(tex3.read(uint2(clamp(c0 + o2, int2(0), hi))).a * 255.0 + 0.5);
            float wt = (o2.x == 1 ? fr.x : 1.0 - fr.x) * (o2.y == 1 ? fr.y : 1.0 - fr.y);
            int a = b & 127;
            float v = float(a) / 127.0, m = -1.0;
            if (b >= 128) {
                if (u.coverLevel.w > 0.0) v = a == 0 ? 0.0 : smoothstep(u.coverBand.z, u.coverBand.w, u.coverLevel.y - float(a - 1) / 126.0 * u.coverLevel.w);
                cover.y += wt * v;
            } else {
                if (u.coverLevel.z > 0.0) {
                    m = a == 0 ? -1.0 : u.coverLevel.x - float(a - 1) / 126.0 * u.coverLevel.z;
                    v = a == 0 ? 0.0 : smoothstep(u.coverBand.x, u.coverBand.y, m);
                }
                cover.x += wt * v;
            }
            cover.z += wt * m;
        }
        p.y += u.cover.y * cover.x;
        float ice = clamp(cover.y, 0.0, 1.0);   // world.js footing: mix(ground, iceTop, ice)
        if (p.y < u.cover.z) p.y = mix(p.y, u.cover.z, ice);
        nrm = normalize(mix(nrm, float3(0.0, 1.0, 0.0), ice));
    }
    o.cover = cover;
    o.wpos = p;
    o.nrm = nrm;
    o.col = in.col.rgb;
    o.dyn = dyn;
    o.pos = f.viewProj * float4(p, 1.0);
    return o;
}
#if TERRAIN_TIER >= 2
static float3 unpackN(float4 t) { return t.xyz * 2.0 - 1.0; }
static float3 planarNormal(float3 n, float3 tn) {
    float3 T = normalize(float3(1.0, 0.0, 0.0) - n * n.x);
    float3 B = cross(T, n);
    return normalize(T * tn.x - B * tn.y + n * tn.z);
}
#endif
#if TERRAIN_TIER >= 1
// Splat layer reads; see the GLSL twin. mask = bits of stochastic layers (u.pbr.z).
static bool terrainLayerStochastic(int layer,float mask) {
#if TERRAIN_TIER >= 2
    return ((int(mask+0.5)>>layer)&1)!=0;
#else
    return false;
#endif
}
static float4 terrainSplatAlbedo(texture2d<float> t,sampler s,int layer,float mask,float2 uv,float2 dx,float2 dy) {
#if TERRAIN_TIER >= 2
    if(terrainLayerStochastic(layer,mask)) {
        AvStochasticChart c=avStochasticChart(int2(0),uv,max(length(dx),length(dy)),uint(layer));
        float4 v=float4(0.0);
        for(int i=0;i<3;++i)v+=c.weight[i]*t.sample(s,c.uv[i],gradient2d(avStochasticTurn(dx,c.turn[i]),avStochasticTurn(dy,c.turn[i])));
        return clamp(avStochasticResolve(c,v,t.sample(s,float2(0.5),level(32.0))),0.0,1.0);
    }
#endif
    return t.sample(s,uv);
}
#endif
#if TERRAIN_TIER >= 2
static float4 terrainSplatNormal(texture2d<float> t,sampler s,int layer,float mask,float2 uv,float2 dx,float2 dy) {
    if(terrainLayerStochastic(layer,mask)) {
        AvStochasticChart c=avStochasticChart(int2(0),uv,max(length(dx),length(dy)),uint(layer));
        float4 v=float4(0.0);
        for(int i=0;i<3;++i) {
            float4 r=t.sample(s,c.uv[i],gradient2d(avStochasticTurn(dx,c.turn[i]),avStochasticTurn(dy,c.turn[i])));
            float3 tn=unpackN(r);tn.xy=avStochasticNormalXY(tn.xy,c.turn[i]);
            v+=c.weight[i]*float4(tn,r.a);
        }
        v.xy*=c.gain;
        return v;
    }
    float4 r=t.sample(s,uv);
    return float4(unpackN(r),r.a);
}
#endif
fragment float4 fs_main(VOut in [[stage_in]], constant TU0& u [[buffer(1)]], constant U1& f [[buffer(2)]],
                        depth2d<float> tex0 [[texture(0)]], sampler s0 [[sampler(0)]],
                        constant LightU& l [[buffer(3)]], texture2d<float> tex1 [[texture(1)]], sampler s1 [[sampler(1)]],
                        texture2d<float> tex4 [[texture(4)]], sampler s4 [[sampler(4)]],
                        texture2d<float> tex5 [[texture(5)]], sampler s5 [[sampler(5)]],
                        texture2d<float> tex6 [[texture(6)]], sampler s6 [[sampler(6)]],
                        texture2d<float> tex7 [[texture(7)]], sampler s7 [[sampler(7)]],
                        texture2d<float> tex8 [[texture(8)]], sampler s8 [[sampler(8)]],
                        texture2d<float> tex9 [[texture(9)]], sampler s9 [[sampler(9)]],
                        texture2d<float> tex10 [[texture(10)]], sampler s10 [[sampler(10)]],
                        texture2d<float> tex11 [[texture(11)]], sampler s11 [[sampler(11)]],
                        texture2d<float> tex12 [[texture(12)]], sampler s12 [[sampler(12)]],
                        texture2d<float> tex13 [[texture(13)]], sampler s13 [[sampler(13)]],
                        texture2d<float> tex14 [[texture(14)]],
                        texture2d<float> tex15 [[texture(15)]], sampler s15 [[sampler(15)]]
#if TERRAIN_DETAIL
                        , texture2d<float> tex16 [[texture(16)]], texture2d<float> tex17 [[texture(17)]]
#endif
                        , texture2d<float> tex18 [[texture(18)]]
                        , constant BakedTerrainU& bt [[buffer(4)]], texture2d<float> tex19 [[texture(19)]], texture2d<float> tex20 [[texture(20)]]
#if defined(DYNAMIC_GI_TERRAIN)
                        , constant GiDynamicU& dgi [[buffer(7)]], texture2d<float> tex21 [[texture(21)]]
#endif
                        ) {
#if TERRAIN_DETAIL
    // Metal has sampler slots 0..15 per stage: the detail textures use constant samplers
    constexpr sampler s16(filter::linear, mip_filter::linear, address::clamp_to_edge);
    // Detail splat uses s16: same filtering, mip selection and addressing.
#endif
    constexpr sampler s18(filter::linear, mip_filter::none, address::clamp_to_edge);   // height field (traced shadows)
    float3 n = normalize(in.nrm);
    float3 albedoS = in.col;
    float3 geoN = n;
    float pbrAO=1.0, pbrRough=u.pbr.y;
#if TERRAIN_DETAIL
    float2 outD = max(max(-in.wpos.xz, in.wpos.xz - u.lod.zw), float2(0.0));
    float outF = clamp(max(outD.x, outD.y) * 0.5, 0.0, 1.0);
    float outB = outF * 7.0;
    float4 dn = tex16.sample(s16, in.wpos.xz * u.detail.xy + u.detail.zw, bias(outB));
    float2 nxz = dn.rg * 2.0 - 1.0;
    float3 dN = normalize(float3(nxz.x, sqrt(max(1.0 - dot(nxz, nxz), 0.0)), nxz.y));
    bool wall = n.y < 0.3 && min(min(in.wpos.x, in.wpos.z), min(u.lod.z - in.wpos.x, u.lod.w - in.wpos.z)) < 0.02;
    if (!wall) n = normalize(mix(dN, n, outF));
    dn.b = mix(dn.b, 0.5, outF);
    geoN = n;
    float macroV = (dn.a - 0.5) * u.blend.y;
    float cavity = mix(1.0, 0.55 + 0.9 * dn.b, u.blend.z);
)" R"(
    float rockW = smoothstep(u.cliff.z, u.cliff.w, 1.0 - n.y) * u.rock.w;
    albedoS = mix(albedoS, u.rock.rgb * (0.85 + 0.3 * dn.a), rockW);
    albedoS *= (1.0 + macroV) * cavity;
#endif
)" R"(
// MSVC skips this text when Metal source is dropped (AIVERSE_MSL_SOURCE_KEPT 0) and only sees directives
// at the start of a line: keep every #if / #endif of the shader on its own line so they stay balanced.
#if TERRAIN_TIER >= 1
    if (u.mode.y > 0.5) {
#if TERRAIN_DETAIL
        float4 w = tex17.sample(s16, in.wpos.xz * u.detail.xy + u.detail.zw, bias(outB));
#else
        float4 w = tex4.sample(s4, in.wpos.xz / u.lod.zw);
#endif
        w /= max(w.r + w.g + w.b + w.a, 0.0001);
        float2 p = in.wpos.xz;
        float2 pdx = dfdx(p), pdy = dfdy(p);
        float3 s = float3(0.0);
#if TERRAIN_DETAIL
        float3 c0 = terrainSplatAlbedo(tex5,s5,0,u.pbr.z,p / u.scale.x,pdx / u.scale.x,pdy / u.scale.x).rgb * u.tint[0].rgb, c1 = terrainSplatAlbedo(tex6,s6,1,u.pbr.z,p / u.scale.y,pdx / u.scale.y,pdy / u.scale.y).rgb * u.tint[1].rgb;
        float3 c2 = terrainSplatAlbedo(tex7,s7,2,u.pbr.z,p / u.scale.z,pdx / u.scale.z,pdy / u.scale.z).rgb * u.tint[2].rgb, c3 = terrainSplatAlbedo(tex8,s8,3,u.pbr.z,p / u.scale.w,pdx / u.scale.w,pdy / u.scale.w).rgb * u.tint[3].rgb;
#if TERRAIN_TIER >= 2
        float2x2 rot = float2x2(float2(0.8, 0.6), float2(-0.6, 0.8));
        float2 q2 = rot * p / 3.7;
        c0 = mix(c0, tex5.sample(s5, q2 / u.scale.x).rgb * u.tint[0].rgb, terrainLayerStochastic(0,u.pbr.z) ? 0.0 : 0.35);
        c1 = mix(c1, tex6.sample(s6, q2 / u.scale.y).rgb * u.tint[1].rgb, terrainLayerStochastic(1,u.pbr.z) ? 0.0 : 0.35);
        c2 = mix(c2, tex7.sample(s7, q2 / u.scale.z).rgb * u.tint[2].rgb, terrainLayerStochastic(2,u.pbr.z) ? 0.0 : 0.35);
        c3 = mix(c3, tex8.sample(s8, q2 / u.scale.w).rgb * u.tint[3].rgb, terrainLayerStochastic(3,u.pbr.z) ? 0.0 : 0.35);
#endif
        float4 hb = w + u.blend.x * (float4(dot(c0, float3(0.33)), dot(c1, float3(0.33)), dot(c2, float3(0.33)), dot(c3, float3(0.33))) - 0.5);
        float hm = max(max(hb.r, hb.g), max(hb.b, hb.a)) - 0.25 * (1.0 - 0.5 * u.blend.x);
        float4 bw4 = max(hb - hm, float4(0.0)) * step(float4(0.002), w);
        bw4 /= max(bw4.r + bw4.g + bw4.b + bw4.a, 0.0001);
        w = mix(w, bw4, u.blend.x);
        s = w.r * c0 + w.g * c1 + w.b * c2 + w.a * c3;
#else
        if (w.r > 0.002) s += w.r * terrainSplatAlbedo(tex5,s5,0,u.pbr.z,p / u.scale.x,pdx / u.scale.x,pdy / u.scale.x).rgb * u.tint[0].rgb;
        if (w.g > 0.002) s += w.g * terrainSplatAlbedo(tex6,s6,1,u.pbr.z,p / u.scale.y,pdx / u.scale.y,pdy / u.scale.y).rgb * u.tint[1].rgb;
        if (w.b > 0.002) s += w.b * terrainSplatAlbedo(tex7,s7,2,u.pbr.z,p / u.scale.z,pdx / u.scale.z,pdy / u.scale.z).rgb * u.tint[2].rgb;
        if (w.a > 0.002) s += w.a * terrainSplatAlbedo(tex8,s8,3,u.pbr.z,p / u.scale.w,pdx / u.scale.w,pdy / u.scale.w).rgb * u.tint[3].rgb;
#endif
#if TERRAIN_TIER >= 2
        if (u.mode.z > 0.5) {
            float3 tn = float3(0.0, 0.0, 0.001);
            if (w.r > 0.002) tn += w.r * mix(float3(0.0, 0.0, 1.0), terrainSplatNormal(tex9,s9,0,u.pbr.z,p / u.scale.x,pdx / u.scale.x,pdy / u.scale.x).xyz, u.tint[0].w);
            if (w.g > 0.002) tn += w.g * mix(float3(0.0, 0.0, 1.0), terrainSplatNormal(tex10,s10,1,u.pbr.z,p / u.scale.y,pdx / u.scale.y,pdy / u.scale.y).xyz, u.tint[1].w);
            if (w.b > 0.002) tn += w.b * mix(float3(0.0, 0.0, 1.0), terrainSplatNormal(tex11,s11,2,u.pbr.z,p / u.scale.z,pdx / u.scale.z,pdy / u.scale.z).xyz, u.tint[2].w);
            if (w.a > 0.002) tn += w.a * mix(float3(0.0, 0.0, 1.0), terrainSplatNormal(tex12,s12,3,u.pbr.z,p / u.scale.w,pdx / u.scale.w,pdy / u.scale.w).xyz, u.tint[3].w);
            n = planarNormal(n, normalize(tn));
        }
#endif

#if TERRAIN_TIER >= 2
        if(u.pbr.x>0.5 && u.pbr.w>0.5) {
            pbrAO=dot(w,float4(terrainSplatAlbedo(tex5,s5,0,u.pbr.z,p / u.scale.x,pdx / u.scale.x,pdy / u.scale.x).a,terrainSplatAlbedo(tex6,s6,1,u.pbr.z,p / u.scale.y,pdx / u.scale.y,pdy / u.scale.y).a,terrainSplatAlbedo(tex7,s7,2,u.pbr.z,p / u.scale.z,pdx / u.scale.z,pdy / u.scale.z).a,terrainSplatAlbedo(tex8,s8,3,u.pbr.z,p / u.scale.w,pdx / u.scale.w,pdy / u.scale.w).a));
            float4 roughs=float4(terrainSplatNormal(tex9,s9,0,u.pbr.z,p / u.scale.x,pdx / u.scale.x,pdy / u.scale.x).w,terrainSplatNormal(tex10,s10,1,u.pbr.z,p / u.scale.y,pdx / u.scale.y,pdy / u.scale.y).w,terrainSplatNormal(tex11,s11,2,u.pbr.z,p / u.scale.z,pdx / u.scale.z,pdy / u.scale.z).w,terrainSplatNormal(tex12,s12,3,u.pbr.z,p / u.scale.w,pdx / u.scale.w,pdy / u.scale.w).w);
            pbrRough=dot(w,mix(float4(u.pbr.y),roughs,float4(u.tint[0].w,u.tint[1].w,u.tint[2].w,u.tint[3].w)));
        }
#endif
        float slope = 1.0 - abs(geoN.y);
        float cw = smoothstep(u.cliff.z, u.cliff.w, slope);
        if (cw > 0.002) {
            float3 an = abs(geoN);
            float3 q = in.wpos / u.cliff.x;
#if TERRAIN_TIER >= 2
            float3 bw = pow(an, float3(4.0));
            bw /= bw.x + bw.y + bw.z;
            float3 c = tex13.sample(s13, q.zy).rgb * bw.x + tex13.sample(s13, q.xz).rgb * bw.y + tex13.sample(s13, q.xy).rgb * bw.z;
            if (u.cliffTint.w > 0.5) {
                float3 nn = geoN;
                float3 tx = unpackN(tex14.sample(s13, q.zy)), ty = unpackN(tex14.sample(s13, q.xz)), tz = unpackN(tex14.sample(s13, q.xy));
                float3 wn = normalize(float3(0.0, tx.y, tx.x) * bw.x + float3(ty.x, 0.0, ty.y) * bw.y + float3(tz.x, tz.y, 0.0) * bw.z + nn);
                n = normalize(mix(n, wn, cw));
            }
#else
            float2 uv = an.x > an.z ? (an.y > an.x ? q.xz : q.zy) : (an.y > an.z ? q.xz : q.xy);
            float3 c = tex13.sample(s13, uv).rgb;
#endif
#if TERRAIN_TIER >= 2
            if(u.pbr.x>0.5 && u.pbr.w>0.5) {
                float ca=tex13.sample(s13,q.zy).a*bw.x+tex13.sample(s13,q.xz).a*bw.y+tex13.sample(s13,q.xy).a*bw.z;
                float cr=u.cliffTint.w>0.5 ? tex14.sample(s13,q.zy).a*bw.x+tex14.sample(s13,q.xz).a*bw.y+tex14.sample(s13,q.xy).a*bw.z : u.pbr.y;
                pbrAO=mix(pbrAO,ca,cw);pbrRough=mix(pbrRough,cr,cw);
            }
#endif
            s = mix(s, c * u.cliffTint.rgb, cw);
        }
#if TERRAIN_DETAIL
        s *= (1.0 + macroV) * cavity;
#endif
        albedoS = mix(albedoS, s, u.cliff.y);
    }
#endif
#if TERRAIN_TIER >= 1
    if (u.mode.y < 0.5) {
        // Retain the game's palette, adding soil grain only when no authored splat layers exist.
        float broad = groundBand(in.wpos, 0.7);
        float grain = groundBand(in.wpos + float3(17.0, 3.0, 29.0), 4.0);
        float detail = broad * 0.12 + grain * 0.18;
#if TERRAIN_TIER >= 2
        detail += groundBand(in.wpos + float3(7.0, 19.0, 11.0), 12.0) * 0.10;
        // Surface-gradient bump: follows arbitrary slopes without a projected tangent seam.
        float3 dpdx = dfdx(in.wpos), dpdy = dfdy(in.wpos);
        float3 rx = cross(dpdy, n), ry = cross(n, dpdx);
        float det = dot(dpdx, rx);
        float3 grad = (dfdx(grain) * rx + dfdy(grain) * ry) * sign(det) / max(abs(det), 1e-6);
        grad *= 0.016;
        grad /= max(1.0, length(grad) / 0.10);
        n = normalize(n - grad);
#endif
        albedoS *= 1.0 + detail;
    }
#endif
    float specK = u.mode.x;
    if (u.cover.x > 0.5) {   // season cover, as the GLSL fragment shader
        float edge = 0.0;
#if TERRAIN_TIER >= 1
        edge = groundBand(in.wpos, 1.3) * 0.35 + groundBand(in.wpos + float3(5.0, 0.0, 9.0), 5.0) * 0.15;
#endif
        float m = in.cover.z + edge * 0.6;
        float snowW = u.coverLevel.z > 0.0
            ? smoothstep(0.0, 0.12, u.coverLevel.x) * (0.18 * smoothstep(-0.17, 0.03, m) + 0.82 * smoothstep(-0.055, 0.065, m))
            : smoothstep(0.04, 0.42, in.cover.x + edge * min(in.cover.x * 4.0, 1.0));
        snowW *= 1.0 - smoothstep(u.cover.w, u.cover.w + 0.2, 1.0 - geoN.y);
        float iceW = smoothstep(0.05, 0.45, in.cover.y);
        albedoS = mix(albedoS, u.coverColor.rgb * (1.0 + edge * 0.12), snowW);
        n = normalize(mix(n, geoN, snowW * 0.6));
        albedoS = mix(albedoS, u.iceColor.rgb * (1.0 + edge * 0.2), iceW);
        n = normalize(mix(n, float3(0.0, 1.0, 0.0), iceW));
        specK = mix(mix(specK, u.coverColor.a, snowW), u.iceColor.a, iceW);
    }
    float3 alb = albedoS + in.dyn;
    float3 base = alb * alb;
    float3 L = normalize(f.sunDir.xyz);
    float3 V = normalize(f.camPos.xyz - in.wpos);
    float ndl = max(dot(n, L), 0.0);
    float sh = ndl > 0.0 ? min(shadowAt(f, in.wpos, n, in.pos.xy, tex0, s0), terrainShadow(f, tex18, s18, in.wpos)) : 1.0;
    sh *= cloudShade(l, in.wpos);
    float3 sun = rtsDecodeScene(f.sunColor.rgb) * f.sunDir.w;
    float3 amb = mix(rtsDecodeScene(f.groundColor.rgb), rtsDecodeScene(f.skyColor.rgb), n.y * 0.5 + 0.5);
    {   // baked lightmap (agent-lightbake); Metal has 16 sampler slots: a constant sampler
        constexpr sampler sb(filter::linear, address::clamp_to_edge);
        float3 bl;
        if (bakedTerrain(bt, tex19, sb, tex20, sb, in.wpos, sun * ndl, sh, bl)) amb = bl;
    }
    float3 H = normalize(L + V);
    float spec = pow(max(dot(n, H), 0.0), 40.0) * specK;
    float rim = pow(1.0 - max(dot(n, V), 0.0), 3.0) * 0.25;
    float3 col = base * (amb + sun * ndl * sh) + sun * spec * sh + amb * rim * base;
    if(u.pbr.x>0.5) {
        col=terrainDielectricPbr(base,n,L,V,sun,amb,sh,pbrRough,pbrAO);
        col+=base*0.96*dynamicLight(l,tex1,s1,in.wpos,n,V,0.0);
    } else col += base * dynamicLight(l, tex1, s1, in.wpos, n, V, u.mode.x);
#if defined(DYNAMIC_GI_TERRAIN)
    col += base * dynamicGiAt(tex21,dgi,in.wpos,n);
#endif
    float dist = length(f.camPos.xyz - in.wpos);
    col = mix(col, rtsDecodeScene(f.fog.rgb), 1.0 - exp(-dist * f.fog.w));
    col = rtsToneScene(col, f.skyColor.w > 0.5);
    float3 outc = rtsEncodeScene(col);
    if (u.mode.w > 0.5) {
        float2 uv = in.wpos.xz / u.lod.zw;
        {
            bool hard = u.fogColor.w > 0.5;
            if (hard) uv = (floor(in.wpos.xz) + 0.5) / u.lod.zw;
            float v = hard ? tex15.sample(s15, uv).r : aiverseFogSample(tex15, s15, uv);
            float2 oo = max(max(-uv, uv - float2(1.0)), float2(0.0)) * u.lod.zw;
            float outside = max(oo.x, oo.y);
            v *= hard ? step(outside, 0.0) : 1.0 - smoothstep(0.0, 1.5, outside);
            outc = aiverseFogGrade(outc, v, u.fs[0], u.fs[1], u.fs[2], u.fs[3], u.fs[4], u.fs[5], u.fs[6]);   // FogStyle.h
            float4 fcv = aiverseFogCover(v, in.wpos.xz, in.pos.xy, true, u.fs[0], u.fs[1], u.fs[2], u.fs[3], u.fs[4], u.fs[5], u.fs[6]);
            float a = fcv.a;
            float3 fc = fcv.rgb;
            if (u.fogGrid.a > 0.0 && outside <= 0.0 && (u.fog.z > 0.5 || a > 0.01)) {
                float2 fw = fract(in.wpos.xz);
                float g = u.fogGrid.a * (1.0 - smoothstep(0.015, 0.05, min(min(fw.x, 1.0 - fw.x), min(fw.y, 1.0 - fw.y))));
                fc = mix(fc, u.fogGrid.rgb, g / max(a + g, 0.001)); a = max(a, g);
            }
            outc = mix(outc, AIVERSE_HDR != 0 ? rtsSrgbDecode(fc) : fc, a);
        }
    }
    return float4(outc, 1.0);
}
)";
#endif

} // namespace aiverse::game::shaders
