// RT reflections, stage 5: denoiser compute kernels (Vulkan GLSL and Metal MSL from ONE body).
// Each kernel body is written once in a small common subset (GLSL type names, MSL gets
// `#define vec4 float4` ...; LOAD / LOADD / STORE macros; helpers start with DN_FN = `static` in MSL)
// and wrapped by dnGlsl() / dnMsl(). Metal: NOT COMPILED ON LINUX -- VERIFY ON A MAC (the device
// compiles the MSL at run time; failures are reported as "denoiser unavailable: <Metal error>").
//
// Bindings (gfx::VulkanComputeLayout::TextureResources): storage outputs out0..out3 = storage slots 0..3
// (Vulkan bindings 0..3, Metal texture(0..3)); sampled inputs in0..in7 = Vulkan sampled slots 0..7
// (bindings 4..11) = Metal texture(4..11) -- the pass binds Metal sampled slot k at 4 + k so storage and
// sampled textures never share a Metal index. Uniform block (DnU, std140, 304 bytes): Vulkan binding 16,
// Metal buffer(8).
//
// Images (reflection resolution unless noted; colours are PREMULTIPLIED by the confidence):
//   temporal : in0 reflection (rgb, a conf), in1 aux (hit distance, roughness, view distance, segments),
//              in2 surface G-buffer (scene size), in3 / in4 / in5 previous colour / moments / geometry
//              -> out0 colour (premultiplied rgb, conf), out1 moments (luma, luma^2, history length,
//              smoothed hit distance), out2 geometry (oct normal facing the camera, roughness, view
//              distance; w = 0: no reflection), out3 variance (x)
//   a-trous  : in0 colour, in1 variance, in2 geometry, in3 moments -> out0 colour, out1 variance
//   upsample : in0 colour (low), in1 geometry (low), in2 depth (scene, depth texture), in3 surface
//              G-buffer (scene) -> out0 colour at scene size (premultiplied)
#pragma once

#include <string>

namespace aiverse::render::rtdn {

// std140 block mirrored by `DnU` below (3 mat4 + 7 vec4 = 304 bytes).
struct Uniforms {
    float invViewProj[16];      // current
    float prevViewProj[16];     // previous frame
    float prevInvViewProj[16];  // previous frame
    float eye[4];               // xyz camera, w = flip (1: texel row 0 = screen top, Metal)
    float prevEye[4];           // xyz previous camera, w = history valid
    float size[4];              // reflection w, h, scene w, h
    float p0[4];                // zeroToOne, history frames (max length), firefly clamp (0 = off), temporal on
    float p1[4];                // a-trous step, maxRoughness, mirror roughness, max radius (reflection px)
    float p2[4];                // sigma luminance, normal power, plane tolerance scale, sigma roughness
    float p3[4];                // variance clip gamma, -, -, -
};
static_assert(sizeof(Uniforms) == 304, "denoiser uniforms are std140 304 bytes");

#if defined(__EMSCRIPTEN__)
inline const char* kDnBlock = "";
inline const char* kDnHelpers = "";
inline const char* kDnTemporal = "";
inline const char* kDnAtrous = "";
inline const char* kDnUpsample = "";
#else
inline const char* kDnBlock = R"(
struct DnU {
    mat4 invViewProj; mat4 prevViewProj; mat4 prevInvViewProj;
    vec4 eye; vec4 prevEye; vec4 size; vec4 p0; vec4 p1; vec4 p2; vec4 p3;
};
)";

