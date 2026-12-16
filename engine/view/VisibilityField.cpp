#include "engine/gfx/MetalShaderSource.h"
#include "engine/view/VisibilityField.h"
#include "engine/view/FogStyle.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <string>
#include <stdexcept>

namespace aiverse::view {

using namespace render;

namespace {
// GLSL ES 3.00 / MSL. U0: viewProj; color (rgb, a = unexplored opacity); p0 (explored opacity, map w,
// map h, style); grid (rgb, alpha); p1 (noise, time, grid everywhere, cubic lookup); s0..s6 FogStyleGpu (FogStyle.h).
const char* kFogVS = R"(
layout(std140) uniform U0 { mat4 u_viewProj; vec4 u_color; vec4 u_p0; vec4 u_grid; vec4 u_p1; vec4 s0; vec4 s1; vec4 s2; vec4 s3; vec4 s4; vec4 s5; vec4 s6; vec4 u_p2; };
layout(location = 0) in vec3 a_pos;
out vec3 v_wpos;
void main() { v_wpos = a_pos; gl_Position = u_viewProj * vec4(a_pos, 1.0); }
)";
const std::string kFogFS = std::string(R"(
layout(std140) uniform U0 { mat4 u_viewProj; vec4 u_color; vec4 u_p0; vec4 u_grid; vec4 u_p1; vec4 s0; vec4 s1; vec4 s2; vec4 s3; vec4 s4; vec4 s5; vec4 s6; vec4 u_p2; };
uniform sampler2D tex0;
in vec3 v_wpos;
out vec4 o_color;
)") + kFogStyleGLSL + R"(
void main() {
    vec2 size = u_p0.yz;
    vec2 uv = v_wpos.xz / size;
    int style = int(u_p0.w + 0.5);
    bool hard = style == 1 || style == 2 || s4.w > 0.5;                         // hard cells
    if (hard) uv = (floor(v_wpos.xz) + 0.5) / size;
    // smooth styles: cubic (4 taps) so the cell grid never shows as stairs; low tier: one bilinear tap
    float v = hard ? texture(tex0, uv).r : u_p1.w > 0.5 ? aiverseFogSample(tex0, uv) : texture(tex0, uv).r;
    // past the map edge: never explored (falls to 0 over 1.5 cells; hard styles stop at the cell)
    vec2 oq = hard ? floor(v_wpos.xz) + 0.5 : v_wpos.xz;
    vec2 oo = max(max(-oq, oq - size), vec2(0.0));
    float outside = max(oo.x, oo.y);
    if (u_p2.x > 0.5 && max(max(-v_wpos.x, v_wpos.x - size.x), max(-v_wpos.z, v_wpos.z - size.y)) <= -1.0) discard;   // ground grades itself (the last cell overlaps the edge)
    v *= hard ? step(outside, 0.0) : 1.0 - smoothstep(0.0, 1.5, outside);
    if (style == 0) v = smoothstep(0.0, 1.0, v);                             // softer ramp between the cells
    vec4 f = aiverseFogCover(v, v_wpos.xz, gl_FragCoord.xy, false, s0, s1, s2, s3, s4, s5, s6);
    float a = f.a;
    float g = 0.0;
    if (u_grid.a > 0.0 && (u_p1.z > 0.5 || a > 0.01)) {
        vec2 fw = fract(v_wpos.xz);
        float d = min(min(fw.x, 1.0 - fw.x), min(fw.y, 1.0 - fw.y));
        g = u_grid.a * (1.0 - smoothstep(0.015, 0.05, d));
    }
    if (style == 2 && a > 0.01) g = max(g, 0.18 * (1.0 - smoothstep(0.015, 0.05, min(min(fract(v_wpos.x), 1.0 - fract(v_wpos.x)), min(fract(v_wpos.z), 1.0 - fract(v_wpos.z))))));
    g *= step(outside, 0.0);                                                 // no grid over the void
    vec3 col = mix(f.rgb, u_grid.rgb, g / max(a + g, 0.001));
    float alpha = max(a, g);
    if (alpha < 0.003) discard;
    o_color = rtsDisplay(vec4(col, alpha));
}
)";
const std::string kFogMSL = AIVERSE_MSL_SOURCE(std::string(R"(
#include <metal_stdlib>
using namespace metal;
struct U0 { float4x4 viewProj; float4 color; float4 p0; float4 grid; float4 p1; float4 s0; float4 s1; float4 s2; float4 s3; float4 s4; float4 s5; float4 s6; float4 p2; };
struct VIn { float3 pos [[attribute(0)]]; };
struct VOut { float4 pos [[position]]; float3 wpos; };
vertex VOut vs_main(VIn in [[stage_in]], constant U0& u [[buffer(1)]]) { VOut o; o.wpos = in.pos; o.pos = u.viewProj * float4(in.pos, 1.0); return o; }
)") + kFogStyleMSL + R"(
fragment float4 fs_main(VOut in [[stage_in]], constant U0& u [[buffer(1)]], texture2d<float> tex0 [[texture(0)]], sampler s0 [[sampler(0)]]) {
    float2 size = u.p0.yz;
    float2 uv = in.wpos.xz / size;
    int style = int(u.p0.w + 0.5);
    bool hard = style == 1 || style == 2 || u.s4.w > 0.5;
    if (hard) uv = (floor(in.wpos.xz) + 0.5) / size;
    float v = hard ? tex0.sample(s0, uv).r : u.p1.w > 0.5 ? aiverseFogSample(tex0, s0, uv) : tex0.sample(s0, uv).r;
    float2 oq = hard ? floor(in.wpos.xz) + 0.5 : in.wpos.xz;
    float2 oo = max(max(-oq, oq - size), float2(0.0));
    float outside = max(oo.x, oo.y);
    if (u.p2.x > 0.5 && max(max(-in.wpos.x, in.wpos.x - size.x), max(-in.wpos.z, in.wpos.z - size.y)) <= -1.0) discard_fragment();
    v *= hard ? step(outside, 0.0) : 1.0 - smoothstep(0.0, 1.5, outside);
    if (style == 0) v = smoothstep(0.0, 1.0, v);
    float4 f = aiverseFogCover(v, in.wpos.xz, in.pos.xy, false, u.s0, u.s1, u.s2, u.s3, u.s4, u.s5, u.s6);
    float a = f.a;
    float g = 0.0;
    if (u.grid.a > 0.0 && (u.p1.z > 0.5 || a > 0.01)) {
        float2 fw = fract(in.wpos.xz);
        float d = min(min(fw.x, 1.0 - fw.x), min(fw.y, 1.0 - fw.y));
        g = u.grid.a * (1.0 - smoothstep(0.015, 0.05, d));
    }
    if (style == 2 && a > 0.01) {
        float2 fw = fract(in.wpos.xz);
        g = max(g, 0.18 * (1.0 - smoothstep(0.015, 0.05, min(min(fw.x, 1.0 - fw.x), min(fw.y, 1.0 - fw.y)))));
    }
    g *= step(outside, 0.0);
    float3 col = mix(f.rgb, u.grid.rgb, g / max(a + g, 0.001));
    float alpha = max(a, g);
    if (alpha < 0.003) discard_fragment();
    return rtsDisplay(float4(col, alpha));
}
)");

struct Uniforms { float viewProj[16]; float color[4]; float p0[4]; float grid[4]; float p1[4]; FogStyleGpu style; float p2[4]; };

void readColor(const Json& c, float (&out)[3]) {
    if (c.size() < 3) return;
    for (int i = 0; i < 3; ++i) {
        double v = c[size_t(i)].toDouble();
        out[i] = float(v > 1.0 ? v / 255.0 : v);       // [8, 10, 14] or [0.03, 0.04, 0.05]
    }
}
void apply(VisibilityLook& L, const Json& j) {
    if (!j.isObject()) return;
    if (j.has("show")) L.show = j.getBool("show", true);
    if (j.has("mode") && (j.getStr("mode") == "none" || j.getStr("mode") == "off")) L.show = false;
    readColor(j["color"], L.color);
    if (j.has("unexplored")) L.unexplored = std::clamp(float(j["unexplored"].toDouble()), 0.0f, 1.0f);
    if (j.has("explored")) L.explored = std::clamp(float(j["explored"].toDouble()), 0.0f, 1.0f);
    if (j.has("style")) {
        std::string s = j.getStr("style");
        L.style = s == "cells" ? VisibilityLook::Cells : s == "grid" ? VisibilityLook::Grid : s == "pattern" ? VisibilityLook::Pattern : VisibilityLook::Smooth;
    }
    if (j.has("softness")) L.softness = std::clamp(int(j["softness"].integer()), 0, 6);
    if (j.has("fade")) L.fade = std::clamp(float(j["fade"].toDouble()), 0.0f, 5.0f);
    if (j.has("noise")) L.noise = std::clamp(float(j["noise"].toDouble()), 0.0f, 1.0f);
    if (j.has("height")) L.height = float(j["height"].toDouble());
    if (j.has("pattern")) {
        const std::string p = j.getStr("pattern");
        L.pattern = p == "clouds" ? VisibilityLook::Clouds : p == "paper" ? VisibilityLook::Paper : p == "tactical" ? VisibilityLook::Tactical
                  : p == "pixel" ? VisibilityLook::Pixel : VisibilityLook::Flat;
    }
    if (j.has("patternScale")) L.patternScale = std::clamp(float(j["patternScale"].toDouble()), 0.05f, 64.0f);
    readColor(j["color2"], L.cover2);
    if (j.has("patternContrast")) L.patternContrast = std::clamp(float(j["patternContrast"].toDouble()), 0.0f, 1.0f);
    if (j["exploredColor"].size() >= 3) { readColor(j["exploredColor"], L.exploredColor); L.exploredColorSet = true; }
    if (const Json& e = j["edge"]; e.isObject()) {
        readColor(e["color"], L.edgeColor);
        if (e.has("strength")) L.edge = std::clamp(float(e["strength"].toDouble()), 0.0f, 1.0f);
        if (e.has("width")) L.edgeWidth = std::clamp(float(e["width"].toDouble()), 0.01f, 1.0f);
    } else if (e.isNumber()) L.edge = std::clamp(float(e.toDouble()), 0.0f, 1.0f);
    if (const Json& g = j["memoryGrade"]; g.isObject()) {   // remembered (explored) ground
        if (g.has("desaturate")) L.desaturate = std::clamp(float(g["desaturate"].toDouble()), 0.0f, 1.0f);
        if (g.has("darken")) L.darken = std::clamp(float(g["darken"].toDouble()), 0.0f, 1.0f);
        if (g.has("scanlines")) L.scanlines = std::clamp(float(g["scanlines"].toDouble()), 0.0f, 1.0f);
        readColor(g["tint"], L.gradeTint);
    }
    if (const Json& v = j["volume"]; v.type() == Json::Type::Bool) L.volume.enabled = v.boolean(false);
    else if (v.isObject()) {                                // 3D fog (PRISMA LocalFog), off by default
        auto num = [&](const char* k, float& out, float lo, float hi) {
            if (v.has(k) && v[k].isNumber()) out = std::clamp(float(v[k].toDouble()), lo, hi);
        };
        L.volume.enabled = v.getBool("enabled", true);
        if (v.has("style")) {
            const std::string st = v.getStr("style");
            if (st == "shroud") {                               // shroud defaults, explicit keys below override
                auto& V = L.volume;
                V.style = VisibilityLook::Volume::Shroud;
                V.height = 1.8f; V.density = 2.6f; V.explored = 0.45f; V.scale = 2.5f; V.coverage = 0.75f;
                V.softness = 0.4f; V.selfShadow = 0; V.ambient = 0.1f; V.edge = 0.5f;
                V.color[0] = 0.02f; V.color[1] = 0.025f; V.color[2] = 0.045f;
                V.wind[0] = 0.25f; V.wind[1] = 0.1f;
            } else L.volume.style = VisibilityLook::Volume::Clouds;
        }
        num("edge", L.volume.edge, 0.0f, 10.0f);
        num("height", L.volume.height, 0.2f, 1000.0f);
        num("density", L.volume.density, 0.0f, 100.0f);
        num("explored", L.volume.explored, 0.0f, 1.0f);
        num("scale", L.volume.scale, 0.1f, 1000.0f);
        num("coverage", L.volume.coverage, 0.0f, 1.0f);
        num("softness", L.volume.softness, 0.01f, 1.0f);
        num("selfShadow", L.volume.selfShadow, 0.0f, 1.0f);
        num("ambient", L.volume.ambient, 0.0f, 10.0f);
        readColor(v["color"], L.volume.color);
        if (const Json& w = v["wind"]; w.isArray() && w.size() >= 2)
            for (size_t i = 0; i < 2; ++i) L.volume.wind[i] = std::clamp(float(w[i].toDouble()), -1000.0f, 1000.0f);
    }
    if (const Json& m = j["memoryLook"]; m.isObject()) {   // ghosts of remembered objects
        readColor(m["tint"], L.memoryTint);
        if (m.has("opacity")) L.memoryOpacity = std::clamp(float(m["opacity"].toDouble()), 0.0f, 1.0f);
        if (m.has("desaturate")) L.memoryDesaturate = std::clamp(float(m["desaturate"].toDouble()), 0.0f, 1.0f);
    }
    const Json& g = j["grid"];
    if (g.isObject()) {
        std::string show = g.getStr("show", "fog");
        L.gridEverywhere = show == "all" || show == "always";
        L.gridAlpha = show == "none" ? 0.0f : std::clamp(float(g["alpha"].toDouble(0.12)), 0.0f, 1.0f);
        readColor(g["color"], L.gridColor);
    } else if (!g.isNull()) {
        L.gridAlpha = g.boolean(false) ? 0.12f : 0.0f;   // "grid": true
    }
}

// Box blur of radius r over a byte image (separable, integer: same result everywhere).
void boxBlur(std::vector<uint8_t>& img, std::vector<uint16_t>& tmp, int w, int h, int r) {
    if (r <= 0) return;
    tmp.assign(img.size(), 0);
    const int n = 2 * r + 1;
    for (int y = 0; y < h; ++y) {
        int sum = 0;
        const uint8_t* row = &img[size_t(y) * size_t(w)];
        for (int x = -r; x <= r; ++x) sum += row[std::clamp(x, 0, w - 1)];
        for (int x = 0; x < w; ++x) {
            tmp[size_t(y) * size_t(w) + size_t(x)] = uint16_t(sum);
            sum += row[std::min(x + r + 1, w - 1)] - row[std::max(x - r, 0)];
        }
    }
    for (int x = 0; x < w; ++x) {
        int sum = 0;
        for (int y = -r; y <= r; ++y) sum += tmp[size_t(std::clamp(y, 0, h - 1)) * size_t(w) + size_t(x)];
        for (int y = 0; y < h; ++y) {
            img[size_t(y) * size_t(w) + size_t(x)] = uint8_t((sum + n * n / 2) / (n * n));
            sum += tmp[size_t(std::min(y + r + 1, h - 1)) * size_t(w) + size_t(x)] - tmp[size_t(std::max(y - r, 0)) * size_t(w) + size_t(x)];
        }
    }
}
// Draped sheet: one vertex per cell corner at the highest neighbouring cell centre, so plateaus never poke
// through; coarser on big maps (the texture carries the detail). One more ring of vertices kFogOfWarMargin past
// every edge (at the edge's height) carries the fog on past the map, where the shader reads it as unexplored.
void sheetMesh(int w, int h, const std::function<float(float, float)>& height, float lift,
               std::vector<float>& v, std::vector<uint32_t>& idx) {
    const int step = std::max(1, std::max(w, h) / 256);
    const int cw = (w + step - 1) / step, ch = (h + step - 1) / step;
    const int nx = cw + 3, nz = ch + 3;                       // inner corners + one outer ring
    auto coord = [&](int i, int n, int size) {
        if (i == 0) return -kFogOfWarMargin;
        if (i == n - 1) return float(size) + kFogOfWarMargin;
        return float(std::min((i - 1) * step, size));
    };
    v.clear(); idx.clear();
    v.reserve(size_t(nx) * size_t(nz) * 3);
    for (int j = 0; j < nz; ++j)
        for (int i = 0; i < nx; ++i) {
            const float x = coord(i, nx, w), z = coord(j, nz, h);
            const float ex = std::clamp(x, 0.0f, float(w)), ez = std::clamp(z, 0.0f, float(h));
            float g = -1e9f;
            for (int dz = -1; dz <= 0; ++dz)
                for (int dx = -1; dx <= 0; ++dx) {
                    const float cx = std::clamp(ex + dx * float(step) + float(step) * 0.5f, 0.5f, float(w) - 0.5f);
                    const float cz = std::clamp(ez + dz * float(step) + float(step) * 0.5f, 0.5f, float(h) - 0.5f);
                    g = std::max(g, height(cx, cz));
                }
            v.push_back(x); v.push_back(g + lift); v.push_back(z);
        }
    idx.reserve(size_t(nx - 1) * size_t(nz - 1) * 6);
    for (int j = 0; j + 1 < nz; ++j)
        for (int i = 0; i + 1 < nx; ++i) {
            const uint32_t a = uint32_t(j * nx + i), b = a + 1, c = a + uint32_t(nx), d = c + 1;
            idx.insert(idx.end(), {a, c, d, a, d, b});
        }
}
} // namespace

FogStyleGpu packFogStyle(const VisibilityLook& L, double time, bool lowTier) {
    FogStyleGpu g{};
    auto put = [](float (&d)[4], const float (&c)[3], float a) { d[0] = c[0]; d[1] = c[1]; d[2] = c[2]; d[3] = a; };
    put(g.cover, L.color, L.unexplored);
    put(g.explored, L.exploredColorSet ? L.exploredColor : L.color, L.explored);
    put(g.edge, L.edgeColor, L.edge);
    // the legacy "pattern" style is the pixel dither over a flat cover
    int pattern = L.pattern == VisibilityLook::Flat && L.style == VisibilityLook::Pattern ? int(VisibilityLook::Pixel) : int(L.pattern);
    g.pattern[0] = float(pattern); g.pattern[1] = L.patternScale; g.pattern[2] = lowTier ? 0.0f : L.noise;
    g.pattern[3] = lowTier ? 0.0f : float(std::fmod(time, 10000.0));
    g.grade[0] = L.desaturate; g.grade[1] = L.darken; g.grade[2] = L.scanlines;
    g.grade[3] = L.style == VisibilityLook::Cells || L.style == VisibilityLook::Grid ? 1.0f : 0.0f;
    put(g.tint, L.gradeTint, L.edgeWidth);
    put(g.cover2, L.cover2, L.patternContrast);
    return g;
}

// Presets: complete looks to start from; any explicit key in the block overrides them.
bool applyFogPreset(VisibilityLook& L, const std::string& name) {
    auto rgb = [](float (&c)[3], int r, int g, int b) { c[0] = float(r) / 255; c[1] = float(g) / 255; c[2] = float(b) / 255; };
    L = VisibilityLook{};
    L.preset = name;
    if (name == "classic" || name.empty()) { L.preset = "classic"; return true; }
    if (name == "memory") {          // greyed, cold memory; live colour only in sight
        rgb(L.color, 6, 7, 10); L.unexplored = 0.95f; L.explored = 0.12f;
        rgb(L.exploredColor, 30, 36, 48); L.exploredColorSet = true;
        L.desaturate = 0.85f; L.darken = 0.2f; L.gradeTint[0] = 0.78f; L.gradeTint[1] = 0.86f; L.gradeTint[2] = 1.0f;
        L.memoryDesaturate = 0.9f; L.memoryOpacity = 0.8f;
        return true;
    }
    if (name == "clouds") {          // clouds over the unknown, haze over the remembered
        rgb(L.color, 214, 218, 228); L.unexplored = 1.0f; L.explored = 0.32f;
        rgb(L.exploredColor, 190, 198, 215); L.exploredColorSet = true;
        L.pattern = VisibilityLook::Clouds; rgb(L.cover2, 130, 138, 156); L.noise = 0.8f; L.softness = 3; L.fade = 0.6f;
        L.desaturate = 0.25f; L.gradeTint[0] = 0.92f; L.gradeTint[1] = 0.95f; L.gradeTint[2] = 1.0f;
        L.memoryTint[0] = 0.9f; L.memoryTint[1] = 0.92f; L.memoryTint[2] = 1.0f; L.memoryDesaturate = 0.4f;
        return true;
    }
    if (name == "paper") {           // parchment map with an ink edge, memory in sepia
        rgb(L.color, 220, 200, 155); L.unexplored = 1.0f; L.explored = 0.22f;
        rgb(L.exploredColor, 205, 185, 140); L.exploredColorSet = true;
        L.pattern = VisibilityLook::Paper; rgb(L.cover2, 120, 95, 60); L.noise = 0.45f; L.softness = 2;
        L.edge = 0.85f; rgb(L.edgeColor, 72, 46, 20); L.edgeWidth = 0.06f;
        L.desaturate = 1.0f; L.darken = 0.05f; L.gradeTint[0] = 1.0f; L.gradeTint[1] = 0.86f; L.gradeTint[2] = 0.62f;
        L.memoryTint[0] = 1.0f; L.memoryTint[1] = 0.9f; L.memoryTint[2] = 0.7f; L.memoryDesaturate = 1.0f;
        return true;
    }
    if (name == "tactical") {        // dark grid over the unknown, hologram memory, glowing sight rim
        rgb(L.color, 8, 16, 36); L.unexplored = 0.96f; L.explored = 0.2f;
        rgb(L.exploredColor, 6, 20, 40); L.exploredColorSet = true;
        L.pattern = VisibilityLook::Tactical; L.patternScale = 4; rgb(L.cover2, 40, 120, 180); L.patternContrast = 0.8f;
        L.edge = 0.7f; rgb(L.edgeColor, 40, 170, 240); L.edgeWidth = 0.05f;
        L.desaturate = 1.0f; L.darken = 0.1f; L.gradeTint[0] = 0.45f; L.gradeTint[1] = 0.9f; L.gradeTint[2] = 1.0f; L.scanlines = 0.25f;
        L.memoryTint[0] = 0.5f; L.memoryTint[1] = 0.9f; L.memoryTint[2] = 1.0f; L.memoryDesaturate = 1.0f; L.memoryOpacity = 0.75f;
        return true;
    }
    if (name == "pixel") {           // hard cells, dithered edges
        L.style = VisibilityLook::Cells; L.pattern = VisibilityLook::Pixel;
        rgb(L.color, 10, 8, 16); L.unexplored = 0.95f; L.explored = 0.55f; L.softness = 1;
        L.gridAlpha = 0.1f; rgb(L.gridColor, 0, 0, 0);
        L.desaturate = 0.3f;
        return true;
    }
    L.preset = "classic";
    return false;
}

VisibilityLook parseVisibilityLook(const Json& baseConfig, const Json& overrides) {
    VisibilityLook L;
    std::string preset = baseConfig.isObject() ? baseConfig.getStr("preset", "classic") : "classic";
    if (overrides.isObject() && overrides.has("preset")) preset = overrides.getStr("preset", preset);
    applyFogPreset(L, preset);
    apply(L, baseConfig);
    apply(L, overrides);
    return L;
}

bool VisibilityField::init(gfx::Device& dev) {
    if (dev_ && dev_ != &dev)
        throw std::logic_error("VisibilityField init: GPU device mismatch");
    if (ready()) return true;

    // These resources have never been published to a renderer. A failed
    // allocation can be destroyed immediately without waiting for old draws:
    // no in-flight frame can reference either temporary handle.
    gfx::ShaderHandle shader{};
    gfx::PipelineHandle pipe{};
    try {
        gfx::ShaderDesc sd;
        sd.glslVertex = kFogVS; sd.glslFragment = kFogFS.c_str(); sd.msl = kFogMSL.c_str();
        sd.textureSlots = 1; sd.uniformSlots = 1; sd.label = "fog of war";
        shader = dev.createShader(sd);
        if (!shader.valid()) return false;

        gfx::PipelineDesc pd;
        pd.shader = shader;
        pd.attrs[0] = {0, gfx::VertexFormat::Float3, 0};
        pd.attrCount = 1; pd.stride = 12;
        pd.indexType = gfx::IndexType::UInt32;
        pd.cull = gfx::CullMode::None;
        pd.blend = gfx::BlendMode::Alpha;
        pd.depthTest = true;
        pd.depthWrite = false;
        pd.label = "fog of war";
        pipe = dev.createPipeline(pd);
        if (!pipe.valid()) {
            // Clear the local owner before destruction; if a backend throws
            // on cleanup, the exception handler must not destroy twice.
            const auto failedShader=shader;
            shader={};
            dev.destroyShader(failedShader);
            return false;
        }
    } catch (...) {
        if (pipe.valid()) dev.destroyPipeline(pipe);
        if (shader.valid()) dev.destroyShader(shader);
        throw;
    }
    shader_ = shader;
    pipe_ = pipe;
    dev_ = &dev;
    return true;
}

bool VisibilityField::shutdownAfterGpuIdle() {
    if (!dev_) return true;
    if (!dev_->waitForResourceIdle()) return false;
    shutdown();
    return true;
}

void VisibilityField::shutdown() {
    if (!dev_) return;
    if(!retired_.completeForShutdown(*dev_))
        throw std::runtime_error("VisibilityField: GPU retirement idle proof failed");
    for (auto* b : {&vb_, &ib_}) if (b->valid()) { dev_->destroyBuffer(*b); *b = {}; }
    if (tex_.valid()) { dev_->destroyTexture(tex_); tex_ = {}; }
    if (pipe_.valid()) dev_->destroyPipeline(pipe_);
    if (shader_.valid()) dev_->destroyShader(shader_);
    pipe_ = {}; shader_ = {};
    dev_ = nullptr;
    w_ = h_ = 0;
    ++revision_;
}

void VisibilityField::build(gfx::Device& dev, int w, int h, const std::function<float(float, float)>& height) {
    if (!dev_ || w <= 0 || h <= 0) return;
    if (dev_ != &dev)
        throw std::logic_error("VisibilityField build: GPU device mismatch");
    std::vector<float> v;
    std::vector<uint32_t> idx;
    sheetMesh(w, h, height, look_.height, v, idx);
    // All CPU preparation happens before modifying the current published
    // view. The GPU handles below are private staging objects until commit.
    const bool resize=(w!=w_ || h!=h_ || !tex_.valid());
    std::vector<uint8_t> nextTarget,nextCur,nextField;
    if (resize) {
        nextTarget.assign(size_t(w)*size_t(h),0);
        nextCur=nextTarget;
        nextField=nextTarget;
    }
    gfx::BufferHandle nextVb{},nextIb{};
    gfx::TextureHandle nextTex{};
    try {
        gfx::BufferDesc vb; vb.size=v.size()*sizeof(float); vb.data=v.data(); vb.label="fog sheet";
        nextVb=dev.createBuffer(vb);
        if(!nextVb.valid())
            throw std::runtime_error("VisibilityField build: vertex buffer allocation failed");
        gfx::BufferDesc ib; ib.type=gfx::BufferType::Index;
        ib.size=idx.size()*sizeof(uint32_t); ib.data=idx.data(); ib.label="fog sheet idx";
        nextIb=dev.createBuffer(ib);
        if(!nextIb.valid())
            throw std::runtime_error("VisibilityField build: index buffer allocation failed");
        if (resize) {
            gfx::TextureDesc td;
            td.width=w; td.height=h; td.format=gfx::PixelFormat::R8;
            td.filter=gfx::Filter::Linear; td.data=nextField.data(); td.label="fog of war";
            nextTex=dev.createTexture(td);
            if(!nextTex.valid())
                throw std::runtime_error("VisibilityField build: field texture allocation failed");
        }
        // New staging handles were never submitted. Earlier camera passes
        // may still reference the *old* mesh and texture. A failed barrier
        // must preserve them, without publishing the replacement.
        if ((vb_.valid() || ib_.valid() || (resize && tex_.valid())) &&
            !dev.waitForResourceIdle())
            throw std::runtime_error("VisibilityField build: GPU idle barrier failed");
    } catch (...) {
        if(nextTex.valid())dev.destroyTexture(nextTex);
        if(nextIb.valid())dev.destroyBuffer(nextIb);
        if(nextVb.valid())dev.destroyBuffer(nextVb);
        throw;
    }
    if(vb_.valid())dev.destroyBuffer(vb_);
    if(ib_.valid())dev.destroyBuffer(ib_);
    vb_=nextVb;
    ib_=nextIb;
    indexCount_=uint32_t(idx.size());
    if(resize) {
        if(tex_.valid())dev.destroyTexture(tex_);
        tex_=nextTex;
        w_=w; h_=h;
        target_.swap(nextTarget);
        cur_.swap(nextCur);
        field_.swap(nextField);
        lastTime_=-1;
        dirty_=true;
        fading_=false;
    }
    ++revision_;
}


std::unique_ptr<VisibilityField::PreparedSheet> VisibilityField::prepareSheet(
        gfx::Device& dev,int w,int h,
        const std::function<float(float,float)>& height) {
    if(!dev_ || w<=0 || h<=0)return {};
    if(dev_!=&dev)
        throw std::logic_error("VisibilityField sheet staging: wrong device");
    auto next=std::make_unique<PreparedSheet>();
    next->owner_=this;
    next->dev_=&dev;
    next->revision_=revision_;
    next->width_=w;
    next->height_=h;
    next->resize_=(w!=w_ || h!=h_ || !tex_.valid());
    if(next->resize_) {
        next->target_.assign(size_t(w)*size_t(h),0);
        next->cur_=next->target_;
        next->field_=next->target_;
    }
    std::vector<float> vertices;
    std::vector<uint32_t> indices;
    sheetMesh(w,h,height,look_.height,vertices,indices);
    gfx::BufferDesc vb;
    vb.size=vertices.size()*sizeof(float);
    vb.data=vertices.data();
    vb.label="fog sheet staged";
    next->vb_=dev.createBuffer(vb);
    if(!next->vb_.valid())
        throw std::runtime_error("VisibilityField sheet: staged vertex buffer failed");
    gfx::BufferDesc ib;
    ib.type=gfx::BufferType::Index;
    ib.size=indices.size()*sizeof(uint32_t);
    ib.data=indices.data();
    ib.label="fog sheet indices staged";
    next->ib_=dev.createBuffer(ib);
    if(!next->ib_.valid())
        throw std::runtime_error("VisibilityField sheet: staged index buffer failed");
    next->indexCount_=uint32_t(indices.size());
    return next;
}

std::unique_ptr<VisibilityField::PreparedUpdate> VisibilityField::prepareUpdate(
        std::span<const uint8_t> vision,int w,int h,double time,
        const PreparedSheet* stagedSheet) {
    if(stagedSheet && (stagedSheet->owner_!=this ||
       stagedSheet->dev_!=dev_ || stagedSheet->revision_!=revision_ ||
       stagedSheet->width_!=w || stagedSheet->height_!=h))
        throw std::logic_error("VisibilityField: stale prepared sheet");
    const bool resize=stagedSheet && stagedSheet->resize_;
    const auto& sourceTarget=resize?stagedSheet->target_:target_;
    const auto& sourceCur=resize?stagedSheet->cur_:cur_;
    const auto& sourceField=resize?stagedSheet->field_:field_;
    const double sourceLast=resize?-1.0:lastTime_;
    const bool sourceDirty=resize?true:dirty_;
    const bool sourceFading=resize?false:fading_;
    if(!dev_ || w!=(stagedSheet?stagedSheet->width_:w_) ||
       h!=(stagedSheet?stagedSheet->height_:h_) ||
       vision.size()!=sourceTarget.size())
        return {};
    auto next=std::make_unique<PreparedUpdate>();
    next->owner_=this;
    next->dev_=dev_;
    next->revision_=revision_;
    next->lastTime_=time;
    // The common unchanged frame only advances its clock. Avoid copying
    // and reallocating the full CPU visibility field in that case.
    if(!sourceDirty && !sourceFading) {
        bool identical=true;
        for(size_t i=0;i<vision.size();++i) {
            const uint8_t target=vision[i]>=2?255:vision[i]==1?128:0;
            if(sourceTarget[i]!=target) {identical=false;break;}
        }
        if(identical) {
            next->unchangedOnly_=true;
            return next;
        }
    }
    next->target_=sourceTarget;
    next->cur_=sourceCur;
    next->field_=sourceField;
    next->tmp_=resize?std::vector<uint16_t>{}:tmp_;
    next->lastTime_=time;
    next->dirty_=sourceDirty;
    next->fading_=sourceFading;
    const float dt=sourceLast<0 ? 1e6f :
        float(std::max(0.0,time-sourceLast));
    bool changed=sourceDirty;
    for(size_t i=0;i<vision.size();++i) {
        const uint8_t t=vision[i]>=2?255:vision[i]==1?128:0;
        if(next->target_[i]!=t) {
            next->target_[i]=t;
            changed=true;
            next->fading_=true;
        }
    }
    if(next->fading_ || next->dirty_) {
        const int stepPx=look_.fade<=0?255:
            std::max(1,int(dt*255.0f/look_.fade));
        bool any=false;
        for(size_t i=0;i<next->cur_.size();++i) {
            int c=next->cur_[i],t=next->target_[i];
            if(c==t)continue;
            c=c<t?std::min(t,c+stepPx):std::max(t,c-stepPx);
            next->cur_[i]=uint8_t(c);
            any=any || c!=t;
            changed=true;
        }
        next->fading_=any;
    }
    next->changed_=changed;
    if(changed) {
        next->field_=next->cur_;
        if(look_.style==VisibilityLook::Smooth ||
           look_.style==VisibilityLook::Pattern) {
            if(blur_)blur_(next->field_,look_.softness);
            else boxBlur(next->field_,next->tmp_,w,h,look_.softness);
        }
        // Copy-on-write GPU texture generation. Never mutate a texture
        // referenced by an already queued primary or RT camera.
        gfx::TextureDesc td;
        td.width=w;td.height=h;
        td.format=gfx::PixelFormat::R8;
        td.filter=gfx::Filter::Linear;
        td.data=nullptr;
        td.label="fog of war staged";
        next->tex_=dev_->createTexture(td);
        if(!next->tex_.valid())
            throw std::runtime_error("VisibilityField: staged texture allocation failed");
        // An injected/real upload exception destroys only this private texture.
        dev_->updateTexture(next->tex_,0,0,w,h,next->field_.data(),w);
    }
    return next;
}

bool VisibilityField::commitPreparedUpdate(
        std::unique_ptr<PreparedUpdate> next) {
    if(!next || next->owner_!=this || next->dev_!=dev_ ||
       next->revision_!=revision_)
        throw std::logic_error("VisibilityField: stale prepared update");
    if(next->unchangedOnly_) {
        lastTime_=next->lastTime_;
        ++revision_;
        return false;
    }
    const bool changed=next->changed_;
    if(changed) {
        retired_.retireTexture(*dev_,tex_);
        tex_=std::exchange(next->tex_,gfx::TextureHandle{});
    }
    target_.swap(next->target_);
    cur_.swap(next->cur_);
    field_.swap(next->field_);
    tmp_.swap(next->tmp_);
    lastTime_=next->lastTime_;
    dirty_=false;
    fading_=next->fading_;
    ++revision_;
    return changed;
}

bool VisibilityField::commitPreparedSheet(
        std::unique_ptr<PreparedSheet> sheet) noexcept {
    if(!sheet)return false;
    // This path is ONLY for unchanged map dimensions. It must never
    // publish an RHI mesh with a texture of another size, nor mutate
    // the user's explored visibility field or fade clock.
    if(!dev_ || sheet->owner_!=this || sheet->dev_!=dev_ ||
       sheet->revision_!=revision_ || sheet->resize_ ||
       sheet->width_!=w_ || sheet->height_!=h_ || !tex_.valid())
        std::terminate();
    retired_.retireBuffer(*dev_,vb_);
    retired_.retireBuffer(*dev_,ib_);
    vb_=std::exchange(sheet->vb_,gfx::BufferHandle{});
    ib_=std::exchange(sheet->ib_,gfx::BufferHandle{});
    indexCount_=sheet->indexCount_;
    ++revision_;
    return true;
}

bool VisibilityField::commitPreparedFrame(
        std::unique_ptr<PreparedSheet> sheet,
        std::unique_ptr<PreparedUpdate> field) noexcept {
    if(!sheet) {
        if(!field)return false;
        try {return commitPreparedUpdate(std::move(field));}
        catch(...) {std::terminate();}
    }
    // All assertions happen before publishing any resource. No other thread
    // may mutate the owner between prepareAll and publish on the render thread.
    if(!dev_ || sheet->owner_!=this || sheet->dev_!=dev_ ||
       sheet->revision_!=revision_ || !field ||
       field->owner_!=this || field->dev_!=dev_ ||
       field->revision_!=revision_ ||
       (sheet->resize_ && (!field->changed_ || field->unchangedOnly_)))
        std::terminate();
    retired_.retireBuffer(*dev_,vb_);
    retired_.retireBuffer(*dev_,ib_);
    vb_=std::exchange(sheet->vb_,gfx::BufferHandle{});
    ib_=std::exchange(sheet->ib_,gfx::BufferHandle{});
    indexCount_=sheet->indexCount_;
    if(sheet->resize_) {
        // Commit the fresh map-sized CPU baseline without invalidating the
        // prepared field's source revision. The field publishes immediately
        // afterwards, including its matching resized R8 texture.
        w_=sheet->width_;
        h_=sheet->height_;
        target_.swap(sheet->target_);
        cur_.swap(sheet->cur_);
        field_.swap(sheet->field_);
        lastTime_=-1;
        dirty_=true;
        fading_=false;
    }
    try {return commitPreparedUpdate(std::move(field));}
    catch(...) {std::terminate();}
}

bool VisibilityField::update(std::span<const uint8_t> vision,int w,int h,double time) {
    auto candidate=prepareUpdate(vision,w,h,time);
    return candidate?commitPreparedUpdate(std::move(candidate)):false;
}

void VisibilityField::drawCandidate(PreparedSheet* sheet,PreparedUpdate* field,
        Renderer3D& r,double time,bool low,bool outsideOnly) {
    if((sheet && (sheet->owner_!=this || sheet->revision_!=revision_)) ||
       (field && (field->owner_!=this || field->revision_!=revision_)))
        throw std::logic_error("VisibilityField: stale candidate draw");
    const bool texture=field && field->tex_.valid();
    const auto exchange=[&]() noexcept {
        using std::swap;
        if(sheet){swap(vb_,sheet->vb_);swap(ib_,sheet->ib_);swap(indexCount_,sheet->indexCount_);
            swap(w_,sheet->width_);swap(h_,sheet->height_);}
        if(texture)swap(tex_,field->tex_);
    };
    exchange();try {draw(r,time,low,outsideOnly);}catch(...) {exchange();throw;}exchange();
}

void VisibilityField::draw(Renderer3D& r, double time, bool lowTier, bool outsideOnly) {
    if (!dev_ || !pipe_.valid() || !vb_.valid() || !tex_.valid() || !look_.show) return;
    Uniforms u{};
    std::memcpy(u.viewProj, r.viewProj().m, sizeof u.viewProj);
    u.color[0] = look_.color[0]; u.color[1] = look_.color[1]; u.color[2] = look_.color[2]; u.color[3] = look_.unexplored;
    // Low tier used to fall back to hard cells here, which turned every smooth preset into stairs on weak
    // GPUs; it keeps the smooth look now and only drops the cubic lookup (one bilinear tap instead of four).
    const int style = look_.style;
    u.p0[0] = look_.explored; u.p0[1] = float(w_); u.p0[2] = float(h_); u.p0[3] = float(style);
    u.grid[0] = look_.gridColor[0]; u.grid[1] = look_.gridColor[1]; u.grid[2] = look_.gridColor[2]; u.grid[3] = look_.gridAlpha;
    u.p1[0] = lowTier ? 0.0f : look_.noise; u.p1[1] = float(std::fmod(time, 10000.0)); u.p1[2] = look_.gridEverywhere ? 1.0f : 0.0f;
    u.p1[3] = lowTier ? 0.0f : 1.0f;   // cubic field lookup
    u.style = packFogStyle(look_, time, lowTier);
    u.p2[0] = outsideOnly ? 1.0f : 0.0f;
    gfx::PipelineHandle pipe = pipe_;
    gfx::BufferHandle vb = vb_, ib = ib_;
    gfx::TextureHandle tex = tex_;
    const uint32_t count = indexCount_;
    r.drawCustom([pipe, vb, ib, tex, count, u](gfx::Device& dev) {
        dev.setPipeline(pipe);
        dev.setUniforms(0, &u, sizeof u);
        dev.setTexture(0, tex);
        dev.setVertexBuffer(vb);
        dev.setIndexBuffer(ib);
        dev.drawIndexed(count, 0, 0);
    });
}

} // namespace aiverse::game
