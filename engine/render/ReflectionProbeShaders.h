// Shader side of the local reflection probes (ReflectionProbes.h).
//  * Model shaders (ModelShaders.h, GLSL + MSL kept in sync): with AIVERSE_REFLECTION_PROBES the
//    frame block U1 carries the active probes after trace3 (reflection_probe::packUniforms layout)
//    and the probe atlas is one extra sampler at the first texture slot the permutation leaves free
//    (REFLECTION_PROBE_ATLAS / REFLECTION_PROBE_SLOT, chosen by Renderer3D::modelReflectionProbeSlot).
//    reflectionProbeSpecular() returns the box-projected, roughness-banded probe radiance and the
//    probe coverage at a pixel; coverage 0 leaves the old environment path untouched.
//  * Prefilter (kPrefilterVS/FS/MSL): renders one 130x264 atlas tile from the six captured cube
//    faces (+X,-X,+Y,-Y,+Z,-Z of makeCubemapCameraViews, sampled like CameraPanorama): GGX bands
//    0..3 with the same importance sampling and gutters as EnvironmentIblGpu.h. Fragment shader, so
//    it runs on every backend (no compute needed: GL 3.3, GLES 3, WebGL 2, Metal, Vulkan).
#pragma once
#include "engine/gfx/MetalShaderSource.h"
#include "Shaders.h"
#include <string>

namespace aiverse::render::reflection_probe {

// U1 of the model shaders: AIVERSE_GLSL_FRAME / AIVERSE_MSL_FRAME plus the probe constants.
// tests/render/reflection_probes.cpp checks that the members before u_reflectionProbe are the same.
#define AIVERSE_GLSL_MODEL_FRAME \
    "#if defined(AIVERSE_REFLECTION_PROBES)\n" \
    "layout(std140) uniform U1 { mat4 u_viewProj; mat4 u_lightViewProj; mat4 u_invViewProj; vec4 u_sunDir; vec4 u_sunColor;\n" \
    "  vec4 u_skyColor; vec4 u_groundColor; vec4 u_fog; vec4 u_camPos; vec4 u_shadow; vec4 u_quality;\n" \
    "  vec4 u_trace0; vec4 u_trace1; vec4 u_trace2; vec4 u_trace3; mat4 u_sunFarViewProj; vec4 u_sunFar; vec4 u_reflectionProbe[25]; };\n" \
    "#else\n" \
    AIVERSE_GLSL_FRAME \
    "#endif\n"
#define AIVERSE_MSL_MODEL_FRAME AIVERSE_MSL_SOURCE( \
    "#if defined(AIVERSE_REFLECTION_PROBES)\n" \
    "struct U1 { float4x4 viewProj; float4x4 lightViewProj; float4x4 invViewProj; float4 sunDir; float4 sunColor;\n" \
    "  float4 skyColor; float4 groundColor; float4 fog; float4 camPos; float4 shadow; float4 quality;\n" \
    "  float4 trace0; float4 trace1; float4 trace2; float4 trace3; float4x4 sunFarViewProj; float4 sunFar; float4 reflectionProbe[25]; };\n" \
    "#else\n" \
    AIVERSE_MSL_FRAME \
    "#endif\n")

