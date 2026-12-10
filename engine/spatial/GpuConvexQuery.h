#pragma once
#include "GpuComputeKernel.h"
#include "libraries/include/aiverselib/algorithms/GeometryEPA.h"

namespace aiverse::spatial {

// GPU twin of the convex queries in aiverselib algorithms (SPATIUM stage 45):
// one thread per pair of convex point sets runs GJK distance (convexDistance)
// and, for intersecting pairs, EPA penetration (convexPenetration) in float.
//   status 1 Separated:    distance, witnessA, witnessB
//   status 2 Intersecting: depth, normal (from A-B outward, like convexEPA)
//   status 3 Indeterminate: budget/polytope limits or no strict EPA seed; the
//            host answers that pair with the double CPU functions.
// Parity: float vs double, so distances/depths agree within float tolerance
// and the separated/intersecting classification agrees except for pairs that
// touch within that tolerance. Point sets are limited to kGpuConvexMaxPoints.
inline constexpr uint32_t kGpuConvexMaxPoints=4096;
struct alignas(16) GpuConvexPair {
    std::array<uint32_t,4> info{}; // firstA, countA, firstB, countB (into the vertex buffer)
};
struct alignas(16) GpuConvexResult {
    std::array<uint32_t,4> info{}; // status (0 invalid, 1 separated, 2 intersecting, 3 indeterminate), GJK iterations, EPA iterations, 0
    std::array<float,4> a{};       // separated: witnessA xyz, distance; intersecting: normal xyz, depth
    std::array<float,4> b{};       // separated: witnessB xyz
};
static_assert(sizeof(GpuConvexPair)==16&&sizeof(GpuConvexResult)==48);
struct alignas(16) GpuConvexParams {
    std::array<uint32_t,4> info{};   // pairs, vertices, gjk budget, epa budget
    std::array<float,4> tolerance{}; // gjk tolerance, epa tolerance
};

namespace gpu_convex_detail {
inline constexpr char kDecl[]=R"S(
struct Pair { uvec4 info; };
struct Result { uvec4 info; vec4 a,b; };
// @functions
vec3 supportOf(uint first,uint count,vec3 d){
    vec3 best=verts[first].xyz;float score=dot(best,d);
    for(uint j=1u;j<count;++j){vec3 q=verts[first+j].xyz;float s=dot(q,d);if(s>score){best=q;score=s;}}
    return best;
}
vec3 closestOnTriangle(vec3 a,vec3 b,vec3 c,OUT(vec3) w){
    vec3 ab=b-a,ac=c-a,ap=-a;
    float d1=dot(ab,ap),d2=dot(ac,ap);
    if(d1<=0.0&&d2<=0.0){w=vec3(1.0,0.0,0.0);return a;}
    vec3 bp=-b;float d3=dot(ab,bp),d4=dot(ac,bp);
    if(d3>=0.0&&d4<=d3){w=vec3(0.0,1.0,0.0);return b;}
    float vc=d1*d4-d3*d2;
    if(vc<=0.0&&d1>=0.0&&d3<=0.0){float v=d1/(d1-d3);w=vec3(1.0-v,v,0.0);return a+ab*v;}
    vec3 cp=-c;float d5=dot(ab,cp),d6=dot(ac,cp);
    if(d6>=0.0&&d5<=d6){w=vec3(0.0,0.0,1.0);return c;}
    float vb=d5*d2-d1*d6;
    if(vb<=0.0&&d2>=0.0&&d6<=0.0){float v=d2/(d2-d6);w=vec3(1.0-v,0.0,v);return a+ac*v;}
    float va=d3*d6-d5*d4;
    if(va<=0.0&&(d4-d3)>=0.0&&(d5-d6)>=0.0){float v=(d4-d3)/((d4-d3)+(d5-d6));w=vec3(0.0,1.0-v,v);return b+(c-b)*v;}
    float den=1.0/(va+vb+vc),v=vb*den,u=vc*den;
    w=vec3(1.0-v-u,v,u);return a+ab*v+ac*u;
}
)S";
// GJK with the vertex/edge/triangle enumeration of convexDistance, then EPA
// with a bounded polytope (48 vertices, 96 faces).
inline constexpr char kBody[]=R"S(
    if(i>=p.info.x)return;
    Pair pr=pairs[i];
    Result res;res.info=uvec4(0u);res.a=vec4(0.0);res.b=vec4(0.0);
    uint fa=pr.info.x,na=pr.info.y,fb=pr.info.z,nb=pr.info.w;
    if(na==0u||nb==0u||fa+na>p.info.y||fb+nb>p.info.y||na>4096u||nb>4096u){results[i]=res;return;}
    float tol=p.tolerance.x;
    vec3 sw[4];vec3 sa[4];vec3 sb[4];float wt[4];
    sa[0]=supportOf(fa,na,vec3(1.0,0.0,0.0));sb[0]=supportOf(fb,nb,vec3(-1.0,0.0,0.0));sw[0]=sa[0]-sb[0];wt[0]=1.0;
    uint n=1u;vec3 v=sw[0];
    uint status=3u;uint it=0u;bool tetra=false;
    for(uint step=0u;step<p.info.z;++step){
        it=step+1u;
        float vv=dot(v,v);
        if(vv<=tol*tol){status=2u;break;}
        vec3 qa=supportOf(fa,na,-v),qb=supportOf(fb,nb,v),qw=qa-qb;
        bool repeat=false;for(uint j=0u;j<n;++j)if(all(equal(sw[j],qw)))repeat=true;
        if(repeat||vv-dot(v,qw)<=tol*sqrt(vv)){
            vec3 wa=vec3(0.0),wb=vec3(0.0);for(uint j=0u;j<n;++j){wa+=sa[j]*wt[j];wb+=sb[j]*wt[j];}
            status=1u;res.a=vec4(wa,sqrt(vv));res.b=vec4(wb,0.0);break;
        }
        sw[n]=qw;sa[n]=qa;sb[n]=qb;++n;
        if(n==4u){
            vec3 x=sw[0],u=sw[1]-x,q=sw[2]-x,w=sw[3]-x;
            float det=dot(u,cross(q,w));
            if(det!=0.0){
                vec3 o=-x;float bi=dot(o,cross(q,w))/det,bj=dot(u,cross(o,w))/det,bk=dot(u,cross(q,o))/det;
                if(bi>=0.0&&bj>=0.0&&bk>=0.0&&bi+bj+bk<=1.0){status=2u;tetra=bi>0.0&&bj>0.0&&bk>0.0&&bi+bj+bk<1.0;break;}
            }
        }
        float best=3.4e38;vec3 bestPoint=vec3(0.0);uint keepMask=0u;vec4 keepW=vec4(0.0);
        for(uint a=0u;a<n;++a){float c=dot(sw[a],sw[a]);if(c<best){best=c;bestPoint=sw[a];keepMask=1u<<a;keepW=vec4(0.0);keepW[a]=1.0;}}
        for(uint a=0u;a<n;++a)for(uint b=a+1u;b<n;++b){
            vec3 e=sw[b]-sw[a];float ee=dot(e,e);
            float t=ee>0.0?clamp(-dot(sw[a],e)/ee,0.0,1.0):0.0;
            vec3 c=sw[a]+e*t;float cn=dot(c,c);
            if(cn<best){best=cn;bestPoint=c;keepW=vec4(0.0);keepW[a]=1.0-t;keepW[b]=t;keepMask=(t<1.0?(1u<<a):0u)|(t>0.0?(1u<<b):0u);}
        }
        for(uint a=0u;a<n;++a)for(uint b=a+1u;b<n;++b)for(uint c=b+1u;c<n;++c){
            vec3 w3;vec3 cp=closestOnTriangle(sw[a],sw[b],sw[c],w3);float cn=dot(cp,cp);
            if(cn<best){best=cn;bestPoint=cp;keepW=vec4(0.0);keepW[a]=w3.x;keepW[b]=w3.y;keepW[c]=w3.z;
                keepMask=(w3.x>0.0?(1u<<a):0u)|(w3.y>0.0?(1u<<b):0u)|(w3.z>0.0?(1u<<c):0u);}
        }
        if(!(best<vv)){
            vec3 wa=vec3(0.0),wb=vec3(0.0);for(uint j=0u;j+1u<n;++j){wa+=sa[j]*wt[j];wb+=sb[j]*wt[j];}
            status=1u;res.a=vec4(wa,sqrt(vv));res.b=vec4(wb,0.0);break;
        }
        if(keepMask==0u)keepMask=1u;
        uint m=0u;
        for(uint j=0u;j<n;++j)if((keepMask&(1u<<j))!=0u){sw[m]=sw[j];sa[m]=sa[j];sb[m]=sb[j];wt[m]=keepW[j];++m;}
        n=m;v=bestPoint;
    }
    res.info.y=it;
    if(status==2u){
        status=3u;
        // EPA from the enclosing GJK tetrahedron.
        float etol=p.tolerance.y;
        vec3 pv[48];uint nv=0u;
        uvec3 ff[96];vec4 fn[96];bool alive[96];uint nf=0u;
        bool ok=tetra;
        if(ok){for(uint j=0u;j<4u;++j)pv[j]=sw[j];nv=4u;}
        uvec4 seedFaces[4]=uvec4[4](uvec4(0u,1u,2u,3u),uvec4(0u,3u,1u,2u),uvec4(0u,2u,3u,1u),uvec4(1u,3u,2u,0u));
        for(uint j=0u;ok&&j<4u;++j){
            uvec4 t=seedFaces[j];
            vec3 nn=cross(pv[t.y]-pv[t.x],pv[t.z]-pv[t.x]);float len=length(nn);
            if(len==0.0){ok=false;break;}
            nn/=len;float d=dot(nn,pv[t.x]);uvec3 f=t.xyz;
            if(d<0.0){f=uvec3(t.x,t.z,t.y);nn=-nn;d=-d;}
            if(d<=0.0||dot(nn,pv[t.w])>=d){ok=false;break;}
            ff[nf]=f;fn[nf]=vec4(nn,d);alive[nf]=true;++nf;
        }
        uvec2 horizon[48];
        for(uint step=0u;ok&&step<p.info.w;++step){
            res.info.z=step+1u;
            uint bf=0xffffffffu;float bd=3.4e38;
            for(uint j=0u;j<nf;++j)if(alive[j]&&fn[j].w<bd){bd=fn[j].w;bf=j;}
            if(bf==0xffffffffu)break;
            vec3 nrm=fn[bf].xyz;
            vec3 q=supportOf(fa,na,nrm)-supportOf(fb,nb,-nrm);
            float gap=dot(q,nrm)-bd;
            if(gap< -etol)break;
            if(gap<=etol){status=2u;res.a=vec4(nrm,bd);break;}
            bool dup=false;for(uint j=0u;j<nv;++j){vec3 e=pv[j]-q;if(dot(e,e)<=etol*etol)dup=true;}
            if(dup||nv>=48u)break;
            uint nh=0u;bool over=false;
            for(uint j=0u;j<nf&&!over;++j){
                if(!alive[j]||dot(fn[j].xyz,q)-fn[j].w<=0.0)continue;
                alive[j]=false;
                uvec2 es[3]=uvec2[3](uvec2(ff[j].x,ff[j].y),uvec2(ff[j].y,ff[j].z),uvec2(ff[j].z,ff[j].x));
                for(uint e=0u;e<3u;++e){
                    uint found=0xffffffffu;
                    for(uint h=0u;h<nh;++h)if(horizon[h].x==es[e].y&&horizon[h].y==es[e].x)found=h;
                    if(found!=0xffffffffu){horizon[found]=horizon[nh-1u];--nh;}
                    else if(nh<48u){horizon[nh]=es[e];++nh;}
                    else over=true;
                }
            }
            if(over||nh==0u)break;
            uint id=nv;pv[nv]=q;++nv;
            bool bad=false;
            for(uint h=0u;h<nh&&!bad;++h){
                uint slot=0xffffffffu;
                for(uint j=0u;j<nf;++j)if(!alive[j]){slot=j;break;}
                if(slot==0xffffffffu){if(nf>=96u){bad=true;break;}slot=nf;++nf;}
                uint x=horizon[h].x,y=horizon[h].y;
                vec3 nn=cross(pv[y]-pv[x],pv[id]-pv[x]);float len=length(nn);
                if(len==0.0){bad=true;break;}
                nn/=len;float d=dot(nn,pv[x]);uvec3 f=uvec3(x,y,id);
                if(d<0.0){f=uvec3(x,id,y);nn=-nn;d=-d;}
                if(d<=0.0){bad=true;break;}
                ff[slot]=f;fn[slot]=vec4(nn,d);alive[slot]=true;
            }
            if(bad)break;
        }
    }
    res.info.x=status;
    results[i]=res;
)S";
inline std::string source(bool metal){
    std::string decl=kDecl;
    // supportOf reads the vertex buffer: Metal passes it explicitly.
    if(metal){
        decl=gpu_radix_detail::replaceAll(decl,"vec3 supportOf(uint first","vec3 supportOf(device const vec4* verts,uint first");
        std::string body=gpu_radix_detail::replaceAll(kBody,"supportOf(","supportOf(verts,");
        body=gpu_radix_detail::replaceAll(body,"uvec4 seedFaces[4]=uvec4[4](uvec4(0u,1u,2u,3u),uvec4(0u,3u,1u,2u),uvec4(0u,2u,3u,1u),uvec4(1u,3u,2u,0u));",
                                          "uvec4 seedFaces[4]={uvec4(0u,1u,2u,3u),uvec4(0u,3u,1u,2u),uvec4(0u,2u,3u,1u),uvec4(1u,3u,2u,0u)};");
        body=gpu_radix_detail::replaceAll(body,"uvec2 es[3]=uvec2[3](uvec2(ff[j].x,ff[j].y),uvec2(ff[j].y,ff[j].z),uvec2(ff[j].z,ff[j].x));",
                                          "uvec2 es[3]={uvec2(ff[j].x,ff[j].y),uvec2(ff[j].y,ff[j].z),uvec2(ff[j].z,ff[j].x)};");
        return gpuKernelSource(true,{{"vec4","verts"},{"Pair","pairs"},{"Result","results",false}},
                               "uvec4 info; vec4 tolerance;",decl,body);
    }
    return gpuKernelSource(false,{{"vec4","verts"},{"Pair","pairs"},{"Result","results",false}},
                           "uvec4 info; vec4 tolerance;",decl,kBody);
}
} // namespace gpu_convex_detail

