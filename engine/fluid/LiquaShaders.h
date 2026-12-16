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
//        z number of clip boxes (0 none)
//        w number of fade circles (0..2): particle zones (LiquaZone) at boxes[14 + i] = (x, z, radius, width); the
//          surface covers the NEREID mesh under it at 40 % (the mesh keeps the lake's colour, the particles add
//          their shape, highlights and splashes), fades out over [radius - width, radius] and stays cut to
//          radius + width, so it meets the mesh around the zone without a rim; liquid farther away is not touched
// mats:  per material two rows: (colour rgb, opacity), (emission, hot C, cold C, absorption per m)
// boxes: up to 8 world boxes (lo, hi) the liquid is cut to: splats stop flat at a container's glass instead of
//        bulging through it (the volumes' simulation boxes; particles never leave them).
#define AIVERSE_LIQUA_GLSL_UNIFORMS \
    "layout(std140) uniform U0 {mat4 view;mat4 proj;vec4 cfg;vec4 cam;vec4 light;vec4 pass;vec4 ref;vec4 mats[16];" \
    "vec4 boxes[16];};\n"
#define AIVERSE_LIQUA_MSL_UNIFORMS \
    "struct U0 {float4x4 view;float4x4 proj;float4 cfg;float4 cam;float4 light;float4 pass;float4 ref;float4 mats[16];" \
    "float4 boxes[16];};\n"

// Ray parameter range [t0, t1] (t = 1 at the splat's front point vp, view space, camera at the origin; tBack at its
// back point) that lies inside a clip box; the nearest box wins. Returns false when the chord misses every box.
#define AIVERSE_LIQUA_GLSL_CLIP \
    "bool clipChord(vec3 vp,float tBack,out float t0,out float t1){\n" \
    "  int n=int(ref.z+0.5);t0=1.0;t1=tBack;if(n<=0)return true;\n" \
    "  vec3 o=view[3].xyz,c=-vec3(dot(view[0].xyz,o),dot(view[1].xyz,o),dot(view[2].xyz,o));\n" \
    "  vec3 d=vec3(dot(view[0].xyz,vp),dot(view[1].xyz,vp),dot(view[2].xyz,vp));\n" \
    "  vec3 inv=1.0/(abs(d)+vec3(1e-9))*sign(d+vec3(1e-12));bool hit=false;float best=1e30,far=0.0;\n" \
    "  for(int i=0;i<8;++i){if(i>=n)break;\n" \
    "    vec3 a=(boxes[i*2].xyz-c)*inv,b=(boxes[i*2+1].xyz-c)*inv,lo=min(a,b),hi=max(a,b);\n" \
    "    float e=max(max(max(lo.x,lo.y),lo.z),1.0),x=min(min(min(hi.x,hi.y),hi.z),tBack);\n" \
    "    if(e<=x&&e<best){best=e;far=x;hit=true;}}\n" \
    "  t0=best;t1=far;return hit;}\n"
#define AIVERSE_LIQUA_MSL_CLIP \
    "static bool clipChord(constant U0& u,float3 vp,float tBack,thread float& t0,thread float& t1){\n" \
    "  int n=int(u.ref.z+0.5);t0=1.0;t1=tBack;if(n<=0)return true;\n" \
    "  float3 o=u.view[3].xyz,c=-float3(dot(u.view[0].xyz,o),dot(u.view[1].xyz,o),dot(u.view[2].xyz,o));\n" \
    "  float3 d=float3(dot(u.view[0].xyz,vp),dot(u.view[1].xyz,vp),dot(u.view[2].xyz,vp));\n" \
    "  float3 inv=1.0/(abs(d)+float3(1e-9))*sign(d+float3(1e-12));bool hit=false;float best=1e30,far=0.0;\n" \
    "  for(int i=0;i<8;++i){if(i>=n)break;\n" \
    "    float3 a=(u.boxes[i*2].xyz-c)*inv,b=(u.boxes[i*2+1].xyz-c)*inv,lo=min(a,b),hi=max(a,b);\n" \
    "    float e=max(max(max(lo.x,lo.y),lo.z),1.0),x=min(min(min(hi.x,hi.y),hi.z),tBack);\n" \
    "    if(e<=x&&e<best){best=e;far=x;hit=true;}}\n" \
    "  t0=best;t1=far;return hit;}\n"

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