// Helpers (values only; no texture or uniform access, so they are identical in GLSL and MSL).
inline const char* kDnHelpers = R"(
DN_FN vec3 dnOct(vec2 e) {
    vec3 n = vec3(e, 1.0 - abs(e.x) - abs(e.y));
    float t = max(-n.z, 0.0);
    n.x += n.x >= 0.0 ? -t : t;
    n.y += n.y >= 0.0 ? -t : t;
    return normalize(n);
}
DN_FN vec2 dnOctEncode(vec3 n) {
    n /= max(abs(n.x) + abs(n.y) + abs(n.z), 1e-6);
    vec2 e = n.xy;
    if (n.z < 0.0) {
        e = vec2((1.0 - abs(n.y)) * (n.x >= 0.0 ? 1.0 : -1.0), (1.0 - abs(n.x)) * (n.y >= 0.0 ? 1.0 : -1.0));
    }
    return e;
}
DN_FN float dnLuma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
DN_FN vec3 dnYCoCg(vec3 c) {
    return vec3(0.25 * c.r + 0.5 * c.g + 0.25 * c.b, 0.5 * c.r - 0.5 * c.b, -0.25 * c.r + 0.5 * c.g - 0.25 * c.b);
}
DN_FN vec3 dnRgb(vec3 y) { return vec3(y.x + y.y - y.z, y.x + y.z, y.x - y.y - y.z); }
// Clip h towards the box centre c (half extents e): Playdead / INSIDE clip_aabb.
DN_FN vec3 dnClip(vec3 h, vec3 c, vec3 e) {
    vec3 d = h - c;
    vec3 u = abs(d) / max(e, vec3(1e-5));
    float m = max(u.x, max(u.y, u.z));
    return m > 1.0 ? c + d / m : h;
}
// Scene texel fp (row 0 = first row of the image) -> unit view ray from eye (perspective views).
DN_FN vec3 dnRay(ivec2 fp, vec2 full, mat4 ivp, vec3 eye, float flip, float zeroToOne) {
    vec2 sp = (vec2(fp) + vec2(0.5)) / full;
    if (flip > 0.5) sp.y = 1.0 - sp.y;
    vec4 h = ivp * vec4(sp * 2.0 - vec2(1.0), zeroToOne > 0.5 ? 0.5 : 0.0, 1.0);
    return normalize(h.xyz / h.w - eye);
}
// Reflection texel -> its source scene texel (same mapping as the RT kernel).
DN_FN ivec2 dnSource(ivec2 p, vec2 low, vec2 full) {
    return clamp(ivec2((vec2(p) + vec2(0.5)) * full / low), ivec2(0), ivec2(full) - ivec2(1));
}
// Scene pixel coordinate X (pixel units, centre = +0.5) -> continuous reflection texel coordinate
// (exact inverse of dnSource for integer ratios).
DN_FN vec2 dnLowCoord(vec2 X, vec2 low, vec2 full) {
    vec2 r = full / low;
    return (X - vec2(0.5) - floor(r * 0.5)) / r;
}
DN_FN float dnB3(int i) { return i == 0 ? 0.375 : ((i == 1 || i == -1) ? 0.25 : 0.0625); }
)";

