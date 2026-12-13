// Backend-neutral local shadow receiver sampling. Explicit shader helper
// only; the owning lighting permutation must bind a current certified
// packet and supply its ordinary fallback when visibility is negative.
#pragma once
#include "VirtualShadowLocalSampling.h"
#include <string>

namespace aiverse::render::local_vsm_sampling_shader {
inline constexpr char glslStruct[]=R"(
struct LocalVsmFace { vec4 right,up,forward,params; };
struct LocalVsmSampleU {
    vec4 position,layoutInfo;
    LocalVsmFace faces[6];
};
)";
inline constexpr char metalStruct[]=R"(
struct LocalVsmFace { float4 right,up,forward,params; };
struct LocalVsmSampleU {
    float4 position,layoutInfo;
    LocalVsmFace faces[6];
};
)";
inline constexpr char body[]=R"(
LVS_FN int localVsmPointFace(vec3 d){
    if(!LVS_FINITE(d))return -1;
    vec3 a=abs(d);
    if(max(max(a.x,a.y),a.z)<=0.0)return -1;
    if(a.x>=a.y&&a.x>=a.z)return d.x>=0.0?0:1;
    if(a.y>=a.z)return d.y>=0.0?2:3;
    return d.z>=0.0?4:5;
}
LVS_FN bool localVsmProject(LocalVsmFace f,vec3 d,LVS_OUT_VEC2 uv,LVS_OUT_FLOAT depth){
    float z=dot(f.forward.xyz,d),n=f.params.x,farPlane=f.params.y,t=f.params.z;
    if(f.params.w<0.0||!(z>=n&&z<=farPlane&&n>0.0&&farPlane>n&&t>0.0))return false;
    uv=vec2(dot(f.right.xyz,d),dot(f.up.xyz,d))/(z*t)*.5+.5;
    depth=farPlane/(farPlane-n)*(1.0-n/z);
    return LVS_FINITE(vec3(uv,depth));
}
LVS_FN float localVsmStoredDepth(LVS_U,int layer,ivec2 texel,LVS_TEXTURES){
    if(layer<0||layer>=16||LVS_OUTSIDE(texel))return -1.0;
    ivec2 page=texel/128,local=texel-page*128;
    ivec4 entry=ivec4(floor(LVS_TABLE(page,layer)*255.0+.5));
    int slot=entry.x+entry.y*256;
    int columns=int(u.layoutInfo.x),rows=int(u.layoutInfo.y);
    if(columns<1||rows<1||entry.w<128||entry.z!=0||slot<0||
       slot>=int(u.layoutInfo.z)||slot>=columns*rows)return -1.0;
    int top=slot/columns;
    ivec2 physical=ivec2((slot%columns)*128+local.x,
        u.layoutInfo.w>.5?top*128+127-local.y:(rows-1-top)*128+local.y);
    float z=LVS_ATLAS(physical);
    return z>=0.0&&z<=1.0?z:-1.0;
}
LVS_FN float localVsmVisibility(LVS_U,vec3 world,float bias,LVS_TEXTURES){
    if((u.position.w!=1.0&&u.position.w!=2.0)||!LVS_FINITE(vec4(world,bias))||
       !(bias>=0.0&&bias<=.05))return -1.0;
    vec3 delta=world-u.position.xyz;
    bool point=u.position.w==2.0;
    int face=point?localVsmPointFace(delta):0;
    if(face<0)return -1.0;
    LocalVsmFace src=u.faces[face];
    vec2 uv;float depth;
    if(!localVsmProject(src,delta,uv,depth)||LVS_UV_OUTSIDE(uv))return -1.0;
    float radius=length(delta);
    if(!LVS_FINITE(vec2(radius,depth)))return -1.0;
    vec2 center=uv*16384.0-.5;
    ivec2 base=ivec2(floor(center));
    float result=0.0,weight=0.0;
    for(int y=-1;y<=2;++y)for(int x=-1;x<=2;++x){
        ivec2 tap=base+ivec2(x,y);
        vec2 w=max(vec2(0.0),2.0-abs(vec2(tap)-center));
        float a=w.x*w.y;
        if(a<=0.0)continue;
        int target=face;
        float compare=depth;
        if(point){
            vec2 q=2.0*(vec2(tap)+.5)/16384.0-1.0;
            vec3 ray=src.forward.xyz+src.right.xyz*q.x+src.up.xyz*q.y;
            target=localVsmPointFace(ray);
            if(target<0)return -1.0;
            vec2 targetUv;
            if(!localVsmProject(u.faces[target],normalize(ray)*radius,targetUv,compare))return -1.0;
            if(target!=face)tap=ivec2(clamp(targetUv*16384.0,vec2(0.0),vec2(16383.0)));
        }
        float stored=localVsmStoredDepth(u,int(u.faces[target].params.w),tap,atlas,table);
        if(stored<0.0||!(compare>=0.0&&compare<=1.0))return -1.0;
        result+=step(compare-bias,stored)*a;weight+=a;
    }
    return weight>0.0?result/weight:-1.0;
}
)";
inline std::string glslHelpers(){
    return std::string(R"(
#define LVS_FN
#define LVS_U LocalVsmSampleU u
#define LVS_OUT_VEC2 out vec2
#define LVS_OUT_FLOAT out float
#define LVS_FINITE(v) (!any(isnan(v))&&!any(isinf(v)))
#define LVS_OUTSIDE(v) (any(lessThan(v,ivec2(0)))||any(greaterThanEqual(v,ivec2(16384))))
#define LVS_UV_OUTSIDE(v) (any(lessThan(v,vec2(0.0)))||any(greaterThan(v,vec2(1.0))))
#define LVS_TEXTURES highp sampler2D atlas,highp sampler2DArray table
#define LVS_TABLE(p,l) texelFetch(table,ivec3(p,l),0)
#define LVS_ATLAS(p) texelFetch(atlas,p,0).r
)")+body+R"(
#undef LVS_FN
#undef LVS_U
#undef LVS_OUT_VEC2
#undef LVS_OUT_FLOAT
#undef LVS_FINITE
#undef LVS_OUTSIDE
#undef LVS_UV_OUTSIDE
#undef LVS_TEXTURES
#undef LVS_TABLE
#undef LVS_ATLAS
)";
}
inline std::string metalHelpers(){
    return std::string(R"(
#define vec2 float2
#define vec3 float3
#define vec4 float4
#define ivec2 int2
#define ivec4 int4
#define LVS_FN inline
#define LVS_U constant LocalVsmSampleU& u
#define LVS_OUT_VEC2 thread float2&
#define LVS_OUT_FLOAT thread float&
#define LVS_FINITE(v) all(isfinite(v))
#define LVS_OUTSIDE(v) (any((v)<int2(0))||any((v)>=int2(16384)))
#define LVS_UV_OUTSIDE(v) (any((v)<float2(0.0))||any((v)>float2(1.0)))
#define LVS_TEXTURES depth2d<float> atlas,texture2d_array<float,access::read> table
#define LVS_TABLE(p,l) table.read(uint2(p),uint(l),0)
#define LVS_ATLAS(p) atlas.sample(localVsmNearest,(float2(p)+.5)/(u.layoutInfo.xy*128.0),metal::level(0))
constexpr sampler localVsmNearest(coord::normalized,address::clamp_to_edge,filter::nearest);
)")+body+R"(
#undef LVS_FN
#undef LVS_U
#undef LVS_OUT_VEC2
#undef LVS_OUT_FLOAT
#undef LVS_FINITE
#undef LVS_OUTSIDE
#undef LVS_UV_OUTSIDE
#undef LVS_TEXTURES
#undef LVS_TABLE
#undef LVS_ATLAS
#undef vec2
#undef vec3
#undef vec4
#undef ivec2
#undef ivec4
)";
}
} // namespace aiverse::render::local_vsm_sampling_shader