// Depth of the actual indexed front surface. Keep the same relative
// half-float convention and Water slot as the sphere depth pass.
inline constexpr const char* kMeshVertex = R"(
precision highp float;
layout(location=0) in vec3 position;
)" AIVERSE_LIQUA_GLSL_UNIFORMS R"(
out float depthOffset;
void main(){
    vec4 p=view*vec4(position,1.0);
    depthOffset=-p.z-ref.x;
    gl_Position=proj*p;
})";

inline constexpr const char* kMeshFragment = R"(
precision highp float;
in float depthOffset;
layout(location=0) out vec4 frag;
void main(){frag=vec4(depthOffset,20.0,0.0,1.0);}
)";

inline constexpr const char* kDepthFragment = R"(
precision highp float;
)" AIVERSE_LIQUA_GLSL_UNIFORMS AIVERSE_LIQUA_GLSL_CLIP R"(
in vec2 q;
in vec3 centre;
flat in float temperature;
flat in float material;
flat in float seed;
layout(location=0) out vec4 frag;
void main(){
    float r2=dot(q,q);if(r2>1.0)discard;
    float hz=sqrt(1.0-r2)*cfg.x,t0,t1;
    vec3 vp=centre+vec3(q*cfg.x,hz);
    if(!clipChord(vp,(centre.z-hz)/vp.z,t0,t1))discard;
    vp*=t0;
    vec4 clip=proj*vec4(vp,1.0);float z=clip.z/clip.w;
    gl_FragDepth=cfg.y>0.5?z:z*0.5+0.5;
    frag=vec4(-vp.z-ref.x,temperature,material,1.0);
})";

inline constexpr const char* kThicknessFragment = R"(
precision highp float;
)" AIVERSE_LIQUA_GLSL_UNIFORMS AIVERSE_LIQUA_GLSL_CLIP R"(
in vec2 q;
in vec3 centre;
flat in float temperature;
flat in float material;
layout(location=0) out vec4 frag;
void main(){
    float r2=dot(q,q);if(r2>1.0)discard;
    float hz=sqrt(1.0-r2)*cfg.x,t0,t1;
    vec3 vp=centre+vec3(q*cfg.x,hz);
    if(!clipChord(vp,(centre.z-hz)/vp.z,t0,t1))discard;
    float len=(t1-t0)*(-vp.z)*cfg.z;
    vec4 m=mats[int(material+0.5)*2];
    frag=vec4(m.rgb*len,len);
})";

inline constexpr const char* kScreenVertex = R"(
layout(location=0) in vec2 a_pos;
out vec2 ndc;
void main(){ndc=a_pos;gl_Position=vec4(a_pos,0.0,1.0);})";

// Narrow-range filter of the linear depth along pass.xy (Truong & Yuksel 2018, separable): neighbours more than
// one particle radius behind are clamped to that range and ones in front are ignored, so the bumps between
// particle spheres flatten while silhouettes and separate layers stay sharp. Kernel radius two projected particle
// radii (at most 24 target pixels); three rounds of horizontal + vertical. Empty pixels stay empty.
inline constexpr const char* kSmoothFragment = R"(
precision highp float;
precision highp int;
)" AIVERSE_LIQUA_GLSL_UNIFORMS R"(
uniform highp sampler2D tex0;
in vec2 ndc;
layout(location=0) out vec4 frag;
void main(){
    ivec2 p=ivec2(gl_FragCoord.xy),size=textureSize(tex0,0);
    vec4 c=texelFetch(tex0,p,0);bool valid=c.r>0.0;
    float d=c.r,px=cfg.x/(((valid?d:0.0)+ref.x)*cam.x)*cam.z*0.5/max(ref.y,1.0);
    int radius=int(clamp(px*2.5,1.0,24.0));float sigma=max(float(radius)*0.5,0.5),mu=cfg.x*1.5;
    float cs=max(px*0.35,0.5);int crad=int(min(ceil(cs*2.5),24.0)),reach=max(radius,crad);
    ivec2 dir=ivec2(pass.xy);float sum=valid?d:0.0,wsum=valid?1.0:0.0,cov=c.a,cw=1.0,best=1e9,tsum=valid?c.g:0.0;vec2 gb=c.gb;
    for(int i=1;i<=24;++i){
        if(i>reach)break;
        float w=exp(-float(i*i)/(2.0*sigma*sigma)),wc=exp(-float(i*i)/(2.0*cs*cs));
        for(int s=-1;s<=1;s+=2){
            vec4 n=texelFetch(tex0,clamp(p+dir*(i*s),ivec2(0),size-1),0);
            if(i<=crad){cov+=n.a*wc;cw+=wc;}
            if(i>radius||n.r<=0.0)continue;
            if(valid){if(n.r<d-mu)continue;sum+=min(n.r,d+mu)*w;tsum+=(abs(n.b-c.b)<0.5?n.g:c.g)*w;wsum+=w;}
            else{sum+=n.r*w;wsum+=w;if(float(i)<best){best=float(i);gb=n.gb;}}
        }
    }
    cov/=cw;
    frag=wsum>0.0?vec4(sum/wsum,valid?tsum/wsum:gb.x,gb.y,cov):vec4(0.0,0.0,0.0,cov);
})";