// ---- temporal accumulation (reflection resolution)
inline const char* kDnTemporal = R"(
    ivec2 low = ivec2(cb.size.xy);
    if (p.x >= low.x || p.y >= low.y) return;
    vec2 lowS = cb.size.xy, fullS = cb.size.zw;
    vec4 zero = vec4(0.0);
    vec4 aux = LOAD(1, p);
    if (aux.z <= 0.0) { STORE(0, p, zero); STORE(1, p, zero); STORE(2, p, zero); STORE(3, p, zero); return; }
    float rough = aux.y, vd = aux.z;
    ivec2 fp = dnSource(p, lowS, fullS);
    vec3 dir = dnRay(fp, fullS, cb.invViewProj, cb.eye.xyz, cb.eye.w, cb.p0.x);
    vec3 P = cb.eye.xyz + dir * vd;
    vec3 N = dnOct(LOAD(2, fp).xy);
    if (dot(N, dir) > 0.0) N = -N;
    // Neighbourhood (8 neighbours) of the current premultiplied samples, YCoCg moments.
    vec3 m1 = vec3(0.0), m2 = vec3(0.0);
    float aMin = 1.0, aMax = 0.0, lSum8 = 0.0, n8 = 0.0, lSum = 0.0, lSq = 0.0, hdSum = 0.0, hdN = 0.0;
    float lTop1 = 0.0, lTop2 = 0.0;   // the two brightest neighbours (firefly clamp)
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            if (x == 0 && y == 0) continue;
            ivec2 q = clamp(p + ivec2(x, y), ivec2(0), low - ivec2(1));
            vec4 aq = LOAD(1, q);
            if (aq.z <= 0.0) continue;
            if (aq.x > 0.0) { hdSum += aq.x; hdN += 1.0; }
            vec4 c = LOAD(0, q);
            vec3 pc = c.rgb * c.a;
            vec3 ycc = dnYCoCg(pc);
            m1 += ycc; m2 += ycc * ycc;
            aMin = min(aMin, c.a); aMax = max(aMax, c.a);
            float l = dnLuma(pc);
            lSum8 += l; n8 += 1.0; lSq += l * l;
            if (l > lTop1) { lTop2 = lTop1; lTop1 = l; } else if (l > lTop2) { lTop2 = l; }
        }
    }
    vec4 cur = LOAD(0, p);
    cur.rgb *= cur.a;
    float lc = dnLuma(cur.rgb);
    // Firefly clamp: the centre at most fireflyClamp x the mean luminance of its neighbours -- or the second
    // brightest neighbour when that is higher: a thin bright source (an LED strip in a rough floor) continues
    // through at least two neighbours and is kept whole, only an isolated sample is a firefly. Clamping the strip
    // against a mostly dark 3x3 mean cut it texel by texel into zigzags (rt/fixes-m3, museum Hall4-Mirror).
    bool mirror = rough < cb.p1.z;   // mirror rays are exact (no noise): no clamp, no accumulation
    if (cb.p0.z > 0.0 && n8 > 0.0 && !mirror) {
        float limit = max(cb.p0.z * lSum8 / n8, lTop2) + 1e-4;
        if (lc > limit) { cur.rgb *= limit / lc; lc = limit; }
    }
    vec3 yc = dnYCoCg(cur.rgb);
    m1 += yc; m2 += yc * yc;
    aMin = min(aMin, cur.a); aMax = max(aMax, cur.a);
    float n = n8 + 1.0;
    lSum = lSum8 + lc; lSq += lc * lc;
    vec3 mu = m1 / n;
    vec3 sig = sqrt(max(m2 / n - mu * mu, vec3(0.0)));
    float lMean = lSum / n;
    float spatialVar = max(lSq / n - lMean * lMean, 0.0);
    // History: surface reprojection (k = 0) and virtual-point reprojection (k = 1, the reflected image
    // point behind the reflector at the hit distance -- what a mirror reflection moves like).
    vec2 r = fullS / lowS;
    float pixWorld = length(dnRay(fp + ivec2(1, 0), fullS, cb.invViewProj, cb.eye.xyz, cb.eye.w, cb.p0.x) - dir) * vd * r.x;
    float planeTol = 0.01 + 0.01 * vd;
    // Hit distance for the virtual point: 3x3 mean of the traced hit distances (one noisy ray per texel
    // would scatter the reprojection); 0 = no hit around (SSR-only / misses): surface reprojection only.
    if (aux.x > 0.0) { hdSum += aux.x; hdN += 1.0; }
    float hd = hdN > 0.0 ? hdSum / hdN : 0.0;
    bool useVirtual = hd > 0.0 && rough < 0.7;
    vec4 hs = zero, hms = zero, hv = zero, hmv = zero;
    bool sOk = false, vOk = false;
    if (cb.prevEye.w > 0.5 && cb.p0.w > 0.5) {
        for (int k = 0; k < 2; k++) {
            if (k == 1 && !useVirtual) break;
            vec3 X = k == 0 ? P : P + dir * hd;
            vec4 clip = cb.prevViewProj * vec4(X, 1.0);
            if (clip.w <= 1e-5) continue;
            vec2 uv = clip.xy / clip.w * 0.5 + vec2(0.5);
            if (cb.eye.w > 0.5) uv.y = 1.0 - uv.y;
            if (uv.x < 0.0 || uv.y < 0.0 || uv.x > 1.0 || uv.y > 1.0) continue;
            vec2 q = dnLowCoord(uv * fullS, lowS, fullS);
            vec2 qf = floor(q);
            vec2 fr = q - qf;
            ivec2 q0 = ivec2(qf);
            vec4 accC = zero, accM = zero;
            float accW = 0.0;
            for (int j = 0; j <= 1; j++) {
                for (int i = 0; i <= 1; i++) {
                    ivec2 t = q0 + ivec2(i, j);
                    if (t.x < 0 || t.y < 0 || t.x >= low.x || t.y >= low.y) continue;
                    float bw = (i == 0 ? 1.0 - fr.x : fr.x) * (j == 0 ? 1.0 - fr.y : fr.y);
                    if (bw <= 1e-4) continue;
                    vec4 pg = LOAD(5, t);
                    if (pg.w <= 0.0) continue;                                   // no reflection there
                    if (dot(dnOct(pg.xy), N) < 0.9) continue;                    // normal
                    if (abs(pg.z - rough) > 0.1) continue;                       // roughness (material)
                    vec3 Pq = cb.prevEye.xyz + dnRay(dnSource(t, lowS, fullS), fullS, cb.prevInvViewProj, cb.prevEye.xyz,
                                                      cb.eye.w, cb.p0.x) * pg.w;
                    if (abs(dot(Pq - P, N)) > planeTol) continue;               // other surface / disocclusion
                    if (k == 0 && length(Pq - P) > 3.0 * pixWorld + planeTol) continue;   // same point
                    accC += bw * LOAD(3, t);
                    accM += bw * LOAD(4, t);
                    accW += bw;
                }
            }
            if (accW < 0.05) continue;
            if (k == 0) { hs = accC / accW; hms = accM / accW; sOk = true; }
            else { hv = accC / accW; hmv = accM / accW; vOk = true; }
        }
    }
    vec4 outC = cur;
    vec4 outM = vec4(lc, lc * lc, 1.0, hd);
    if (sOk || vOk) {
        // Virtual point first (it is where the reflected image moves); the surface history takes over only
        // on very rough surfaces, where the lobe spans so much that the surface motion dominates.
        float vw = vOk ? (sOk ? 1.0 - smoothstep(0.5, 0.7, rough) : 1.0) : 0.0;
        vec4 hc = mix(hs, hv, vw);
        vec4 hm = mix(hms, hmv, vw);
        // Mirrors: no history (their rays carry no noise, a history would only lag); near-mirrors short ones.
        float maxLen = mirror ? 1.0 : max(1.0, mix(min(4.0, cb.p0.y), cb.p0.y, smoothstep(cb.p1.z, 0.2, rough)));
        float len = min(hm.z + 1.0, maxLen);
        // Variance clipping in YCoCg (box mean +- gamma sigma), confidence clamped to the neighbourhood.
        vec3 hy = dnClip(dnYCoCg(hc.rgb), mu, sig * cb.p3.x + vec3(1e-4));
        hc.rgb = dnRgb(hy);
        hc.a = clamp(hc.a, aMin, aMax);
        float alpha = 1.0 / len;
        outC = mix(hc, cur, alpha);
        float alphaM = max(alpha, 0.1);
        outM.xy = mix(hm.xy, vec2(lc, lc * lc), alphaM);
        outM.z = len;
        outM.w = hd > 0.0 ? (hm.w > 0.0 ? mix(hm.w, hd, alphaM) : hd) : hm.w;
    }
    float var = outM.z < 4.0 ? spatialVar : max(outM.y - outM.x * outM.x, 0.0);
    STORE(0, p, max(outC, zero));
    STORE(1, p, outM);
    STORE(2, p, vec4(dnOctEncode(N), rough, vd));
    STORE(3, p, vec4(var, 0.0, 0.0, 0.0));
)";

