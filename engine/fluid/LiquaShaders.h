// LIQUA screen-space liquid surface shaders (presentation only, float; see LiquaRender.h).
// One GLSL ES 3.00 body per stage plus the matching MSL. Own render targets are read with texelFetch at the
// fragment coordinate (same convention for writing and reading on every backend, no flip); view rays come from
// the interpolated clip position, neighbour steps from its derivatives, so no screen-origin convention is assumed.
// The composite writes the surface depth, so the caller's depth buffer hides liquid behind scene geometry.
#pragma once
#include "engine/gfx/MetalShaderSource.h"
namespace aiverse::fluid::shaders {

// cfg:   radius (m), depth clip [0,1] flag, thickness scale, texture columns
// cam:   1/P00, 1/P11, width, height
// light: view-space direction to the light, ambient
// pass:  smoothing direction x, y, scene colour bound, refraction (pixels)
// ref:   x depth reference (m): the targets store view depth minus it, so half floats keep millimetres far away;
//        y resolution divisor of the own targets (1 full, 2 half; 0 reads as 1)
// mats:  per material two rows: (colour rgb, opacity), (emission, hot C, cold C, absorption per m)
#define AIVERSE_LIQUA_GLSL_UNIFORMS \
    "layout(std140) uniform U0 {mat4 view;mat4 proj;vec4 cfg;vec4 cam;vec4 light;vec4 pass;vec4 ref;vec4 mats[16];};\n"
#define AIVERSE_LIQUA_MSL_UNIFORMS \
    "struct U0 {float4x4 view;float4x4 proj;float4 cfg;float4 cam;float4 light;float4 pass;float4 ref;float4 mats[16];};\n"

// Particle texel: xyz world position, w = material * 8192 + clamp(T, -1000, 7000) + 1000.
inline constexpr const char* kSplatVertex = R"(
precision highp float;
precision highp int;
layout(location=0) in vec2 corner;
)" AIVERSE_LIQUA_GLSL_UNIFORMS R"(
uniform highp sampler2D tex0;
out vec2 q;
out vec3 centre;
flat out float temperature;
flat out float material;
flat out float seed;
void main(){
    int id=gl_InstanceID,cols=int(cfg.w);
    uint h=uint(id)*2654435761u;h^=h>>15;seed=float(h&1023u)/1023.0;
    vec4 p=texelFetch(tex0,ivec2(id%cols,id/cols),0);
    float m=floor(p.w/8192.0);
    material=m;temperature=p.w-m*8192.0-1000.0;
    centre=(view*vec4(p.xyz,1.0)).xyz;q=corner;
    gl_Position=proj*vec4(centre+vec3(corner*cfg.x,0.0),1.0);
})";

inline constexpr const char* kDepthFragment = R"(
precision highp float;
)" AIVERSE_LIQUA_GLSL_UNIFORMS R"(
in vec2 q;
in vec3 centre;
flat in float temperature;
flat in float material;
flat in float seed;
layout(location=0) out vec4 frag;
void main(){
    float r2=dot(q,q);if(r2>1.0)discard;
    vec3 vp=centre+vec3(q*cfg.x,sqrt(1.0-r2)*cfg.x);
    vec4 clip=proj*vec4(vp,1.0);float z=clip.z/clip.w;
    gl_FragDepth=cfg.y>0.5?z:z*0.5+0.5;
    frag=vec4(-vp.z-ref.x,temperature,material,0.5+0.5*seed);
})";

inline constexpr const char* kThicknessFragment = R"(
precision highp float;
)" AIVERSE_LIQUA_GLSL_UNIFORMS R"(
in vec2 q;
in vec3 centre;
flat in float temperature;
flat in float material;
layout(location=0) out vec4 frag;
void main(){
    float r2=dot(q,q);if(r2>1.0)discard;
    float len=2.0*cfg.x*sqrt(1.0-r2)*cfg.z;
    vec4 m=mats[int(material+0.5)*2];
    frag=vec4(m.rgb*len,len);
})";

inline constexpr const char* kScreenVertex = R"(
layout(location=0) in vec2 a_pos;
out vec2 ndc;
void main(){ndc=a_pos;gl_Position=vec4(a_pos,0.0,1.0);})";