// Composite. The surface is read with a depth-aware bilinear filter at fragCoord / divisor (no blocks at half
// resolution; the material index comes from the nearest texel), normals from its neighbours, thickness averaged
// over about one particle. Clear liquids: Beer-Lambert absorption of the refracted scene (pass.z: the opaque
// scene colour is bound) plus in-scattered body colour, Schlick Fresnel against a sky gradient, a sharp sun
// highlight with a soft lobe. Opaque ones (mud, lava crust): lit body with a wet sheen; hot ones glow.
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
// glow colour of molten rock by heat 0..1: dark red, orange, yellow-white
vec3 lavaRamp(float t){return mix(mix(vec3(0.45,0.03,0.0),vec3(1.0,0.30,0.03),smoothstep(0.0,0.55,t)),vec3(1.0,0.75,0.32),smoothstep(0.55,1.0,t));}
vec3 hash3(vec3 p){p=fract(p*vec3(0.1031,0.1030,0.0973));p+=dot(p,p.yxz+33.33);return fract((p.xxy+p.yxx)*p.zyx);}
float vnoise(vec3 p){
    vec3 i=floor(p),f=fract(p);f=f*f*(3.0-2.0*f);
    float a=hash3(i).x,b=hash3(i+vec3(1,0,0)).x,c=hash3(i+vec3(0,1,0)).x,d=hash3(i+vec3(1,1,0)).x;
    float e=hash3(i+vec3(0,0,1)).x,g=hash3(i+vec3(1,0,1)).x,h=hash3(i+vec3(0,1,1)).x,k=hash3(i+vec3(1,1,1)).x;
    return mix(mix(mix(a,b,f.x),mix(c,d,f.x),f.y),mix(mix(e,g,f.x),mix(h,k,f.x),f.y),f.z);
}
float fbm(vec3 p){return vnoise(p)*0.55+vnoise(p*2.03+3.1)*0.3+vnoise(p*4.1+7.7)*0.15;}
// distance to the nearest Voronoi cell border (F2 - F1) in world space: crust plates and the cracks between them
float cells(vec3 p){
    vec3 i=floor(p),f=fract(p);float d1=8.0,d2=8.0;
    for(int k=0;k<27;++k){
        vec3 g=vec3(float(k%3-1),float((k/3)%3-1),float(k/9-1)),r=g+hash3(i+g)-f;float d=dot(r,r);
        if(d<d1){d2=d1;d1=d;}else if(d<d2)d2=d;
    }
    return sqrt(d2)-sqrt(d1);
}
float near(vec4 s,vec4 r){return (s.r>0.0&&abs(s.r-r.r)<cfg.x*2.0)?1.0:0.0;}
vec4 surf(vec2 q){
    ivec2 mx=textureSize(tex0,0)-1;vec2 t=q-0.5;ivec2 b=ivec2(floor(t));vec2 f=t-vec2(b);
    vec4 s00=texelFetch(tex0,clamp(b,ivec2(0),mx),0),s10=texelFetch(tex0,clamp(b+ivec2(1,0),ivec2(0),mx),0);
    vec4 s01=texelFetch(tex0,clamp(b+ivec2(0,1),ivec2(0),mx),0),s11=texelFetch(tex0,clamp(b+ivec2(1,1),ivec2(0),mx),0);
    vec4 r=f.x<0.5?(f.y<0.5?s00:s01):(f.y<0.5?s10:s11);
    // coverage: bilinear over all four taps (blurred in the smoothing passes; its 0.5 line is the outline)
    float cov=mix(mix(s00.a,s10.a,f.x),mix(s01.a,s11.a,f.x),f.y);
    if(r.r<=0.0||cov<0.5)return vec4(0.0);
    float w00=(1.0-f.x)*(1.0-f.y)*near(s00,r),w10=f.x*(1.0-f.y)*near(s10,r);
    float w01=(1.0-f.x)*f.y*near(s01,r),w11=f.x*f.y*near(s11,r);
    vec4 v=(s00*w00+s10*w10+s01*w01+s11*w11)/max(w00+w10+w01+w11,1e-6);
    return vec4(v.r,v.g,r.b,cov);
}
void main(){
    float sc=max(ref.y,1.0);
    vec2 dx=dFdx(ndc)*sc,dy=dFdy(ndc)*sc,q=gl_FragCoord.xy/sc;
    ivec2 size=textureSize(tex0,0),fp=ivec2(gl_FragCoord.xy);
    vec4 c=surf(q);
    if(c.a==0.0)discard;
    vec3 p0=viewAt(ndc,c.r);
    float px=cfg.x/((c.r+ref.x)*cam.x)*cam.z*0.5/sc,ns=clamp(px*0.5,1.0,6.0);
    dx*=ns;dy*=ns;
    vec4 r=surf(q+vec2(ns,0.0)),l=surf(q-vec2(ns,0.0)),u=surf(q+vec2(0.0,ns)),b=surf(q-vec2(0.0,ns));
    vec3 ex=r.a>0.0?viewAt(ndc+dx,r.r)-p0:vec3(0),wx=l.a>0.0?p0-viewAt(ndc-dx,l.r):vec3(0);
    vec3 ey=u.a>0.0?viewAt(ndc+dy,u.r)-p0:vec3(0),wy=b.a>0.0?p0-viewAt(ndc-dy,b.r):vec3(0);
    vec3 ddx=(r.a==0.0||(l.a>0.0&&abs(wx.z)<abs(ex.z)))?wx:ex;
    vec3 ddy=(u.a==0.0||(b.a>0.0&&abs(wy.z)<abs(ey.z)))?wy:ey;
    vec3 v=normalize(-p0);
    vec3 n=cross(ddx,ddy);n=dot(n,n)>1e-20?normalize(n):v;if(dot(n,v)<0.0)n=-n;
    int m=int(c.b+0.5);vec4 look=mats[m*2],heat=mats[m*2+1];
    vec4 t=vec4(0.0);
    // centre + two rings of 6 (0.75 and 1.5 splat radii, the outer ring turned by 30 degrees)
    t=texelFetch(tex1,clamp(ivec2(q),ivec2(0),size-1),0);
    for(int k=0;k<12;++k){
        float a=float(k)*1.0471976+(k<6?0.0:0.5235988);
        vec2 o=vec2(cos(a),sin(a))*max(px*(k<6?0.75:1.5),float(k<6?1:2));
        t+=texelFetch(tex1,clamp(ivec2(q+o),ivec2(0),size-1),0);
    }
    t/=13.0;float th=t.a;vec3 tint=th>0.0?t.rgb/th:look.rgb;
    float edge=smoothstep(0.5,0.62,c.a);   // anti-aliased outline from the blurred coverage
    vec3 L=normalize(light.xyz),H=normalize(L+v);
    float ndl=max(dot(n,L),0.0),ndv=max(dot(n,v),0.0),ndh=max(dot(n,H),0.0);
    float spec=pow(ndh,512.0)*3.0+pow(ndh,48.0)*0.25;
    float fres=0.02+0.98*pow(1.0-ndv,5.0);
    vec3 R=reflect(-v,n);float up=clamp(R.y*0.5+0.5,0.0,1.0);
    vec3 sky=mix(vec3(0.42,0.46,0.50),mix(vec3(0.62,0.74,0.88),vec3(0.36,0.55,0.86),up),smoothstep(0.35,0.7,up));
    vec3 trans=exp(-(vec3(1.0)-tint)*heat.w*th);
    vec3 deep=tint*0.42*(light.w+0.6*ndl);
    vec3 behind=mix(deep,tint*(light.w+0.4*ndl),0.35);float alpha=max(look.a,1.0-exp(-th*heat.w*0.5));
    if(pass.z>0.5){
        ivec2 o=clamp(fp+ivec2(n.xy*pass.w*min(th*4.0,1.0)),ivec2(0),textureSize(tex2,0)-1);
        behind=texelFetch(tex2,o,0).rgb*trans+deep*(vec3(1.0)-trans);alpha=1.0;
    }
    float hot=heat.y>heat.z?clamp((c.g-heat.z)/(heat.y-heat.z),0.0,1.0):0.0;
    vec3 body=look.rgb*(light.w+ndl);
    float crack=0.0,glow=0.0;
    if(look.a>0.5){   // opaque bodies: world-space plates (crust on lava, clods in mud)
        vec3 o=p0-view[3].xyz,w=vec3(dot(view[0].xyz,o),dot(view[1].xyz,o),dot(view[2].xyz,o));
        float e=cells(w*1.8+0.35*vec3(fbm(w*2.3),fbm(w*2.3+5.2),fbm(w*2.3+9.7)));
        if(heat.x>0.001){
            // hot lava is a glowing melt; as it cools a dark crust of broken plates closes over it and only the
            // cracks between the plates still glow, thinner and dimmer the colder it gets
            float fb=fbm(w*1.7),melt=smoothstep(0.62,0.9,hot+0.18*(fb-0.5));
            crack=(1.0-smoothstep(0.0,0.015+0.09*hot,e))*smoothstep(0.3,0.55,fb+0.25*hot)*hot*(1.0-melt);
            body*=(1.0-melt)*(1.0-0.6*crack);
            glow=melt*(0.8+0.5*fb)*hot+crack*1.3+hot*hot*hot*0.06;
        }else body*=0.9+0.14*smoothstep(0.05,0.6,e)+0.05*sin(dot(w,vec3(9.1,7.3,8.7)));
    }
    float sheen=look.a*(1.0-hot)*0.35;
    vec3 col=mix(behind,body,look.a);
    col=mix(col,sky,fres*(1.0-look.a*0.8))+vec3(spec)*((1.0-look.a)+sheen);
    col+=lavaRamp(hot*(0.7+0.3*crack))*heat.x*glow;
    int nz=int(ref.w+0.5);
    if(nz>0){
        vec3 o=p0-view[3].xyz,w=vec3(dot(view[0].xyz,o),dot(view[1].xyz,o),dot(view[2].xyz,o));
        float keep=1.0;
        for(int i=0;i<2;++i){if(i>=nz)break;vec4 zc=boxes[14+i];float dd=length(w.xz-zc.xy);
            if(dd<zc.z+zc.w)keep=min(keep,0.4*(1.0-smoothstep(zc.z-zc.w,zc.z,dd)));}
        edge*=keep;
        if(edge<=0.0)discard;
    }
    vec4 clip=proj*vec4(p0,1.0);float z=clip.z/clip.w;
    gl_FragDepth=cfg.y>0.5?z:z*0.5+0.5;
    frag=vec4(col,clamp(alpha+fres*0.5,0.0,1.0)*edge);
})";

