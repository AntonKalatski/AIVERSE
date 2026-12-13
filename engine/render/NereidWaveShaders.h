// NEREID wave model shared by every water surface: the plane water in the lit shader (Shaders.h) and the
// sea of cube-sphere planets (GamePlanetShaders.h, sampled triplanar on the sphere). GLSL and MSL twins.
#pragma once
#include "engine/gfx/MetalShaderSource.h"

// Same body-local phase in both backends. Rotate the wave vector with the body.
// Packed wave: xyz = turns along each axis, w = fractional time in turns.
#define AIVERSE_NEREID_SWELL(V3,V4) \
    "float nereidSwell(" V3 " up, " V4 " wave, float amplitude) {\n" \
    "    return amplitude == 0.0 ? 0.0 : amplitude * sin(6.28318530718 * (wave.w + dot(wave.xyz, up)));\n" \
    "}\n" \
    V3 " nereidSwellNormal(" V3 " n, " V3 " up, " V4 " wave, float amplitude, float radius) {\n" \
    "    if (amplitude == 0.0) return n;\n" \
    "    float along = dot(wave.xyz, up);\n" \
    "    float slope = 6.28318530718 * amplitude * cos(6.28318530718 * (wave.w + along));\n" \
    "    return normalize(n - (wave.xyz - up * along) * (slope / max(radius, 0.001)));\n" \
    "}\n"

#define AIVERSE_GLSL_NEREID_WAVE_TABLE \
    "    const vec4 wv[6] = vec4[6](vec4(0.951,0.309,0.61,0.060),vec4(-0.454,0.891,0.97,0.045),vec4(0.588,-0.809,1.63,0.036),vec4(-0.978,-0.208,2.71,0.026),vec4(0.139,0.990,4.37,0.018),vec4(0.743,0.669,6.91,0.012));\n"

#define AIVERSE_GLSL_NEREID_PHASE_WARP \
    "    float phaseWarp=0.65*sin(p.x*0.37+sin(p.y*0.29))+0.4*sin(p.y*0.53-p.x*0.19);\n"

#define AIVERSE_GLSL_NEREID_GRADIENT_NOISE \
    "    vec2 q=p*.9+vec2(intrinsicTime*.11,-intrinsicTime*.07);\n" \
    "    if(tagged)q+=vec2(sin(p.y*.37+p.x*.17),cos(p.x*.43-p.y*.23))*1.7;\n" \
    "    vec2 qi=floor(q),qf=fract(q),qu=qf*qf*(3.0-2.0*qf);\n" \
    "    float h00=fract(sin(dot(qi,vec2(127.1,311.7)))*43758.5),h10=fract(sin(dot(qi+vec2(1,0),vec2(127.1,311.7)))*43758.5);\n" \
    "    float h01=fract(sin(dot(qi+vec2(0,1),vec2(127.1,311.7)))*43758.5),h11=fract(sin(dot(qi+vec2(1,1),vec2(127.1,311.7)))*43758.5);\n" \
    "    vec2 dn=vec2(mix(h10-h00,h11-h01,qu.y),mix(h01-h00,h11-h10,qu.x))*6.0*qf*(1.0-qf);\n"

