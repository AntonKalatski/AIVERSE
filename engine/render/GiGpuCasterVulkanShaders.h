// Vulkan buffer-only compute mirrors the shared Metal caster ABI.
// These are complete GLSL450 sources for BufferPushConstants layout.
#pragma once

namespace aiverse::render {
#if defined(__EMSCRIPTEN__)
inline constexpr const char* kGiGpuClusterCasterScanGlsl = "";
#else
inline constexpr const char* kGiGpuClusterCasterScanGlsl=R"GLSL(#version 450
layout(local_size_x=64,local_size_y=1,local_size_z=1) in;
struct Selected { uint token,first,count,material,node,primitive,local,reserved; };
layout(set=0,binding=0,std430) readonly buffer SelectedRanges { Selected selected[]; };
layout(set=0,binding=1,std430) readonly buffer Counters { uint counters[]; };
layout(set=0,binding=2,std430) buffer Offsets { uint offsets[]; };
layout(set=0,binding=3,std430) buffer Status { uint status; };
layout(push_constant) uniform Params { mat4 world; uvec4 range,identity,indices,vertices; } p;
void main(){
    if(gl_GlobalInvocationID.x!=0u)return;
    offsets[0]=0u;
    uint count=counters[0],sum=0u;
    if(counters[1]!=0u||counters[3]!=0u||count==0u||count>p.range.x){
        atomicOr(status,1u);return;
    }
    for(uint i=0u;i<count;++i){
        Selected s=selected[i];
        if(s.token!=p.range.w||s.primitive!=p.identity.x||s.material!=p.identity.y||
           s.node<p.identity.z||s.node-p.identity.z>=p.identity.w||
           s.reserved!=0u||s.count==0u||s.count%3u!=0u||
           s.local>=p.indices.y||s.count>p.indices.y-s.local||
           s.first!=p.indices.x+s.local||s.count/3u>p.range.z-sum){
            atomicOr(status,1u);return;
        }
        sum+=s.count/3u;offsets[i+1u]=sum;
    }
}
)GLSL";
#endif
#if defined(__EMSCRIPTEN__)
inline constexpr const char* kGiGpuClusterCasterExpandGlsl = "";
#else
inline constexpr const char* kGiGpuClusterCasterExpandGlsl=R"GLSL(#version 450
layout(local_size_x=64,local_size_y=1,local_size_z=1) in;
struct Selected { uint token,first,count,material,node,primitive,local,reserved; };
struct Tri { vec4 a,b,c,albedo; };
layout(set=0,binding=0,std430) writeonly buffer Triangles { Tri tris[]; };
layout(set=0,binding=1,std430) readonly buffer Pool { uint pool[]; };
layout(set=0,binding=2,std430) readonly buffer SelectedRanges { Selected selected[]; };
layout(set=0,binding=3,std430) readonly buffer Counters { uint counters[]; };
layout(set=0,binding=4,std430) readonly buffer Offsets { uint offsets[]; };
layout(set=0,binding=5,std430) buffer Status { uint status; };
layout(push_constant) uniform Params { mat4 world; uvec4 range,identity,indices,vertices; } p;
void main(){
    uint id=gl_GlobalInvocationID.x;
    if(id>=p.range.z)return;
    Tri t=Tri(vec4(0),vec4(0),vec4(0),vec4(0));
    if(atomicAdd(status,0u)==0u){
        uint count=counters[0];
        if(count>0u&&count<=p.range.x&&id<offsets[count]){
            uint lo=0u,hi=count;
            while(lo+1u<hi){uint mid=lo+(hi-lo)/2u;if(offsets[mid]<=id)lo=mid;else hi=mid;}
            Selected s=selected[lo];
            uint first=s.first+(id-offsets[lo])*3u;
            vec4 v[3];bool good=true;
            for(uint k=0u;k<3u;++k){
                uint index=pool[first+k];
                if(index<p.indices.w||index-p.indices.w>=p.vertices.x){good=false;break;}
                uint at=(p.indices.z+index)*15u;
                vec4 w=p.world*vec4(uintBitsToFloat(pool[at]),uintBitsToFloat(pool[at+1u]),
                                      uintBitsToFloat(pool[at+2u]),1.0);
                if(any(isnan(w))||any(isinf(w))||any(greaterThan(abs(w.xyz),vec3(50000000.0)))){good=false;break;}
                v[k]=vec4(w.xyz,0.0);
            }
            if(good){t.a=v[0];t.b=v[1];t.c=v[2];}
            else atomicOr(status,1u);
        }
    }
    tris[p.range.y+id]=t;
}
)GLSL";
#endif
// Indexed model-relative pose stream; same 96-byte push ABI as Metal.
#if defined(__EMSCRIPTEN__)
inline constexpr const char* kGiGpuCasterExpandGlsl = "";
#else
inline constexpr const char* kGiGpuCasterExpandGlsl=R"GLSL(#version 450
layout(local_size_x=64,local_size_y=1,local_size_z=1) in;
struct Tri { vec4 a,b,c,albedo; };
layout(set=0,binding=0,std430) writeonly buffer Triangles { Tri tris[]; };
layout(set=0,binding=1,std430) readonly buffer Vertices { uint vertices[]; };
layout(set=0,binding=2,std430) readonly buffer Indices { uint indices[]; };
layout(set=0,binding=3,std430) buffer Status { uint status; };
layout(push_constant) uniform Params { mat4 world; uvec4 range,span; } p;
void main(){
    uint id=gl_GlobalInvocationID.x;
    if(id>=p.range.y)return;
    vec4 v[3];bool good=true;
    for(uint k=0u;k<3u;++k){
        uint index=indices[p.range.x+id*3u+k];
        if(index>=p.range.w||index<p.span.x||index-p.span.x>=p.span.y){good=false;break;}
        uint at=index*15u;
        vec4 w=p.world*vec4(uintBitsToFloat(vertices[at]),uintBitsToFloat(vertices[at+1u]),
                             uintBitsToFloat(vertices[at+2u]),1.0);
        if(any(isnan(w))||any(isinf(w))||any(greaterThan(abs(w.xyz),vec3(50000000.0)))){good=false;break;}
        v[k]=vec4(w.xyz,0.0);
    }
    Tri result=Tri(vec4(0),vec4(0),vec4(0),vec4(0));
    if(good){result.a=v[0];result.b=v[1];result.c=v[2];}
    else atomicOr(status,1u);
    tris[p.range.z+id]=result;
}
)GLSL";
#endif
#if defined(__EMSCRIPTEN__)
inline constexpr const char* kGiGpuCasterRefitGlsl = "";
#else
inline constexpr const char* kGiGpuCasterRefitGlsl=R"GLSL(#version 450
layout(local_size_x=64,local_size_y=1,local_size_z=1) in;
struct Tri { vec4 a,b,c,albedo; };
struct Node { vec4 lo,hi; uvec4 meta; };
layout(set=0,binding=0,std430) readonly buffer Triangles { Tri tris[]; };
layout(set=0,binding=1,std430) buffer Nodes { Node nodes[]; };
layout(set=0,binding=2,std430) buffer Status { uint status; };
layout(push_constant) uniform Params { uvec4 range; } p;
void main(){
    uint id=gl_GlobalInvocationID.x;
    if(id>=p.range.y)return;
    uint index=p.range.x+id;
    Node node=nodes[index];
    vec3 lo=vec3(1e30),hi=vec3(-1e30);
    if(node.meta.w!=0u){
        for(uint k=0u;k<node.meta.w;++k){
            Tri t=tris[node.meta.z+k];
            if(all(equal(t.a.xyz,t.b.xyz))&&all(equal(t.a.xyz,t.c.xyz)))continue;
            lo=min(lo,min(t.a.xyz,min(t.b.xyz,t.c.xyz)));
            hi=max(hi,max(t.a.xyz,max(t.b.xyz,t.c.xyz)));
        }
    }else{
        lo=min(nodes[node.meta.x].lo.xyz,nodes[node.meta.y].lo.xyz);
        hi=max(nodes[node.meta.x].hi.xyz,nodes[node.meta.y].hi.xyz);
    }
    node.lo=vec4(lo,0);node.hi=vec4(hi,0);nodes[index]=node;
    if(index==0u)atomicOr(status,0x80000000u);
}
)GLSL";
#endif
} // namespace aiverse::render