// Model fragment functions. [0] = (count, atlas columns, 1/width, 1/height); probe k:
// [1+3k] boxMin + intensity, [2+3k] boxMax + blend distance, [3+3k] capture position + tile.
#define AIVERSE_GLSL_REFLECTION_PROBES \
    "#if defined(AIVERSE_REFLECTION_PROBES)\n" \
    "vec3 reflectionProbeBand(vec3 d,float band,float tile){\n" \
    "    float u=fract(atan(d.z,d.x)/6.28318530718+0.5);\n" \
    "    float v=acos(clamp(d.y,-1.0,1.0))/3.14159265359;\n" \
    "    float cols=u_reflectionProbe[0].y;\n" \
    "    float ty=floor((tile+0.5)/cols),tx=tile-ty*cols;\n" \
    "    vec2 px=vec2(tx*130.0+1.0+u*128.0,ty*264.0+band*66.0+1.0+v*64.0);\n" \
    "    return textureLod(REFLECTION_PROBE_ATLAS,px*u_reflectionProbe[0].zw,0.0).rgb;\n" \
    "}\n" \
    "float reflectionProbeWeight(vec3 p,vec3 mn,vec3 mx,float blend){\n" \
    "    float d=length(max(max(mn-p,p-mx),vec3(0.0)));\n" \
    "    if(d<=0.0)return 1.0;\n" \
    "    return blend<=0.0?0.0:clamp(1.0-d/blend,0.0,1.0);\n" \
    "}\n" \
    "vec3 reflectionProbeDirection(vec3 p,vec3 R,vec3 mn,vec3 mx,vec3 c,float rough){\n" \
    "    vec3 r=vec3(abs(R.x)<1e-6?(R.x<0.0?-1e-6:1e-6):R.x,abs(R.y)<1e-6?(R.y<0.0?-1e-6:1e-6):R.y,abs(R.z)<1e-6?(R.z<0.0?-1e-6:1e-6):R.z);\n" \
    "    vec3 tf=max((mx-p)/r,(mn-p)/r);\n" \
    "    float t=max(min(min(tf.x,tf.y),tf.z),0.0);\n" \
    "    vec3 d=p+R*t-c;float len=length(d);\n" \
    "    d=len>1e-5?d/len:R;\n" \
    "    float a=clamp(rough,0.0,1.0);vec3 m=d+(R-d)*(a*a);float ml=length(m);\n" \
    "    return ml>1e-6?m/ml:R;\n" \
    "}\n" \
    "vec3 reflectionProbeSpecular(vec3 p,vec3 R,float rough,out float total){\n" \
    "    vec3 sum=vec3(0.0);total=0.0;\n" \
    "    int count=int(u_reflectionProbe[0].x+0.5);\n" \
    "    float band=clamp(rough,0.0,1.0)*3.0,lo=floor(band),hi=min(lo+1.0,3.0),f=band-lo;\n" \
    "    for(int i=0;i<8;++i){\n" \
    "        if(i>=count||total>=1.0)break;\n" \
    "        vec4 a=u_reflectionProbe[1+i*3],b=u_reflectionProbe[2+i*3],c=u_reflectionProbe[3+i*3];\n" \
    "        float w=reflectionProbeWeight(p,a.xyz,b.xyz,b.w)*(1.0-total);\n" \
    "        if(w<=0.0)continue;\n" \
    "        vec3 d=reflectionProbeDirection(p,R,a.xyz,b.xyz,c.xyz,rough);\n" \
    "        sum+=mix(reflectionProbeBand(d,lo,c.w),reflectionProbeBand(d,hi,c.w),f)*(a.w*w);\n" \
    "        total+=w;\n" \
    "    }\n" \
    "    return total>0.0?sum/total:vec3(0.0);\n" \
    "}\n" \
    "#endif\n"