#define AIVERSE_GLSL_NEREID_WAVES \
    "float nereidNoise(vec2 p) {\n" \
    "    vec2 i=floor(p),f=fract(p); f=f*f*(3.0-2.0*f);\n" \
    "    float a=fract(sin(dot(i,vec2(127.1,311.7)))*43758.5453);\n" \
    "    float b=fract(sin(dot(i+vec2(1,0),vec2(127.1,311.7)))*43758.5453);\n" \
    "    float c=fract(sin(dot(i+vec2(0,1),vec2(127.1,311.7)))*43758.5453);\n" \
    "    float d=fract(sin(dot(i+vec2(1,1),vec2(127.1,311.7)))*43758.5453);\n" \
    "    return mix(mix(a,b,f.x),mix(c,d,f.x),f.y);\n" \
    "}\n" \
    "vec2 nereidWaveGradient(vec2 p,float intrinsicTime,bool tagged) {\n" \
    AIVERSE_GLSL_NEREID_PHASE_WARP \
    AIVERSE_GLSL_NEREID_WAVE_TABLE \
    "    vec2 g=vec2(0.0);\n" \
    "    #define NEREID_TERM(i) { float ph=dot(p,wv[i].xy)*wv[i].z+intrinsicTime*sqrt(wv[i].z)*1.3+(tagged?phaseWarp:0.0); g+=wv[i].xy*(wv[i].z*wv[i].w*cos(ph)); }\n" \
    "#ifdef AIVERSE_MOBILE_SINGLE_COMPARE\n" \
    "    // Constant subscripts let GLES fold each frequency and direction.\n" \
    "    NEREID_TERM(0) NEREID_TERM(1) NEREID_TERM(2)\n" \
    "    NEREID_TERM(3) NEREID_TERM(4) NEREID_TERM(5)\n" \
    "#else\n" \
    "    for(int i=0;i<6;++i) NEREID_TERM(i)\n" \
    "#endif\n" \
    "    #undef NEREID_TERM\n" \
    AIVERSE_GLSL_NEREID_GRADIENT_NOISE \
    "    return g+dn*.09;\n" \
    "}\n" \
    "float nereidMacroPatch(vec2 p,float intrinsicTime) {\n" \
    "    vec2 m=p*.021+vec2(intrinsicTime*.004,0.0);\n" \
    "    return .5+.5*sin(m.x*2.3+sin(m.y*1.7)*2.1)*sin(m.y*1.9+sin(m.x*1.3)*1.7);\n" \
    "}\n" \
    "// NEREID waves on a sphere: the plane wave model sampled triplanar in body-local coordinates\n" \
    "// (q: point relative to the body centre, up: unit surface direction, fade: distance fade of the detail).\n" \
    "vec3 nereidSphereNormal(vec3 q, vec3 up, float t, float fade) {\n" \
    "    vec3 w = pow(abs(up), vec3(4.0)); w /= (w.x + w.y + w.z);\n" \
    "    vec2 gx = nereidWaveGradient(q.zy, t, true), gy = nereidWaveGradient(q.xz, t, true), gz = nereidWaveGradient(q.xy, t, true);\n" \
    "    vec3 g = vec3(0.0, gx.y, gx.x) * w.x + vec3(gy.x, 0.0, gy.y) * w.y + vec3(gz.x, gz.y, 0.0) * w.z;\n" \
    "    g -= up * dot(g, up);\n" \
    "    return normalize(up - g * fade);\n" \
    "}\n" \
    "float nereidSpherePatch(vec3 q, vec3 up, float t) {\n" \
    "    vec3 w = pow(abs(up), vec3(4.0)); w /= (w.x + w.y + w.z);\n" \
    "    return nereidMacroPatch(q.zy, t) * w.x + nereidMacroPatch(q.xz, t) * w.y + nereidMacroPatch(q.xy, t) * w.z;\n" \
    "}\n" \
    "float nereidSphereFoam(vec3 q, vec3 up, float t) {\n" \
    "    vec3 w = abs(up); w /= (w.x + w.y + w.z);\n" \
    "    vec2 drift = vec2(t * .21, -t * .17);\n" \
    "    return nereidNoise(q.zy * 2.3 + drift) * w.x + nereidNoise(q.xz * 2.3 + drift) * w.y + nereidNoise(q.xy * 2.3 + drift) * w.z;\n" \
    "}\n"

#define AIVERSE_GLSL_NEREID_WAVE_LOD_FUNCTIONS \
    "#if defined(AIVERSE_MOBILE_SINGLE_COMPARE) && (defined(AIVERSE_NEREID_WAVE_LOD) || defined(AIVERSE_NEREID_OPTICS_LOD))\n" \
    "// Experimental footprint filter: angular phase change in radians/pixel.\n" \
    "float nereidWaveFootprint(vec2 worldXZ,float distanceToEye) {\n" \
    "    float pixel=max(length(dFdx(worldXZ)),length(dFdy(worldXZ)));\n" \
    "    if(isnan(pixel)||isinf(pixel)||isnan(distanceToEye)||isinf(distanceToEye))return 0.0;\n" \
    "    return pixel*smoothstep(24.0,64.0,distanceToEye);\n" \
    "}\n" \
    "#endif\n" \
    "#if defined(AIVERSE_MOBILE_SINGLE_COMPARE) && defined(AIVERSE_NEREID_WAVE_LOD)\n" \
    "vec2 nereidWaveGradientLod(vec2 p,float intrinsicTime,bool tagged,float footprint) {\n" \
    "    // All bands have weight one at <=0.1 m/pixel. Keep the exact near path.\n" \
    "    if(footprint<=0.1)return nereidWaveGradient(p,intrinsicTime,tagged);\n" \
    "    vec2 g=vec2(0.0);\n" \
    "    if(footprint<4.0) {\n" \
    AIVERSE_GLSL_NEREID_PHASE_WARP \
    AIVERSE_GLSL_NEREID_WAVE_TABLE \
    "        #define NEREID_FILTER_TERM(i) { float weight=1.0-smoothstep(0.7,2.4,wv[i].z*footprint); if(weight>0.0){float ph=dot(p,wv[i].xy)*wv[i].z+intrinsicTime*sqrt(wv[i].z)*1.3+(tagged?phaseWarp:0.0); g+=wv[i].xy*(wv[i].z*wv[i].w*cos(ph))*weight;} }\n" \
    "        NEREID_FILTER_TERM(0) NEREID_FILTER_TERM(1) NEREID_FILTER_TERM(2)\n" \
    "        NEREID_FILTER_TERM(3) NEREID_FILTER_TERM(4) NEREID_FILTER_TERM(5)\n" \
    "        #undef NEREID_FILTER_TERM\n" \
    "    }\n" \
    "    float noiseWeight=1.0-smoothstep(0.35,1.1,footprint);\n" \
    "    if(noiseWeight>0.0) {\n" \
    AIVERSE_GLSL_NEREID_GRADIENT_NOISE \
    "        g+=dn*(0.09*noiseWeight);\n" \
    "    }\n" \
    "    return g;\n" \
    "}\n" \
    "#endif\n"