// Bilateral smoothing of the linear depth along pass.xy; empty pixels stay empty, silhouettes stay sharp.
inline constexpr const char* kSmoothFragment = R"(
precision highp float;
precision highp int;
)" AIVERSE_LIQUA_GLSL_UNIFORMS R"(
uniform highp sampler2D tex0;
in vec2 ndc;
layout(location=0) out vec4 frag;
void main(){
    ivec2 p=ivec2(gl_FragCoord.xy),size=textureSize(tex0,0);
    vec4 c=texelFetch(tex0,p,0);
    if(c.a==0.0){frag=c;return;}
    float d=c.r,px=cfg.x/((d+ref.x)*cam.x)*cam.z*0.5/max(ref.y,1.0);
    int radius=int(clamp(px*1.5,1.0,12.0));float sigma=max(float(radius)*0.5,0.5);
    ivec2 dir=ivec2(pass.xy);float sum=d,wsum=1.0,seed=c.a;
    for(int i=1;i<=12;++i){
        if(i>radius)break;
        for(int s=-1;s<=1;s+=2){
            vec4 n=texelFetch(tex0,clamp(p+dir*(i*s),ivec2(0),size-1),0);
            if(n.a==0.0)continue;
            float dz=(n.r-d)/(cfg.x*2.0);
            float w=exp(-float(i*i)/(2.0*sigma*sigma)-dz*dz);
            sum+=n.r*w;seed+=n.a*w;wsum+=w;
        }
    }
    frag=vec4(sum/wsum,c.g,c.b,seed/wsum);
})";

inline constexpr const char* kCompositeFragment = R"(
precision highp float;
precision highp int;
)" AIVERSE_LIQUA_GLSL_UNIFORMS R"(
uniform highp sampler2D tex0;
uniform highp sampler2D tex1;
uniform highp sampler2D tex2;
in vec2 ndc;
layout(location=0) out vec4 frag;
vec3 viewAt(vec2 s,float d){d+=ref.x;return vec3(s.x*cam.x*d,s.y*cam.y*d,-d);}
vec3 blackbody(float t){return vec3(1.0,clamp(t*1.4-0.35,0.0,1.0)*0.85,clamp(t*2.0-1.4,0.0,1.0)*0.6);}
void main(){
    float sc=max(ref.y,1.0);
    vec2 dx=dFdx(ndc)*sc,dy=dFdy(ndc)*sc;
    ivec2 p=min(ivec2(gl_FragCoord.xy/sc),textureSize(tex0,0)-1),size=textureSize(tex0,0),fp=ivec2(gl_FragCoord.xy);
    vec4 c=texelFetch(tex0,p,0);
    if(c.a==0.0)discard;
    vec3 p0=viewAt(ndc,c.r);
    vec4 r=texelFetch(tex0,min(p+ivec2(1,0),size-1),0),l=texelFetch(tex0,max(p-ivec2(1,0),ivec2(0)),0);
    vec4 u=texelFetch(tex0,min(p+ivec2(0,1),size-1),0),b=texelFetch(tex0,max(p-ivec2(0,1),ivec2(0)),0);
    vec3 ex=r.a>0.0?viewAt(ndc+dx,r.r)-p0:vec3(0),wx=l.a>0.0?p0-viewAt(ndc-dx,l.r):vec3(0);
    vec3 ey=u.a>0.0?viewAt(ndc+dy,u.r)-p0:vec3(0),wy=b.a>0.0?p0-viewAt(ndc-dy,b.r):vec3(0);
    vec3 ddx=(r.a==0.0||(l.a>0.0&&abs(wx.z)<abs(ex.z)))?wx:ex;
    vec3 ddy=(u.a==0.0||(b.a>0.0&&abs(wy.z)<abs(ey.z)))?wy:ey;
    vec3 v=normalize(-p0);
    vec3 n=cross(ddx,ddy);n=dot(n,n)>1e-20?normalize(n):v;if(dot(n,v)<0.0)n=-n;
    int m=int(c.b+0.5);vec4 look=mats[m*2],heat=mats[m*2+1];
    vec4 t=texelFetch(tex1,p,0);float th=t.a;vec3 tint=th>0.0?t.rgb/th:look.rgb;
    vec3 L=normalize(light.xyz);float diff=max(dot(n,L),0.0);
    float spec=pow(max(dot(n,normalize(L+v)),0.0),96.0)*0.8;
    float fres=0.02+0.98*pow(1.0-max(dot(n,v),0.0),5.0);
    vec3 R=reflect(-v,n);vec3 sky=mix(vec3(0.32,0.36,0.42),vec3(0.62,0.76,0.95),clamp(R.y*0.5+0.5,0.0,1.0));
    vec3 trans=exp(-(vec3(1.0)-tint)*heat.w*th);
    float cover=1.0-exp(-th*heat.w*0.5);
    vec3 behind=tint*(light.w+0.4*diff);float alpha=max(look.a,cover);
    if(pass.z>0.5){
        ivec2 o=clamp(fp+ivec2(n.xy*pass.w*min(th*4.0,1.0)),ivec2(0),textureSize(tex2,0)-1);
        behind=texelFetch(tex2,o,0).rgb*trans;alpha=1.0;
    }
    float hot=heat.y>heat.z?clamp((c.g-heat.z)/(heat.y-heat.z),0.0,1.0):0.0;
    vec3 body=look.rgb*(light.w+diff)*mix(1.0,0.25,hot*step(0.001,heat.x));
    vec3 col=mix(behind,body,look.a);
    col=mix(col,sky,fres*(1.0-look.a*0.7))+spec*vec3(1.0)*(1.0-0.6*look.a);
    col+=blackbody(hot)*heat.x*(hot*hot*hot*hot*0.12+hot*1.4*smoothstep(0.76,0.81,c.a));
    vec4 clip=proj*vec4(p0,1.0);float z=clip.z/clip.w;
    gl_FragDepth=cfg.y>0.5?z:z*0.5+0.5;
    frag=vec4(col,clamp(alpha+fres*0.5,0.0,1.0));
})";