#define AIVERSE_MSL_REFLECTION_PROBES AIVERSE_MSL_SOURCE( \
    "#if defined(AIVERSE_REFLECTION_PROBES) && !defined(AIVERSE_ICB_PBR)\n" \
    "static float3 reflectionProbeBand(constant U1& f,texture2d<float> atlas,float3 d,float band,float tile){\n" \
    "    constexpr sampler smp(coord::normalized,address::clamp_to_edge,filter::linear);\n" \
    "    float u=fract(atan2(d.z,d.x)/6.28318530718f+0.5f);\n" \
    "    float v=acos(clamp(d.y,-1.0f,1.0f))/3.14159265359f;\n" \
    "    float cols=f.reflectionProbe[0].y;\n" \
    "    float ty=floor((tile+0.5f)/cols),tx=tile-ty*cols;\n" \
    "    float2 px=float2(tx*130.0f+1.0f+u*128.0f,ty*264.0f+band*66.0f+1.0f+v*64.0f);\n" \
    "    return atlas.sample(smp,px*f.reflectionProbe[0].zw,level(0.0f)).rgb;\n" \
    "}\n" \
    "static float reflectionProbeWeight(float3 p,float3 mn,float3 mx,float blend){\n" \
    "    float d=length(max(max(mn-p,p-mx),float3(0.0f)));\n" \
    "    if(d<=0.0f)return 1.0f;\n" \
    "    return blend<=0.0f?0.0f:clamp(1.0f-d/blend,0.0f,1.0f);\n" \
    "}\n" \
    "static float3 reflectionProbeDirection(float3 p,float3 R,float3 mn,float3 mx,float3 c,float rough){\n" \
    "    float3 r=float3(abs(R.x)<1e-6f?(R.x<0.0f?-1e-6f:1e-6f):R.x,abs(R.y)<1e-6f?(R.y<0.0f?-1e-6f:1e-6f):R.y,abs(R.z)<1e-6f?(R.z<0.0f?-1e-6f:1e-6f):R.z);\n" \
    "    float3 tf=max((mx-p)/r,(mn-p)/r);\n" \
    "    float t=max(min(min(tf.x,tf.y),tf.z),0.0f);\n" \
    "    float3 d=p+R*t-c;float len=length(d);\n" \
    "    d=len>1e-5f?d/len:R;\n" \
    "    float a=clamp(rough,0.0f,1.0f);float3 m=d+(R-d)*(a*a);float ml=length(m);\n" \
    "    return ml>1e-6f?m/ml:R;\n" \
    "}\n" \
    "static float3 reflectionProbeSpecular(constant U1& f,texture2d<float> atlas,float3 p,float3 R,float rough,thread float& total){\n" \
    "    float3 sum=float3(0.0f);total=0.0f;\n" \
    "    int count=int(f.reflectionProbe[0].x+0.5f);\n" \
    "    float band=clamp(rough,0.0f,1.0f)*3.0f,lo=floor(band),hi=min(lo+1.0f,3.0f),fr=band-lo;\n" \
    "    for(int i=0;i<8;++i){\n" \
    "        if(i>=count||total>=1.0f)break;\n" \
    "        float4 a=f.reflectionProbe[1+i*3],b=f.reflectionProbe[2+i*3],c=f.reflectionProbe[3+i*3];\n" \
    "        float w=reflectionProbeWeight(p,a.xyz,b.xyz,b.w)*(1.0f-total);\n" \
    "        if(w<=0.0f)continue;\n" \
    "        float3 d=reflectionProbeDirection(p,R,a.xyz,b.xyz,c.xyz,rough);\n" \
    "        sum+=mix(reflectionProbeBand(f,atlas,d,lo,c.w),reflectionProbeBand(f,atlas,d,hi,c.w),fr)*(a.w*w);\n" \
    "        total+=w;\n" \
    "    }\n" \
    "    return total>0.0f?sum/total:float3(0.0f);\n" \
    "}\n" \
    "#endif\n")

// GLSL sampler declaration of the atlas at `slot`, prepended to the model fragment source: the RHI
// (GL binding by name, Vulkan source translator) needs the literal name "tex<slot>".
inline std::string glslAtlasDeclaration(int slot) {
    const std::string name = "tex" + std::to_string(slot);
    return "uniform highp sampler2D " + name + ";\n#define REFLECTION_PROBE_ATLAS " + name + "\n";
}
inline std::string defines(int slot) {
    return "#define AIVERSE_REFLECTION_PROBES 1\n#define REFLECTION_PROBE_SLOT " + std::to_string(slot) + "\n";
}

// ---- prefilter: six cube faces -> one atlas tile (130 x 264, GGX bands 0..3)
// U0 params: x = 1 when render targets are sampled with flipped v (Metal), y = 1 when the faces hold
// linear scene radiance (HDR frame; 0: LDR display-encoded, decoded as sRGB).
inline const char* kPrefilterVS = R"(
layout(location=0) in vec2 a_pos;
out vec2 v_uv;
void main(){ v_uv=a_pos*0.5+0.5; gl_Position=vec4(a_pos,0.0,1.0); }
)";