inline constexpr const char* kMetal = AIVERSE_MSL_SOURCE(R"(
#include <metal_stdlib>
using namespace metal;
)" AIVERSE_LIQUA_MSL_UNIFORMS R"(
struct WaterIn {float3 pos [[attribute(0)]];};
struct WaterOut {float4 position [[position]];float depthOffset;};
vertex WaterOut vs_mesh(WaterIn in [[stage_in]],constant U0& u [[buffer(1)]]){
    float4 p=u.view*float4(in.pos,1.0);
    WaterOut o;o.position=u.proj*p;o.depthOffset=-p.z-u.ref.x;return o;
}
fragment float4 fs_mesh(WaterOut in [[stage_in]]){return float4(in.depthOffset,20.0,0.0,1.0);}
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
)" AIVERSE_LIQUA_MSL_CLIP R"(
fragment DepthOut fs_depth(SplatOut in [[stage_in]],constant U0& u [[buffer(1)]]){
    float r2=dot(in.q,in.q);if(r2>1.0)discard_fragment();
    float hz=sqrt(1.0-r2)*u.cfg.x,t0,t1;
    float3 vp=in.centre+float3(in.q*u.cfg.x,hz);
    if(!clipChord(u,vp,(in.centre.z-hz)/vp.z,t0,t1))discard_fragment();
    vp*=t0;
    float4 clip=u.proj*float4(vp,1.0);float z=clip.z/clip.w;
    DepthOut o;o.depth=u.cfg.y>0.5?z:z*0.5+0.5;o.color=float4(-vp.z-u.ref.x,in.temperature,in.material,1.0);return o;
}
fragment float4 fs_thickness(SplatOut in [[stage_in]],constant U0& u [[buffer(1)]]){
    float r2=dot(in.q,in.q);if(r2>1.0)discard_fragment();
    float hz=sqrt(1.0-r2)*u.cfg.x,t0,t1;
    float3 vp=in.centre+float3(in.q*u.cfg.x,hz);
    if(!clipChord(u,vp,(in.centre.z-hz)/vp.z,t0,t1))discard_fragment();
    float len=(t1-t0)*(-vp.z)*u.cfg.z;float4 m=u.mats[int(in.material+0.5)*2];
    return float4(m.rgb*len,len);
}
struct ScreenIn {float2 pos [[attribute(0)]];};
struct ScreenOut {float4 position [[position]];float2 ndc;};
vertex ScreenOut vs_screen(ScreenIn in [[stage_in]]){ScreenOut o;o.ndc=in.pos;o.position=float4(in.pos,0.0,1.0);return o;}
fragment float4 fs_smooth(ScreenOut in [[stage_in]],constant U0& u [[buffer(1)]],texture2d<float> tex0 [[texture(0)]]){
    int2 size=int2(tex0.get_width(),tex0.get_height()),p=int2(in.position.xy);
    float4 c=tex0.read(uint2(p));bool valid=c.r>0.0;
    float d=c.r,px=u.cfg.x/(((valid?d:0.0)+u.ref.x)*u.cam.x)*u.cam.z*0.5/max(u.ref.y,1.0);
    int radius=int(clamp(px*2.5,1.0,24.0));float sigma=max(float(radius)*0.5,0.5),mu=u.cfg.x*1.5;
    float cs=max(px*0.35,0.5);int crad=int(min(ceil(cs*2.5),24.0)),reach=max(radius,crad);
    int2 dir=int2(u.pass.xy);float sum=valid?d:0.0,wsum=valid?1.0:0.0,cov=c.a,cw=1.0,best=1e9,tsum=valid?c.g:0.0;float2 gb=c.gb;
    for(int i=1;i<=24;++i){
        if(i>reach)break;
        float w=exp(-float(i*i)/(2.0*sigma*sigma)),wc=exp(-float(i*i)/(2.0*cs*cs));
        for(int s=-1;s<=1;s+=2){
            float4 n=tex0.read(uint2(clamp(p+dir*(i*s),int2(0),size-1)));
            if(i<=crad){cov+=n.a*wc;cw+=wc;}
            if(i>radius||n.r<=0.0)continue;
            if(valid){if(n.r<d-mu)continue;sum+=min(n.r,d+mu)*w;tsum+=(abs(n.b-c.b)<0.5?n.g:c.g)*w;wsum+=w;}
            else{sum+=n.r*w;wsum+=w;if(float(i)<best){best=float(i);gb=n.gb;}}
        }
    }
    cov/=cw;
    return wsum>0.0?float4(sum/wsum,valid?tsum/wsum:gb.x,gb.y,cov):float4(0.0,0.0,0.0,cov);
}
static float3 viewAt(constant U0& u,float2 s,float d){d+=u.ref.x;return float3(s.x*u.cam.x*d,s.y*u.cam.y*d,-d);}
static float3 lavaRamp(float t){return mix(mix(float3(0.45,0.03,0.0),float3(1.0,0.30,0.03),smoothstep(0.0,0.55,t)),float3(1.0,0.75,0.32),smoothstep(0.55,1.0,t));}
static float3 hash3(float3 p){p=fract(p*float3(0.1031,0.1030,0.0973));p+=dot(p,p.yxz+33.33);return fract((p.xxy+p.yxx)*p.zyx);}
static float vnoise(float3 p){
    float3 i=floor(p),f=fract(p);f=f*f*(3.0-2.0*f);
    float a=hash3(i).x,b=hash3(i+float3(1,0,0)).x,c=hash3(i+float3(0,1,0)).x,d=hash3(i+float3(1,1,0)).x;
    float e=hash3(i+float3(0,0,1)).x,g=hash3(i+float3(1,0,1)).x,h=hash3(i+float3(0,1,1)).x,k=hash3(i+float3(1,1,1)).x;
    return mix(mix(mix(a,b,f.x),mix(c,d,f.x),f.y),mix(mix(e,g,f.x),mix(h,k,f.x),f.y),f.z);
}
static float fbm(float3 p){return vnoise(p)*0.55+vnoise(p*2.03+3.1)*0.3+vnoise(p*4.1+7.7)*0.15;}
static float cells(float3 p){
    float3 i=floor(p),f=fract(p);float d1=8.0,d2=8.0;
    for(int k=0;k<27;++k){
        float3 g=float3(float(k%3-1),float((k/3)%3-1),float(k/9-1)),r=g+hash3(i+g)-f;float d=dot(r,r);
        if(d<d1){d2=d1;d1=d;}else if(d<d2)d2=d;
    }
    return sqrt(d2)-sqrt(d1);
}
static float nearW(float4 s,float4 r,float lim){return (s.r>0.0&&abs(s.r-r.r)<lim)?1.0:0.0;}
static float4 surf(texture2d<float> tex0,float2 q,float lim){
    int2 mx=int2(tex0.get_width(),tex0.get_height())-1;float2 t=q-0.5;int2 b=int2(floor(t));float2 f=t-float2(b);
    float4 s00=tex0.read(uint2(clamp(b,int2(0),mx))),s10=tex0.read(uint2(clamp(b+int2(1,0),int2(0),mx)));
    float4 s01=tex0.read(uint2(clamp(b+int2(0,1),int2(0),mx))),s11=tex0.read(uint2(clamp(b+int2(1,1),int2(0),mx)));
    float4 r=f.x<0.5?(f.y<0.5?s00:s01):(f.y<0.5?s10:s11);
    float cov=mix(mix(s00.a,s10.a,f.x),mix(s01.a,s11.a,f.x),f.y);
    if(r.r<=0.0||cov<0.5)return float4(0.0);
    float w00=(1.0-f.x)*(1.0-f.y)*nearW(s00,r,lim),w10=f.x*(1.0-f.y)*nearW(s10,r,lim);
    float w01=(1.0-f.x)*f.y*nearW(s01,r,lim),w11=f.x*f.y*nearW(s11,r,lim);
    float4 v=(s00*w00+s10*w10+s01*w01+s11*w11)/max(w00+w10+w01+w11,1e-6);
    return float4(v.r,v.g,r.b,cov);
}
fragment DepthOut fs_composite(ScreenOut in [[stage_in]],constant U0& u [[buffer(1)]],texture2d<float> tex0 [[texture(0)]],
                             texture2d<float> tex1 [[texture(1)]],texture2d<float> tex2 [[texture(2)]]){
    float sc=max(u.ref.y,1.0),lim=u.cfg.x*2.0;
    float2 ndc=in.ndc,dx=dfdx(ndc)*sc,dy=dfdy(ndc)*sc,q=in.position.xy/sc;
    int2 size=int2(tex0.get_width(),tex0.get_height()),fp=int2(in.position.xy);
    float4 c=surf(tex0,q,lim);if(c.a==0.0)discard_fragment();
    float3 p0=viewAt(u,ndc,c.r);
    float px=u.cfg.x/((c.r+u.ref.x)*u.cam.x)*u.cam.z*0.5/sc,ns=clamp(px*0.5,1.0,6.0);
    dx*=ns;dy*=ns;
    float4 r=surf(tex0,q+float2(ns,0),lim),l=surf(tex0,q-float2(ns,0),lim);
    float4 t0=surf(tex0,q+float2(0,ns),lim),b=surf(tex0,q-float2(0,ns),lim);
    float3 ex=r.a>0.0?viewAt(u,ndc+dx,r.r)-p0:float3(0),wx=l.a>0.0?p0-viewAt(u,ndc-dx,l.r):float3(0);
    float3 ey=t0.a>0.0?viewAt(u,ndc+dy,t0.r)-p0:float3(0),wy=b.a>0.0?p0-viewAt(u,ndc-dy,b.r):float3(0);
    float3 ddx=(r.a==0.0||(l.a>0.0&&abs(wx.z)<abs(ex.z)))?wx:ex;
    float3 ddy=(t0.a==0.0||(b.a>0.0&&abs(wy.z)<abs(ey.z)))?wy:ey;
    float3 v=normalize(-p0);
    float3 n=cross(ddx,ddy);n=dot(n,n)>1e-20?normalize(n):v;if(dot(n,v)<0.0)n=-n;
    int m=int(c.b+0.5);float4 look=u.mats[m*2],heat=u.mats[m*2+1];
    float4 t=float4(0.0);
    t=tex1.read(uint2(clamp(int2(q),int2(0),size-1)));
    for(int k=0;k<12;++k){
        float a=float(k)*1.0471976+(k<6?0.0:0.5235988);
        float2 o=float2(cos(a),sin(a))*max(px*(k<6?0.75:1.5),float(k<6?1:2));
        t+=tex1.read(uint2(clamp(int2(q+o),int2(0),size-1)));
    }
    t/=13.0;float th=t.a;float3 tint=th>0.0?t.rgb/th:look.rgb;
    float edge=smoothstep(0.5,0.62,c.a);
    float3 L=normalize(u.light.xyz),H=normalize(L+v);
    float ndl=max(dot(n,L),0.0),ndv=max(dot(n,v),0.0),ndh=max(dot(n,H),0.0);
    float spec=pow(ndh,512.0)*3.0+pow(ndh,48.0)*0.25;
    float fres=0.02+0.98*pow(1.0-ndv,5.0);
    float3 R=reflect(-v,n);float up=clamp(R.y*0.5+0.5,0.0,1.0);
    float3 sky=mix(float3(0.42,0.46,0.50),mix(float3(0.62,0.74,0.88),float3(0.36,0.55,0.86),up),smoothstep(0.35,0.7,up));
    float3 trans=exp(-(float3(1.0)-tint)*heat.w*th);
    float3 deep=tint*0.42*(u.light.w+0.6*ndl);
    float3 behind=mix(deep,tint*(u.light.w+0.4*ndl),0.35);float alpha=max(look.a,1.0-exp(-th*heat.w*0.5));
    if(u.pass.z>0.5){
        int2 o=clamp(fp+int2(n.xy*u.pass.w*min(th*4.0,1.0)),int2(0),int2(tex2.get_width(),tex2.get_height())-1);
        behind=tex2.read(uint2(o)).rgb*trans+deep*(float3(1.0)-trans);alpha=1.0;
    }
    float hot=heat.y>heat.z?clamp((c.g-heat.z)/(heat.y-heat.z),0.0,1.0):0.0;
    float3 body=look.rgb*(u.light.w+ndl);
    float crack=0.0,glow=0.0;
    if(look.a>0.5){
        float3 o=p0-u.view[3].xyz,w=float3(dot(u.view[0].xyz,o),dot(u.view[1].xyz,o),dot(u.view[2].xyz,o));
        float e=cells(w*1.8+0.35*float3(fbm(w*2.3),fbm(w*2.3+5.2),fbm(w*2.3+9.7)));
        if(heat.x>0.001){
            // hot lava is a glowing melt; as it cools a dark crust of broken plates closes over it and only the
            // cracks between the plates still glow, thinner and dimmer the colder it gets
            float fb=fbm(w*1.7),melt=smoothstep(0.62,0.9,hot+0.18*(fb-0.5));
            crack=(1.0-smoothstep(0.0,0.015+0.09*hot,e))*smoothstep(0.3,0.55,fb+0.25*hot)*hot*(1.0-melt);
            body*=(1.0-melt)*(1.0-0.6*crack);
            glow=melt*(0.8+0.5*fb)*hot+crack*1.3+hot*hot*hot*0.06;
        }else body*=0.9+0.14*smoothstep(0.05,0.6,e)+0.05*sin(dot(w,float3(9.1,7.3,8.7)));
    }
    float sheen=look.a*(1.0-hot)*0.35;
    float3 col=mix(behind,body,look.a);
    col=mix(col,sky,fres*(1.0-look.a*0.8))+float3(spec)*((1.0-look.a)+sheen);
    col+=lavaRamp(hot*(0.7+0.3*crack))*heat.x*glow;
    int nz=int(u.ref.w+0.5);
    if(nz>0){
        float3 o=p0-u.view[3].xyz,w=float3(dot(u.view[0].xyz,o),dot(u.view[1].xyz,o),dot(u.view[2].xyz,o));
        float keep=1.0;
        for(int i=0;i<2;++i){if(i>=nz)break;float4 zc=u.boxes[14+i];float dd=length(w.xz-zc.xy);
            if(dd<zc.z+zc.w)keep=min(keep,0.4*(1.0-smoothstep(zc.z-zc.w,zc.z,dd)));}
        edge*=keep;
        if(edge<=0.0)discard_fragment();
    }
    float4 clip=u.proj*float4(p0,1.0);float z=clip.z/clip.w;
    DepthOut o;o.depth=u.cfg.y>0.5?z:z*0.5+0.5;o.color=float4(col,clamp(alpha+fres*0.5,0.0,1.0)*edge);return o;
})");
}