// ---- one a-trous iteration (SVGF-like, step = 2^i). Edge-stopping on the reflector plane distance,
// normal, roughness and luminance (variance); spatial falloff limited to the GGX lobe footprint on
// screen (roughness and hit distance); mirrors (roughness below the mirror threshold) pass through.
inline const char* kDnAtrous = R"(
    ivec2 low = ivec2(cb.size.xy);
    if (p.x >= low.x || p.y >= low.y) return;
    vec2 lowS = cb.size.xy, fullS = cb.size.zw;
    vec4 c = LOAD(0, p);
    vec4 vv = LOAD(1, p);
    vec4 g = LOAD(2, p);
    if (g.w <= 0.0 || g.z < cb.p1.z) { STORE(0, p, c); STORE(1, p, vv); return; }
    float rough = g.z, vd = g.w;
    vec3 N = dnOct(g.xy);
    ivec2 fp = dnSource(p, lowS, fullS);
    vec3 dir = dnRay(fp, fullS, cb.invViewProj, cb.eye.xyz, cb.eye.w, cb.p0.x);
    vec3 P = cb.eye.xyz + dir * vd;
    vec4 mo = LOAD(3, p);
    float hd = mo.w > 0.0 ? mo.w : 0.5 * vd;
    // GGX lobe footprint: tan(half angle) ~ alpha / sqrt(1 - alpha^2), alpha = roughness^2, seen at the
    // reflector from the view distance, in reflection pixels.
    float pixAng = length(dnRay(fp + ivec2(1, 0), fullS, cb.invViewProj, cb.eye.xyz, cb.eye.w, cb.p0.x) - dir) * (fullS.x / lowS.x);
    float a = rough * rough;
    float lobe = a / sqrt(max(1.0 - a * a, 0.01));
    float radius = hd * lobe / max(vd * pixAng, 1e-6);
    radius = max(radius, mo.z < 4.0 ? 3.0 : 1.0);   // short history: wider (SVGF disocclusion blur)
    radius = min(radius, cb.p1.w);
    float stepPx = cb.p1.x;
    if (stepPx > radius) { STORE(0, p, c); STORE(1, p, vv); return; }
    float gv = 0.0;
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            ivec2 q = clamp(p + ivec2(x, y), ivec2(0), low - ivec2(1));
            gv += (x == 0 ? 0.5 : 0.25) * (y == 0 ? 0.5 : 0.25) * LOAD(1, q).x;
        }
    }
    float lc = dnLuma(c.rgb);
    float sigL = cb.p2.x * sqrt(max(gv, 0.0)) + 1e-4;
    float planeTol = cb.p2.z * (0.01 + 0.01 * vd);
    float inv2r2 = 1.0 / (2.0 * radius * radius);
    int stepI = int(stepPx + 0.5);
    vec4 sum = zeroVec4();
    float wsum = 0.0, vsum = 0.0;
    for (int j = -2; j <= 2; j++) {
        for (int i = -2; i <= 2; i++) {
            ivec2 q = p + ivec2(i, j) * stepI;
            if (q.x < 0 || q.y < 0 || q.x >= low.x || q.y >= low.y) continue;
            vec4 gq = LOAD(2, q);
            if (gq.w <= 0.0) continue;
            vec4 cq = LOAD(0, q);
            float w = dnB3(i) * dnB3(j);
            if (i != 0 || j != 0) {
                vec3 Pq = cb.eye.xyz + dnRay(dnSource(q, lowS, fullS), fullS, cb.invViewProj, cb.eye.xyz, cb.eye.w, cb.p0.x) * gq.w;
                float d2 = float(i * i + j * j) * stepPx * stepPx;
                w *= exp(-d2 * inv2r2);
                w *= pow(max(dot(N, dnOct(gq.xy)), 0.0), cb.p2.y);
                w *= exp(-abs(dot(Pq - P, N)) / planeTol);
                w *= exp(-abs(gq.z - rough) / cb.p2.w);
                w *= exp(-abs(dnLuma(cq.rgb) - lc) / sigL);
            }
            sum += w * cq;
            wsum += w;
            vsum += w * w * LOAD(1, q).x;
        }
    }
    STORE(0, p, sum / max(wsum, 1e-6));
    STORE(1, p, vec4(vsum / max(wsum * wsum, 1e-12), 0.0, 0.0, 0.0));
)";