#define AIVERSE_PROBE_FILTER_COMMON \
    "float radical(uint b){\n" \
    "    b=(b<<16)|(b>>16);\n" \
    "    b=((b&0x55555555u)<<1)|((b&0xaaaaaaaau)>>1);\n" \
    "    b=((b&0x33333333u)<<2)|((b&0xccccccccu)>>2);\n" \
    "    b=((b&0x0f0f0f0fu)<<4)|((b&0xf0f0f0f0u)>>4);\n" \
    "    b=((b&0x00ff00ffu)<<8)|((b&0xff00ff00u)>>8);\n" \
    "    return float(b)*2.3283064365386963e-10;\n" \
    "}\n" \
    "V3 directionAt(float u,float v){\n" \
    "    float phi=(u-0.5)*6.28318530718,theta=v*3.14159265359,s=sin(theta);\n" \
    "    return V3(cos(phi)*s,cos(theta),sin(phi)*s);\n" \
    "}\n" \
    "V3 cubeRadiance(FACE_ARGS V3 dir){\n" \
    "    V3 a=abs(dir);V2 t;int f;\n" \
    "    if(a.x>=a.y&&a.x>=a.z){ if(dir.x>=0.0){f=0;t=V2(dir.z,dir.y)/a.x;} else {f=1;t=V2(-dir.z,dir.y)/a.x;} }\n" \
    "    else if(a.y>=a.z){ if(dir.y>=0.0){f=2;t=V2(dir.x,dir.z)/a.y;} else {f=3;t=V2(dir.x,-dir.z)/a.y;} }\n" \
    "    else { if(dir.z>=0.0){f=4;t=V2(-dir.x,dir.y)/a.z;} else {f=5;t=V2(dir.x,dir.y)/a.z;} }\n" \
    "    t=t*0.5+0.5; if(PARAMS.x>0.5)t.y=1.0-t.y;\n" \
    "    V3 c=f==0?FACE0(t):f==1?FACE1(t):f==2?FACE2(t):f==3?FACE3(t):f==4?FACE4(t):FACE5(t);\n" \
    "    c=max(c,V3(0.0));\n" \
    "    if(PARAMS.y<0.5){V3 lo=c/12.92,hi=pow((c+0.055)/1.055,V3(2.4));c=V3(c.r<=0.04045?lo.r:hi.r,c.g<=0.04045?lo.g:hi.g,c.b<=0.04045?lo.b:hi.b);}\n" \
    "    return min(c,V3(65504.0));\n" \
    "}\n" \
    "V3 halfVector(float rough,float u,float v){\n" \
    "    float a=rough*rough,a2=a*a;\n" \
    "    float z=sqrt((1.0-u)/(1.0+(a2-1.0)*u)),s=sqrt(max(0.0,1.0-z*z)),phi=6.28318530718*v;\n" \
    "    return V3(s*cos(phi),s*sin(phi),z);\n" \
    "}\n" \
    "V3 filtered(FACE_ARGS int band,int x,int y){\n" \
    "    V3 n=directionAt((float(x)+0.5)/128.0,(float(y)+0.5)/64.0);\n" \
    "    if(band==0){\n" \
    "        // Mirror band: box-filter the texel footprint (4x4) so thin bright lines (LED strips)\n" \
    "        // stay continuous instead of aliasing into dashes at 128x64.\n" \
    "        V3 s0=V3(0.0);\n" \
    "        for(int j=0;j<4;++j)for(int i=0;i<4;++i)\n" \
    "            s0+=cubeRadiance(FACE_PASS directionAt((float(x)+(float(i)+0.5)*0.25)/128.0,(float(y)+(float(j)+0.5)*0.25)/64.0));\n" \
    "        return s0*0.0625;\n" \
    "    }\n" \
    "    V3 t=normalize(cross(abs(n.y)<0.99?V3(0.0,1.0,0.0):V3(1.0,0.0,0.0),n)),b=cross(n,t);\n" \
    "    V3 sum=V3(0.0);float weights=0.0;\n" \
    "    for(uint i=0u;i<256u;++i){\n" \
    "        V3 h=halfVector(float(band)/3.0,(float(i)+0.5)/256.0,radical(i));\n" \
    "        V3 l=2.0*h.z*h-V3(0.0,0.0,1.0);float w=max(0.0,l.z);\n" \
    "        if(w<=0.0)continue;\n" \
    "        sum+=cubeRadiance(FACE_PASS normalize(t*l.x+b*l.y+n*l.z))*w;weights+=w;\n" \
    "    }\n" \
    "    return clamp(sum/max(weights,0.000001),V3(0.0),V3(65504.0));\n" \
    "}\n" \
    "V3 tileTexel(FACE_ARGS V2 uv){\n" \
    "    float fy=PARAMS.x>0.5?1.0-uv.y:uv.y;\n" \
    "    int x=clamp(int(floor(uv.x*130.0)),0,129),y=clamp(int(floor(fy*264.0)),0,263);\n" \
    "    int band=y/66,ly=y-band*66;\n" \
    "    return filtered(FACE_PASS band,(x+127)%128,clamp(ly-1,0,63));\n" \
    "}\n"