inline constexpr const char* kMetal = AIVERSE_MSL_SOURCE(R"(
#include <metal_stdlib>
using namespace metal;
)" AIVERSE_LIQUA_MSL_UNIFORMS R"(
struct SplatIn {float2 corner [[attribute(0)]];};
struct SplatOut {float4 position [[position]];float2 q;float3 centre;float temperature [[flat]];float material [[flat]];float seed [[flat]];};
vertex SplatOut vs_splat(SplatIn in [[stage_in]],uint id [[instance_id]],constant U0& u [[buffer(1)]],texture2d<float> tex0 [[texture(0)]]){
    uint cols=uint(u.cfg.w);float4 p=tex0.read(uint2(id%cols,id/cols));
    float m=floor(p.w/8192.0);SplatOut o;o.material=m;
    uint h=id*2654435761u;h^=h>>15;o.seed=float(h&1023u)/1023.0;o.temperature=p.w-m*8192.0-1000.0;
    o.centre=(u.view*float4(p.xyz,1.0)).xyz;o.q=in.corner;
    o.position=u.proj*float4(o.centre+float3(in.corner*u.cfg.x,0.0),1.0);return o;
}
struct DepthOut {float4 color [[color(0)]];float depth [[depth(any)]];};
fragment DepthOut fs_depth(SplatOut in [[stage_in]],constant U0& u [[buffer(1)]]){
    float r2=dot(in.q,in.q);if(r2>1.0)discard_fragment();
    float3 vp=in.centre+float3(in.q*u.cfg.x,sqrt(1.0-r2)*u.cfg.x);
    float4 clip=u.proj*float4(vp,1.0);float z=clip.z/clip.w;
    DepthOut o;o.depth=u.cfg.y>0.5?z:z*0.5+0.5;o.color=float4(-vp.z-u.ref.x,in.temperature,in.material,0.5+0.5*in.seed);return o;
}
fragment float4 fs_thickness(SplatOut in [[stage_in]],constant U0& u [[buffer(1)]]){
    float r2=dot(in.q,in.q);if(r2>1.0)discard_fragment();
    float len=2.0*u.cfg.x*sqrt(1.0-r2)*u.cfg.z;float4 m=u.mats[int(in.material+0.5)*2];
    return float4(m.rgb*len,len);
}
struct ScreenIn {float2 pos [[attribute(0)]];};
struct ScreenOut {float4 position [[position]];float2 ndc;};
vertex ScreenOut vs_screen(ScreenIn in [[stage_in]]){ScreenOut o;o.ndc=in.pos;o.position=float4(in.pos,0.0,1.0);return o;}
fragment float4 fs_smooth(ScreenOut in [[stage_in]],constant U0& u [[buffer(1)]],texture2d<float> tex0 [[texture(0)]]){
    int2 size=int2(tex0.get_width(),tex0.get_height()),p=int2(in.position.xy);
    float4 c=tex0.read(uint2(p));if(c.a==0.0)return c;
    float d=c.r,px=u.cfg.x/((d+u.ref.x)*u.cam.x)*u.cam.z*0.5/max(u.ref.y,1.0);
    int radius=int(clamp(px*1.5,1.0,12.0));float sigma=max(float(radius)*0.5,0.5);
    int2 dir=int2(u.pass.xy);float sum=d,wsum=1.0,seed=c.a;
    for(int i=1;i<=12;++i){
        if(i>radius)break;
        for(int s=-1;s<=1;s+=2){
            float4 n=tex0.read(uint2(clamp(p+dir*(i*s),int2(0),size-1)));
            if(n.a==0.0)continue;
            float dz=(n.r-d)/(u.cfg.x*2.0);float w=exp(-float(i*i)/(2.0*sigma*sigma)-dz*dz);
            sum+=n.r*w;seed+=n.a*w;wsum+=w;
        }
    }
    return float4(sum/wsum,c.g,c.b,seed/wsum);
}
static float3 viewAt(constant U0& u,float2 s,float d){d+=u.ref.x;return float3(s.x*u.cam.x*d,s.y*u.cam.y*d,-d);}
static float3 blackbody(float t){return float3(1.0,clamp(t*1.4-0.35,0.0,1.0)*0.85,clamp(t*2.0-1.4,0.0,1.0)*0.6);}
fragment DepthOut fs_composite(ScreenOut in [[stage_in]],constant U0& u [[buffer(1)]],texture2d<float> tex0 [[texture(0)]],
                             texture2d<float> tex1 [[texture(1)]],texture2d<float> tex2 [[texture(2)]]){
    float sc=max(u.ref.y,1.0);
    float2 ndc=in.ndc,dx=dfdx(ndc)*sc,dy=dfdy(ndc)*sc;
    int2 size=int2(tex0.get_width(),tex0.get_height()),p=min(int2(in.position.xy/sc),size-1),fp=int2(in.position.xy);
    float4 c=tex0.read(uint2(p));if(c.a==0.0)discard_fragment();
    float3 p0=viewAt(u,ndc,c.r);
    float4 r=tex0.read(uint2(min(p+int2(1,0),size-1))),l=tex0.read(uint2(max(p-int2(1,0),int2(0))));
    float4 t0=tex0.read(uint2(min(p+int2(0,1),size-1))),b=tex0.read(uint2(max(p-int2(0,1),int2(0))));
    float3 ex=r.a>0.0?viewAt(u,ndc+dx,r.r)-p0:float3(0),wx=l.a>0.0?p0-viewAt(u,ndc-dx,l.r):float3(0);
    float3 ey=t0.a>0.0?viewAt(u,ndc+dy,t0.r)-p0:float3(0),wy=b.a>0.0?p0-viewAt(u,ndc-dy,b.r):float3(0);
    float3 ddx=(r.a==0.0||(l.a>0.0&&abs(wx.z)<abs(ex.z)))?wx:ex;
    float3 ddy=(t0.a==0.0||(b.a>0.0&&abs(wy.z)<abs(ey.z)))?wy:ey;
    float3 v=normalize(-p0);
    float3 n=cross(ddx,ddy);n=dot(n,n)>1e-20?normalize(n):v;if(dot(n,v)<0.0)n=-n;
    int m=int(c.b+0.5);float4 look=u.mats[m*2],heat=u.mats[m*2+1];
    float4 t=tex1.read(uint2(p));float th=t.a;float3 tint=th>0.0?t.rgb/th:look.rgb;
    float3 L=normalize(u.light.xyz);float diff=max(dot(n,L),0.0);
    float spec=pow(max(dot(n,normalize(L+v)),0.0),96.0)*0.8;
    float fres=0.02+0.98*pow(1.0-max(dot(n,v),0.0),5.0);
    float3 R=reflect(-v,n);float3 sky=mix(float3(0.32,0.36,0.42),float3(0.62,0.76,0.95),clamp(R.y*0.5+0.5,0.0,1.0));
    float3 trans=exp(-(float3(1.0)-tint)*heat.w*th);
    float cover=1.0-exp(-th*heat.w*0.5);
    float3 behind=tint*(u.light.w+0.4*diff);float alpha=max(look.a,cover);
    if(u.pass.z>0.5){
        int2 o=clamp(fp+int2(n.xy*u.pass.w*min(th*4.0,1.0)),int2(0),int2(tex2.get_width(),tex2.get_height())-1);
        behind=tex2.read(uint2(o)).rgb*trans;alpha=1.0;
    }
    float hot=heat.y>heat.z?clamp((c.g-heat.z)/(heat.y-heat.z),0.0,1.0):0.0;
    float3 body=look.rgb*(u.light.w+diff)*mix(1.0,0.25,hot*step(0.001,heat.x));
    float3 col=mix(behind,body,look.a);
    col=mix(col,sky,fres*(1.0-look.a*0.7))+spec*float3(1.0)*(1.0-0.6*look.a);
    col+=blackbody(hot)*heat.x*(hot*hot*hot*hot*0.12+hot*1.4*smoothstep(0.76,0.81,c.a));
    float4 clip=u.proj*float4(p0,1.0);float z=clip.z/clip.w;
    DepthOut o;o.depth=u.cfg.y>0.5?z:z*0.5+0.5;o.color=float4(col,clamp(alpha+fres*0.5,0.0,1.0));return o;
})");
}
