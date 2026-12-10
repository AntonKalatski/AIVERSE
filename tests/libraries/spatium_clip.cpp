#include "engine/spatial/HomogeneousClip.h"
#include "engine/spatial/HomogeneousClipShader.h"
#include <array>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <string_view>
#include <vector>
using namespace aiverse::spatial;
struct Vec4 {float x,y,z,w;};
struct alignas(16) Case {
    std::array<float,16> matrix{};
    std::array<float,4> lo{},hi{};
    std::array<uint32_t,4> info{};
};
static_assert(sizeof(Case)==112);
static void check(bool ok){if(!ok){std::cerr<<"SPATIUM clip parity failure\n";std::exit(1);}}
static Vec4 corner(const Case& r,unsigned c){
    const float x=c&1u?r.hi[0]:r.lo[0],y=c&2u?r.hi[1]:r.lo[1],z=c&4u?r.hi[2]:r.lo[2];
    const auto& m=r.matrix;
    auto row=[&](unsigned i){return m[i]*x+m[i+4]*y+m[i+8]*z+m[i+12];};
    return {row(0),row(1),row(2),row(3)};
}
static bool legacy(const Case& r){
    unsigned out[6]={};
    for(unsigned c=0;c<8;++c){
        const auto q=corner(r,c);
        if(!std::isfinite(q.x)||!std::isfinite(q.y)||!std::isfinite(q.z)||!std::isfinite(q.w))return false;
        out[0]+=q.x< -q.w;out[1]+=q.x>q.w;
        out[2]+=q.y< -q.w;out[3]+=q.y>q.w;
        out[4]+=q.z<(r.info[0]?0.f:-q.w);out[5]+=q.z>q.w;
    }
    for(unsigned n:out)if(n==8)return true;
    return false;
}
int main(int argc,char** argv){
    const std::string_view mode=argc==2?argv[1]:"";
    if(mode=="--glsl"){
        std::cout<<"#version 310 es\nprecision highp float;\nprecision highp int;\nlayout(local_size_x=64) in;\n"
            <<homogeneousClipShader(false)<<R"GLSL(
struct Row {mat4 clip;vec4 lo,hi;uvec4 info;};
layout(std430,binding=0) readonly buffer InputRows{Row rows[];};
layout(std430,binding=1) writeonly buffer OutputRows{uint results[];};
void main(){uint i=gl_GlobalInvocationID.x;if(i>=uint(rows.length()))return;
    Row r=rows[i];results[i]=spatiumClipOutside(r.clip,r.lo.xyz,r.hi.xyz,r.info.x!=0u)?1u:0u;}
)GLSL";
        return 0;
    }
    std::vector<Case> cases;
    size_t rejects=0,retains=0;
    auto verify=[&](Case r){
        for(uint32_t d=0;d<2;++d){
            r.info[0]=d;
            const bool expected=legacy(r);
            check(homogeneousBoxOutside([&](unsigned c){return corner(r,c);},
                d?ClipDepth::ZeroToOne:ClipDepth::MinusOneToOne)==expected);
            r.info[1]=expected?1u:0u;
            cases.push_back(r);rejects+=expected;retains+=!expected;
        }
    };
    Case identity;identity.matrix={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
    for(int x=-4;x<=4;++x)for(int y=-4;y<=4;++y)for(int z=-4;z<=4;++z){
        auto r=identity;r.lo={float(x)*.5f,float(y)*.5f,float(z)*.5f,0};
        r.hi={r.lo[0]+.5f,r.lo[1]+.5f,r.lo[2]+.5f,0};verify(r);
    }
    uint32_t seed=1234567;
    auto random=[&](){seed^=seed<<13u;seed^=seed>>17u;seed^=seed<<5u;return seed;};
    // Dyadic values make matrix arithmetic exact in both CPU and GPU probes.
    for(unsigned i=0;i<8192;++i){
        Case r;
        for(auto& m:r.matrix)m=float(int(random()%17)-8)*.25f;
        for(unsigned a=0;a<3;++a){r.lo[a]=float(int(random()%65)-32)*.25f;r.hi[a]=r.lo[a]+float(random()%17)*.25f;}
        verify(r);
    }
    for(float invalid:{std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity(),-std::numeric_limits<float>::infinity()}){
        auto r=identity;r.matrix[0]=invalid;verify(r);
        r=identity;r.lo={2,0,0,0};r.hi={invalid,0,0,0};verify(r);
    }
    check(!homogeneousBoxOutside([](unsigned c){return Vec4{2,0,0,c==7?std::numeric_limits<float>::quiet_NaN():1.f};},ClipDepth::MinusOneToOne));
    check(rejects>0&&retains>0);
    if(mode=="--cases"){
        std::cout.write(reinterpret_cast<const char*>(cases.data()),std::streamsize(cases.size()*sizeof(Case)));
        return 0;
    }
    std::cout<<"SPATIUM homogeneous clip CPU parity PASS cases="<<cases.size()<<" rejected="<<rejects<<" retained="<<retains<<'\n';
}