inline const char* kPrefilterFS =
    "layout(std140) uniform U0 { vec4 u_params; };\n"
    "uniform highp sampler2D tex0;\nuniform highp sampler2D tex1;\nuniform highp sampler2D tex2;\n"
    "uniform highp sampler2D tex3;\nuniform highp sampler2D tex4;\nuniform highp sampler2D tex5;\n"
    "in vec2 v_uv;\nout vec4 o_color;\n"
    "#define V3 vec3\n#define V2 vec2\n#define PARAMS u_params\n#define FACE_ARGS\n#define FACE_PASS\n"
    "#define FACE0(t) textureLod(tex0,t,0.0).rgb\n#define FACE1(t) textureLod(tex1,t,0.0).rgb\n#define FACE2(t) textureLod(tex2,t,0.0).rgb\n"
    "#define FACE3(t) textureLod(tex3,t,0.0).rgb\n#define FACE4(t) textureLod(tex4,t,0.0).rgb\n#define FACE5(t) textureLod(tex5,t,0.0).rgb\n"
    AIVERSE_PROBE_FILTER_COMMON
    "void main(){ o_color=vec4(tileTexel(v_uv),1.0); }\n";

inline const char* kPrefilterMSL =
    AIVERSE_MSL_SOURCE("#include <metal_stdlib>\nusing namespace metal;\n"
    "#define V3 float3\n#define V2 float2\n#define PARAMS params\n"
    "#define FACE_ARGS texture2d<float> tex0,texture2d<float> tex1,texture2d<float> tex2,texture2d<float> tex3,texture2d<float> tex4,texture2d<float> tex5,sampler smp,float4 params,\n"
    "#define FACE_PASS tex0,tex1,tex2,tex3,tex4,tex5,smp,params,\n"
    "#define FACE0(t) tex0.sample(smp,t,level(0.0)).rgb\n#define FACE1(t) tex1.sample(smp,t,level(0.0)).rgb\n#define FACE2(t) tex2.sample(smp,t,level(0.0)).rgb\n"
    "#define FACE3(t) tex3.sample(smp,t,level(0.0)).rgb\n#define FACE4(t) tex4.sample(smp,t,level(0.0)).rgb\n#define FACE5(t) tex5.sample(smp,t,level(0.0)).rgb\n"
    AIVERSE_PROBE_FILTER_COMMON
    "struct VIn { float2 p [[attribute(0)]]; };\n"
    "struct VOut { float4 pos [[position]]; float2 uv; };\n"
    "vertex VOut vs_main(VIn in [[stage_in]]) { VOut o; o.pos=float4(in.p,0.0,1.0); o.uv=in.p*0.5+0.5; return o; }\n"
    "fragment float4 fs_main(VOut in [[stage_in]], constant float4& params [[buffer(1)]],\n"
    "    texture2d<float> tex0 [[texture(0)]], texture2d<float> tex1 [[texture(1)]], texture2d<float> tex2 [[texture(2)]],\n"
    "    texture2d<float> tex3 [[texture(3)]], texture2d<float> tex4 [[texture(4)]], texture2d<float> tex5 [[texture(5)]]) {\n"
    "    constexpr sampler smp(coord::normalized,address::clamp_to_edge,filter::linear);\n"
    "    return float4(tileTexel(FACE_PASS in.uv),1.0);\n"
    "}\n");

} // namespace aiverse::render::reflection_probe