// ---- reflection resolution -> scene resolution, weighted by bilinear x reflector plane x normal x roughness
// similarity (2x2), 3x3 similarity-only fallback at silhouettes.
inline const char* kDnUpsample = R"(
    ivec2 full = ivec2(cb.size.zw);
    if (p.x >= full.x || p.y >= full.y) return;
    vec2 lowS = cb.size.xy, fullS = cb.size.zw;
    ivec2 low = ivec2(lowS);
    vec4 zero = vec4(0.0);
    float d = LOADD(2, p);
    vec4 g = LOAD(3, p);
    float rough = g.z;
    if (d >= 0.99999 || rough <= 0.02 || rough > cb.p1.y) { STORE(0, p, zero); return; }
    vec2 sp = (vec2(p) + vec2(0.5)) / fullS;
    if (cb.eye.w > 0.5) sp.y = 1.0 - sp.y;
    float z = cb.p0.x > 0.5 ? d : d * 2.0 - 1.0;
    vec4 h4 = cb.invViewProj * vec4(sp * 2.0 - vec2(1.0), z, 1.0);
    vec3 P = h4.xyz / h4.w;
    float vd = length(P - cb.eye.xyz);
    vec3 N = dnOct(g.xy);
    if (dot(N, cb.eye.xyz - P) < 0.0) N = -N;
    float planeTol = 0.01 + 0.01 * vd;
    vec2 q = dnLowCoord(vec2(p) + vec2(0.5), lowS, fullS);
    vec2 qf = floor(q);
    vec2 fr = q - qf;
    ivec2 q0 = ivec2(qf);
    vec4 acc = zero;
    float wsum = 0.0;
    vec4 best = zero;
    float bestW = 0.0;
    for (int j = -1; j <= 2; j++) {
        for (int i = -1; i <= 2; i++) {
            ivec2 t = clamp(q0 + ivec2(i, j), ivec2(0), low - ivec2(1));
            vec4 gq = LOAD(1, t);
            if (gq.w <= 0.0) continue;
            vec3 Pq = cb.eye.xyz + dnRay(dnSource(t, lowS, fullS), fullS, cb.invViewProj, cb.eye.xyz, cb.eye.w, cb.p0.x) * gq.w;
            float sim = exp(-abs(dot(Pq - P, N)) / planeTol) * pow(max(dot(N, dnOct(gq.xy)), 0.0), 16.0) *
                        exp(-abs(gq.z - rough) / 0.1);
            vec4 c = LOAD(0, t);
            bool inner = i >= 0 && i <= 1 && j >= 0 && j <= 1;
            if (inner) {
                float bw = (i == 0 ? 1.0 - fr.x : fr.x) * (j == 0 ? 1.0 - fr.y : fr.y);
                acc += c * bw * sim;
                wsum += bw * sim;
            }
            if (sim > bestW) { bestW = sim; best = c; }
        }
    }
    vec4 o = wsum > 0.05 ? acc / wsum : (bestW > 0.05 ? best : zero);
    STORE(0, p, o);
)";

