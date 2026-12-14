// Fog of war styles shared by every fog renderer: the draped Fog Sheet (VisibilityField), heightfield terrain
// (GameTerrainShaders) and planet surfaces (GamePlanetShaders). One look (VisibilityLook: rules / game.json
// "fogOfWar", presets classic / memory / clouds / paper / tactical / pixel) packs into seven vec4 and one shader
// function per language, so all three paths draw the same style.
//
// Field value v (R8 texture, faded and blurred by VisibilityField): 0 never seen, 0.5 explored (remembered), 1 in
// sight. The cover is what lies over unexplored ground (flat colour, clouds, parchment, tactical grid); the
// explored ground is washed with its own colour and, where the renderer shades the ground itself (terrain and
// planets), graded: desaturated, tinted and darkened like an old memory. The Fog Sheet is an alpha-blended overlay
// and cannot read the colour under it, so there the grade becomes a wash of its tint (same hue, no desaturation).
//
// Rendering only: nothing here feeds the simulation (no GPU twin; the per-cell vision it shows has one).
#pragma once
#include <chrono>
#include <cstring>

namespace aiverse::view {

struct VisibilityLook;

// Named looks (VisibilityField.cpp applyFogPreset); "preset" in rules / game.json "fogOfWar".
struct FogPresetInfo { const char* id; const char* name; const char* description; };
inline constexpr FogPresetInfo kFogPresets[] = {
    {"classic", "Classic", "dark cover over the unknown, dimmed explored ground"},
    {"memory", "Grey memory", "remembered ground greyed and cold, live colour only in sight"},
    {"clouds", "Clouds", "drifting clouds over the unknown, haze over the remembered"},
    {"paper", "Paper map", "parchment with an ink edge, memory in sepia"},
    {"tactical", "Tactical", "dark grid over the unknown, hologram memory, glowing sight rim"},
    {"pixel", "Pixel cells", "hard cells with dithered edges, retro"},
};

// std140-compatible: 7 x vec4, the same order in every uniform block that embeds it.
struct FogStyleGpu {
    float cover[4];      // rgb cover colour (display sRGB), a: unexplored opacity
    float explored[4];   // rgb wash over explored ground, a: its opacity
    float edge[4];       // rgb rim on the sight boundary, a: strength
    float pattern[4];    // x pattern (0 flat, 1 clouds, 2 paper, 3 tactical grid, 4 pixel dither), y scale, z noise, w time
    float grade[4];      // x desaturate, y darken, z scanlines, w hard cells (1)
    float tint[4];       // rgb grade tint, a: rim width (0..1 of the field ramp)
    float cover2[4];     // rgb second cover colour (cloud shade, paper ink / hatching, grid lines), a: pattern contrast
};
static_assert(sizeof(FogStyleGpu) == 7 * 16, "FogStyleGpu: 7 vec4");

// Animation clock for renderers without a scene time (seconds since first use; presentation only).
inline double fogStyleClock() {
    static const auto t0 = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

// Pack a look for the shaders. `time` in seconds (wrapped by the caller); lowTier: no noise / animated patterns.
FogStyleGpu packFogStyle(const VisibilityLook& look, double time, bool lowTier);

// GLSL ES 3.00 / GLSL 4.x body (a string literal macro, so shader sources can concatenate it). Include before main().
//   vec4 aiverseFogCover(float v, vec2 p, vec2 frag, bool canGrade, vec4 s[7]) -> rgb colour, a opacity (display)
//   float aiverseFogSample(sampler2D field, vec2 uv) -> smooth (cubic) field value; plain texture() for hard cells
//   vec3 aiverseFogGrade(vec3 c, float v, vec4 s[7]) -> ground colour graded where explored (call before cover)
// p: world position on the ground in cells (flat: xz, planets: uv * face cells), frag: gl_FragCoord.xy.
#define AIVERSE_FOG_STYLE_GLSL R"(
highp float afHash(highp vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float afNoise(highp vec2 p) {
    highp vec2 i = floor(p), f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(afHash(i), afHash(i + vec2(1.0, 0.0)), u.x), mix(afHash(i + vec2(0.0, 1.0)), afHash(i + vec2(1.0, 1.0)), u.x), u.y);
}
float afFbm(highp vec2 p) { return afNoise(p) * 0.5 + afNoise(p * 2.03 + 7.1) * 0.27 + afNoise(p * 4.11 - 3.7) * 0.15 + afNoise(p * 8.3 + 1.3) * 0.08; }
// unexplored -> explored -> visible ramp of the old look, with the explored band
float afAlpha(float v, float aUnexplored, float aExplored) {
    return v < 0.5 ? mix(aUnexplored, aExplored, v * 2.0) : mix(aExplored, 0.0, (v - 0.5) * 2.0);
}
// Smooth field lookup: cubic B-spline over the per-cell field from 4 bilinear taps. One bilinear tap
// leaves the cell grid visible as stairs along the sight edge; this keeps the edge round at any zoom.
float aiverseFogSample(mediump sampler2D t, highp vec2 uv) {
    highp vec2 sz = vec2(textureSize(t, 0));
    highp vec2 st = uv * sz - 0.5;
    highp vec2 i = floor(st);
    vec2 f = st - i, f2 = f * f, f3 = f2 * f;
    vec2 w0 = (1.0 - 3.0 * f + 3.0 * f2 - f3) / 6.0, w1 = (4.0 - 6.0 * f2 + 3.0 * f3) / 6.0;
    vec2 w2 = (1.0 + 3.0 * f + 3.0 * f2 - 3.0 * f3) / 6.0, w3 = f3 / 6.0;
    vec2 a = w0 + w1;
    highp vec2 c0 = (i - 0.5 + w1 / a) / sz, c1 = (i + 1.5 + w3 / (w2 + w3)) / sz;
    return a.y * (a.x * texture(t, c0).r + (1.0 - a.x) * texture(t, vec2(c1.x, c0.y)).r)
         + (1.0 - a.y) * (a.x * texture(t, vec2(c0.x, c1.y)).r + (1.0 - a.x) * texture(t, c1).r);
}
vec3 aiverseFogGrade(vec3 c, float v, vec4 s0, vec4 s1, vec4 s2, vec4 s3, vec4 s4, vec4 s5, vec4 s6) {
    float mem = clamp(1.0 - abs(v - 0.5) * 2.0, 0.0, 1.0);                 // 1 on explored, 0 unexplored / in sight
    if (v < 0.5) mem = max(mem, 1.0 - v * 2.0);                            // never seen ground under the cover: graded too
    float k = mem * s4.x;
    float l = dot(c, vec3(0.299, 0.587, 0.114));
    vec3 g = mix(c, vec3(l) * s5.rgb, k);
    return g * (1.0 - mem * s4.y);
}
vec4 aiverseFogCover(float v, highp vec2 p, vec2 frag, bool canGrade, vec4 s0, vec4 s1, vec4 s2, vec4 s3, vec4 s4, vec4 s5, vec4 s6) {
    int pat = int(s3.x + 0.5);
    float sc = max(s3.y, 0.05);
    highp float t = s3.w;
    // noisy boundary (cloud / ink edges): push the field value around the transitions
    if (s3.z > 0.0 && v > 0.01 && v < 0.99) {
        float n = afFbm(p * 0.35 / sc + vec2(t * 0.05, t * 0.03));
        v = clamp(v + (n - 0.5) * s3.z * 0.7, 0.0, 1.0);
    }
    float aCover = afAlpha(v, s0.a, 0.0);                                  // cover: only where never seen
    float aExp = afAlpha(v, 0.0, s1.a);                                    // wash peaks on explored
    if (v < 0.5) aExp = s1.a * (v * 2.0);
    vec3 wash = s1.rgb;
    if (!canGrade && s4.x > 0.0) {                                          // overlay only: grade as a wash of its tint
        float mem = clamp(1.0 - abs(v - 0.5) * 2.0, 0.0, 1.0);
        aExp = max(aExp, mem * s4.x * 0.45);
        wash = mix(wash, s5.rgb * 0.42, s4.x);
    }
    vec3 cover = s0.rgb;
    if (pat == 1) {                                                         // clouds: lit puffs drifting
        highp vec2 q = p / (6.0 * sc) + vec2(t * 0.012, t * 0.007);
        float n = afFbm(q);
        float n2 = afFbm(q + vec2(0.06, 0.08));
        float shade = clamp(0.75 + (n - n2) * 4.0, 0.45, 1.15);
        cover = mix(s6.rgb, s0.rgb, smoothstep(0.25, 0.75, n)) * shade;
        wash = mix(wash, wash * (0.8 + 0.4 * afFbm(p / (3.0 * sc) - t * 0.01)), s6.a);
    } else if (pat == 2) {                                                  // parchment: fibres + diagonal hatching
        float n = afFbm(p / (4.0 * sc));
        cover = s0.rgb * (0.9 + 0.2 * n);
        float h = fract((p.x + p.y) / (0.9 * sc));
        cover = mix(cover, s6.rgb, (1.0 - smoothstep(0.0, 0.12, h)) * 0.35 * s6.a);
    } else if (pat == 3) {                                                  // tactical: grid over a dark field
        highp vec2 f = fract(p / sc);
        float d = min(min(f.x, 1.0 - f.x), min(f.y, 1.0 - f.y));
        cover = mix(s0.rgb, s6.rgb, (1.0 - smoothstep(0.0, 0.04, d)) * s6.a);
    } else if (pat == 4) {                                                  // pixel: ordered dither of the ramp
        ivec2 q = ivec2(mod(frag, 4.0));
        int b = (q.x & 1) * 8 + (q.y & 1) * 4 + (q.x & 2) + (q.y & 2) / 2;
        float th = (float(b) + 0.5) / 16.0;
        aCover = aCover / max(s0.a, 0.001) > th ? s0.a : 0.0;
        aExp = aExp / max(s1.a, 0.001) > th ? s1.a : 0.0;
    }
    if (s4.z > 0.0 && aExp > 0.0 && mod(floor(frag.y), 3.0) < 1.0) {      // scanlines on remembered ground
        aExp = max(aExp, s4.z);
        wash = mix(wash, vec3(0.0), 0.5);
    }
    // over: wash, then cover on top
    vec3 col = wash;
    float a = aExp;
    a = aCover + a * (1.0 - aCover);
    col = (cover * aCover + col * aExp * (1.0 - aCover)) / max(a, 0.0001);
    // rim on the two boundaries: sight (v ~ 0.75) and explored (v ~ 0.25)
    if (s2.a > 0.0) {
        float w = max(s5.a, 0.02);
        float d1 = (v - 0.75) / w, d2 = (v - 0.25) / w;
        float r = max(exp(-d1 * d1) * step(0.55, v), exp(-d2 * d2) * 0.8);
        float er = r * s2.a;
        col = mix(col, s2.rgb, er / max(a + er, 0.0001));
        a = max(a, er);
    }
    return vec4(col, a);
}
)"
inline constexpr const char* kFogStyleGLSL = AIVERSE_FOG_STYLE_GLSL;

// Metal (MSL 2) body: the same functions with float4 arguments.
#define AIVERSE_FOG_STYLE_MSL R"(
static float afHash(float2 p) { return fract(sin(dot(p, float2(127.1, 311.7))) * 43758.5453); }
static float afNoise(float2 p) {
    float2 i = floor(p), f = fract(p);
    float2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(afHash(i), afHash(i + float2(1.0, 0.0)), u.x), mix(afHash(i + float2(0.0, 1.0)), afHash(i + float2(1.0, 1.0)), u.x), u.y);
}
static float afFbm(float2 p) { return afNoise(p) * 0.5 + afNoise(p * 2.03 + 7.1) * 0.27 + afNoise(p * 4.11 - 3.7) * 0.15 + afNoise(p * 8.3 + 1.3) * 0.08; }
static float afAlpha(float v, float aUnexplored, float aExplored) {
    return v < 0.5 ? mix(aUnexplored, aExplored, v * 2.0) : mix(aExplored, 0.0, (v - 0.5) * 2.0);
}
static float aiverseFogSample(texture2d<float> t, sampler sm, float2 uv) {
    float2 sz = float2(t.get_width(), t.get_height());
    float2 st = uv * sz - 0.5;
    float2 i = floor(st);
    float2 f = st - i, f2 = f * f, f3 = f2 * f;
    float2 w0 = (1.0 - 3.0 * f + 3.0 * f2 - f3) / 6.0, w1 = (4.0 - 6.0 * f2 + 3.0 * f3) / 6.0;
    float2 w2 = (1.0 + 3.0 * f + 3.0 * f2 - 3.0 * f3) / 6.0, w3 = f3 / 6.0;
    float2 a = w0 + w1;
    float2 c0 = (i - 0.5 + w1 / a) / sz, c1 = (i + 1.5 + w3 / (w2 + w3)) / sz;
    return a.y * (a.x * t.sample(sm, c0).r + (1.0 - a.x) * t.sample(sm, float2(c1.x, c0.y)).r)
         + (1.0 - a.y) * (a.x * t.sample(sm, float2(c0.x, c1.y)).r + (1.0 - a.x) * t.sample(sm, c1).r);
}
static float3 aiverseFogGrade(float3 c, float v, float4 s0, float4 s1, float4 s2, float4 s3, float4 s4, float4 s5, float4 s6) {
    float mem = clamp(1.0 - abs(v - 0.5) * 2.0, 0.0, 1.0);
    if (v < 0.5) mem = max(mem, 1.0 - v * 2.0);
    float k = mem * s4.x;
    float l = dot(c, float3(0.299, 0.587, 0.114));
    float3 g = mix(c, float3(l) * s5.rgb, k);
    return g * (1.0 - mem * s4.y);
}
static float4 aiverseFogCover(float v, float2 p, float2 frag, bool canGrade, float4 s0, float4 s1, float4 s2, float4 s3, float4 s4, float4 s5, float4 s6) {
    int pat = int(s3.x + 0.5);
    float sc = max(s3.y, 0.05);
    float t = s3.w;
    if (s3.z > 0.0 && v > 0.01 && v < 0.99) {
        float n = afFbm(p * 0.35 / sc + float2(t * 0.05, t * 0.03));
        v = clamp(v + (n - 0.5) * s3.z * 0.7, 0.0, 1.0);
    }
    float aCover = afAlpha(v, s0.a, 0.0);
    float aExp = afAlpha(v, 0.0, s1.a);
    if (v < 0.5) aExp = s1.a * (v * 2.0);
    float3 wash = s1.rgb;
    if (!canGrade && s4.x > 0.0) {
        float mem = clamp(1.0 - abs(v - 0.5) * 2.0, 0.0, 1.0);
        aExp = max(aExp, mem * s4.x * 0.45);
        wash = mix(wash, s5.rgb * 0.42, s4.x);
    }
    float3 cover = s0.rgb;
    if (pat == 1) {
        float2 q = p / (6.0 * sc) + float2(t * 0.012, t * 0.007);
        float n = afFbm(q);
        float n2 = afFbm(q + float2(0.06, 0.08));
        float shade = clamp(0.75 + (n - n2) * 4.0, 0.45, 1.15);
        cover = mix(s6.rgb, s0.rgb, smoothstep(0.25, 0.75, n)) * shade;
        wash = mix(wash, wash * (0.8 + 0.4 * afFbm(p / (3.0 * sc) - t * 0.01)), s6.a);
    } else if (pat == 2) {
        float n = afFbm(p / (4.0 * sc));
        cover = s0.rgb * (0.9 + 0.2 * n);
        float h = fract((p.x + p.y) / (0.9 * sc));
        cover = mix(cover, s6.rgb, (1.0 - smoothstep(0.0, 0.12, h)) * 0.35 * s6.a);
    } else if (pat == 3) {
        float2 f = fract(p / sc);
        float d = min(min(f.x, 1.0 - f.x), min(f.y, 1.0 - f.y));
        cover = mix(s0.rgb, s6.rgb, (1.0 - smoothstep(0.0, 0.04, d)) * s6.a);
    } else if (pat == 4) {
        int2 q = int2(fmod(frag, 4.0));
        int b = (q.x & 1) * 8 + (q.y & 1) * 4 + (q.x & 2) + (q.y & 2) / 2;
        float th = (float(b) + 0.5) / 16.0;
        aCover = aCover / max(s0.a, 0.001) > th ? s0.a : 0.0;
        aExp = aExp / max(s1.a, 0.001) > th ? s1.a : 0.0;
    }
    if (s4.z > 0.0 && aExp > 0.0 && fmod(floor(frag.y), 3.0) < 1.0) {
        aExp = max(aExp, s4.z);
        wash = mix(wash, float3(0.0), 0.5);
    }
    float3 col = wash;
    float a = aExp;
    a = aCover + a * (1.0 - aCover);
    col = (cover * aCover + col * aExp * (1.0 - aCover)) / max(a, 0.0001);
    if (s2.a > 0.0) {
        float w = max(s5.a, 0.02);
        float d1 = (v - 0.75) / w, d2 = (v - 0.25) / w;
        float r = max(exp(-d1 * d1) * step(0.55, v), exp(-d2 * d2) * 0.8);
        float er = r * s2.a;
        col = mix(col, s2.rgb, er / max(a + er, 0.0001));
        a = max(a, er);
    }
    return float4(col, a);
}
)"
inline constexpr const char* kFogStyleMSL = AIVERSE_FOG_STYLE_MSL;

} // namespace aiverse::view