#define AIVERSE_MSL_NEREID_WAVES AIVERSE_MSL_SOURCE( \
    "static float nereidNoise(float2 p) {\n" \
    "    float2 i=floor(p),f=fract(p); f=f*f*(3.0-2.0*f);\n" \
    "    float a=fract(sin(dot(i,float2(127.1,311.7)))*43758.5453);\n" \
    "    float b=fract(sin(dot(i+float2(1,0),float2(127.1,311.7)))*43758.5453);\n" \
    "    float c=fract(sin(dot(i+float2(0,1),float2(127.1,311.7)))*43758.5453);\n" \
    "    float d=fract(sin(dot(i+float2(1,1),float2(127.1,311.7)))*43758.5453);\n" \
    "    return mix(mix(a,b,f.x),mix(c,d,f.x),f.y);\n" \
    "}\n" \
    "float2 nereidWaveGradient(float2 p,float intrinsicTime,bool tagged) {\n" \
    "    float phaseWarp=0.65*sin(p.x*0.37+sin(p.y*0.29))+0.4*sin(p.y*0.53-p.x*0.19);\n" \
    "    const float4 wv[6] = {float4(0.951,0.309,0.61,0.060),float4(-0.454,0.891,0.97,0.045),float4(0.588,-0.809,1.63,0.036),float4(-0.978,-0.208,2.71,0.026),float4(0.139,0.990,4.37,0.018),float4(0.743,0.669,6.91,0.012)};\n" \
    "    float2 g=float2(0.0);\n" \
    "    for(int i=0;i<6;++i) {\n" \
    "        float ph=dot(p,wv[i].xy)*wv[i].z+intrinsicTime*sqrt(wv[i].z)*1.3+(tagged?phaseWarp:0.0);\n" \
    "        g+=wv[i].xy*(wv[i].z*wv[i].w*cos(ph));\n" \
    "    }\n" \
    "    float2 q=p*.9+float2(intrinsicTime*.11,-intrinsicTime*.07);\n" \
    "    if(tagged)q+=float2(sin(p.y*.37+p.x*.17),cos(p.x*.43-p.y*.23))*1.7;\n" \
    "    float2 qi=floor(q),qf=fract(q),qu=qf*qf*(3.0-2.0*qf);\n" \
    "    float h00=fract(sin(dot(qi,float2(127.1,311.7)))*43758.5),h10=fract(sin(dot(qi+float2(1,0),float2(127.1,311.7)))*43758.5);\n" \
    "    float h01=fract(sin(dot(qi+float2(0,1),float2(127.1,311.7)))*43758.5),h11=fract(sin(dot(qi+float2(1,1),float2(127.1,311.7)))*43758.5);\n" \
    "    float2 dn=float2(mix(h10-h00,h11-h01,qu.y),mix(h01-h00,h11-h10,qu.x))*6.0*qf*(1.0-qf);\n" \
    "    return g+dn*.09;\n" \
    "}\n" \
    "float nereidMacroPatch(float2 p,float intrinsicTime) {\n" \
    "    float2 m=p*.021+float2(intrinsicTime*.004,0.0);\n" \
    "    return .5+.5*sin(m.x*2.3+sin(m.y*1.7)*2.1)*sin(m.y*1.9+sin(m.x*1.3)*1.7);\n" \
    "}\n" \
    "// NEREID waves on a sphere: the plane wave model sampled triplanar in body-local coordinates\n" \
    "// (q: point relative to the body centre, up: unit surface direction, fade: distance fade of the detail).\n" \
    "float3 nereidSphereNormal(float3 q, float3 up, float t, float fade) {\n" \
    "    float3 w = pow(abs(up), float3(4.0)); w /= (w.x + w.y + w.z);\n" \
    "    float2 gx = nereidWaveGradient(q.zy, t, true), gy = nereidWaveGradient(q.xz, t, true), gz = nereidWaveGradient(q.xy, t, true);\n" \
    "    float3 g = float3(0.0, gx.y, gx.x) * w.x + float3(gy.x, 0.0, gy.y) * w.y + float3(gz.x, gz.y, 0.0) * w.z;\n" \
    "    g -= up * dot(g, up);\n" \
    "    return normalize(up - g * fade);\n" \
    "}\n" \
    "float nereidSpherePatch(float3 q, float3 up, float t) {\n" \
    "    float3 w = pow(abs(up), float3(4.0)); w /= (w.x + w.y + w.z);\n" \
    "    return nereidMacroPatch(q.zy, t) * w.x + nereidMacroPatch(q.xz, t) * w.y + nereidMacroPatch(q.xy, t) * w.z;\n" \
    "}\n" \
    "float nereidSphereFoam(float3 q, float3 up, float t) {\n" \
    "    float3 w = abs(up); w /= (w.x + w.y + w.z);\n" \
    "    float2 drift = float2(t * .21, -t * .17);\n" \
    "    return nereidNoise(q.zy * 2.3 + drift) * w.x + nereidNoise(q.xz * 2.3 + drift) * w.y + nereidNoise(q.xy * 2.3 + drift) * w.z;\n" \
    "}\n")