#endif

struct KernelIo { int inputs = 0, outputs = 0, depthInput = -1; };

#if defined(__EMSCRIPTEN__)
inline std::string dnGlsl(const char*, KernelIo) { return {}; }
inline std::string dnMsl(const char*, KernelIo) { return {}; }
#else
inline std::string dnGlsl(const char* body, KernelIo io) {
    std::string s = "layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;\n";
    for (int k = 0; k < io.outputs; ++k)
        s += "layout(set = 0, binding = " + std::to_string(k) + ", rgba16f) uniform writeonly image2D out" + std::to_string(k) + ";\n";
    for (int k = 0; k < io.inputs; ++k)
        s += "layout(set = 0, binding = " + std::to_string(4 + k) + ") uniform sampler2D in" + std::to_string(k) + ";\n";
    s += "#define DN_FN\n#define LOAD(k, q) texelFetch(in##k, q, 0)\n#define LOADD(k, q) texelFetch(in##k, q, 0).r\n"
         "#define STORE(k, q, v) imageStore(out##k, q, v)\n";
    s += std::string("layout(set = 0, binding = 16, std140) uniform DnUBlock {\n"
                     "    mat4 invViewProj; mat4 prevViewProj; mat4 prevInvViewProj;\n"
                     "    vec4 eye; vec4 prevEye; vec4 size; vec4 p0; vec4 p1; vec4 p2; vec4 p3;\n} cb;\n");
    s += kDnHelpers;
    s += "DN_FN vec4 zeroVec4() { return vec4(0.0); }\n";
    s += "void main() {\n    ivec2 p = ivec2(gl_GlobalInvocationID.xy);\n";
    s += body;
    s += "}\n";
    return s;
}

inline std::string dnMsl(const char* body, KernelIo io) {
    std::string s = "#include <metal_stdlib>\nusing namespace metal;\n"
                    "#define vec2 float2\n#define vec3 float3\n#define vec4 float4\n#define ivec2 int2\n#define mat4 float4x4\n"
                    "#define DN_FN static\n#define LOAD(k, q) in##k.read(uint2(q))\n#define LOADD(k, q) in##k.read(uint2(q))\n"
                    "#define STORE(k, q, v) out##k.write(v, uint2(q))\n";
    s += kDnBlock;
    s += kDnHelpers;
    s += "DN_FN vec4 zeroVec4() { return vec4(0.0); }\n";
    s += "kernel void cs_main(";
    for (int k = 0; k < io.outputs; ++k)
        s += "texture2d<float, access::write> out" + std::to_string(k) + " [[texture(" + std::to_string(k) + ")]],\n    ";
    for (int k = 0; k < io.inputs; ++k)
        s += std::string(k == io.depthInput ? "depth2d<float> in" : "texture2d<float> in") + std::to_string(k) +
             " [[texture(" + std::to_string(4 + k) + ")]],\n    ";
    s += "constant DnU& cb [[buffer(8)]],\n    uint2 gid [[thread_position_in_grid]]) {\n    ivec2 p = ivec2(gid);\n";
    s += body;
    s += "}\n";
    return s;
}

#endif

constexpr KernelIo kTemporalIo{6, 4, -1}, kAtrousIo{4, 2, -1}, kUpsampleIo{4, 1, 2};

} // namespace aiverse::render::rtdn