// CPU reference in the GPU result layout (double, aiverselib).
inline GpuConvexResult gpuConvexReference(std::span<const lib::algorithms::Point3d> a,std::span<const lib::algorithms::Point3d> b){
    using namespace lib::algorithms;
    GpuConvexResult r;
    const auto dist=convexDistance(a,b,1e-9,64);
    r.info[1]=uint32_t(dist.iterations);
    if(dist.status==ConvexQuery::Separated){
        r.info[0]=1;
        r.a={float(dist.witnessA.x),float(dist.witnessA.y),float(dist.witnessA.z),float(dist.distance)};
        r.b={float(dist.witnessB.x),float(dist.witnessB.y),float(dist.witnessB.z),0};
        return r;
    }
    if(dist.status!=ConvexQuery::Intersecting){r.info[0]=dist.status==ConvexQuery::Invalid?0:3;return r;}
    const auto pen=convexPenetrationExpanded(a,b,1e-7,64,128);
    if(pen.status!=ConvexQuery::Intersecting){r.info[0]=3;return r;}
    r.info[0]=2;r.a={float(pen.normal.x),float(pen.normal.y),float(pen.normal.z),float(pen.depth)};
    return r;
}

class GpuConvexQuery {
    GpuKernelSet set_;
public:
    static bool supported(const gfx::Device& d){return gpuKernelSupported(d,3);}
    bool initialize(gfx::Device& d){
        if(!supported(d))return false;
        return set_.initialize(d,{{gpu_convex_detail::source(true),gpu_convex_detail::source(false),3}},"SPATIUM GPU convex GJK/EPA");
    }
    // vertices: float4 (xyz); pairs: GpuConvexPair; results: GpuConvexResult.
    bool dispatch(gfx::Device& d,gfx::BufferHandle vertices,gfx::BufferHandle pairs,gfx::BufferHandle results,const GpuConvexParams& p){
        if(!set_.ready(d)||!d.frameSerial()||!p.info[0]||!p.info[1]||!p.info[2]||p.info[2]>256||p.info[3]>256)return false;
        if(!(p.tolerance[0]>0)||!(p.tolerance[1]>0)||!gpuBuffersDistinct({vertices,pairs,results}))return false;
        using gpu_query_detail::bufferFits;
        if(!bufferFits(d,vertices,size_t(p.info[1])*16)||!bufferFits(d,pairs,size_t(p.info[0])*sizeof(GpuConvexPair))||
           !bufferFits(d,results,size_t(p.info[0])*sizeof(GpuConvexResult)))return false;
        return set_.encode(d,0,{vertices,pairs,results},&p,sizeof p,p.info[0]);
    }
    void shutdown(gfx::Device& d){set_.shutdown(d);}
};

} // namespace aiverse::spatial
