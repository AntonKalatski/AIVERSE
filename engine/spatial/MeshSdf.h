#pragma once
#include "FloatBoxHierarchy.h"
#include <cmath>
#include <map>
#include <stdexcept>

namespace aiverse::spatial {

// Signed distance to a closed triangle mesh and dense SDF volumes (SPATIUM
// stage 45). Distance: closest point over a FloatBoxHierarchy of triangles
// (Ericson's closest point on triangle, float); sign: angle-weighted
// pseudonormal of the closest feature (face, edge or vertex; Baerentzen and
// Aanaes), so the sign is exact for watertight, consistently wound meshes.
// Ties on distance keep the lowest triangle index. SdfVolume bakes the
// distance at grid points origin + h*(i,j,k) and answers trilinear samples,
// gradients and sphere traces. GPU twin: GpuMeshSdf.h (same float formulas).
// For unsigned distance bricks of open render geometry see the bake owner
// (engine/bake/MeshDistanceQueries.h); this is the signed, closed-mesh path.
struct MeshSdfTriangle {
    std::array<float,4> a{},b{},c{};      // vertices (w unused)
    std::array<float,4> nFace{},nAB{},nBC{},nCA{},nA{},nB{},nC{};   // pseudonormals
};
static_assert(sizeof(MeshSdfTriangle)==160);
struct MeshSdfHit {float distance=0;uint32_t triangle=~0u;uint32_t feature=0;}; // feature: 0 face, 1 AB, 2 BC, 3 CA, 4 A, 5 B, 6 C

namespace mesh_sdf_detail {
using F3=std::array<float,3>;
inline F3 sub(F3 a,F3 b){return {a[0]-b[0],a[1]-b[1],a[2]-b[2]};}
inline F3 add(F3 a,F3 b){return {a[0]+b[0],a[1]+b[1],a[2]+b[2]};}
inline F3 mul(F3 a,float s){return {a[0]*s,a[1]*s,a[2]*s};}
inline float dot(F3 a,F3 b){return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];}
inline F3 xyz(const std::array<float,4>& v){return {v[0],v[1],v[2]};}
// Ericson 5.1.5 with the feature code.
inline F3 closest(F3 p,F3 a,F3 b,F3 c,uint32_t& feature){
    const F3 ab=sub(b,a),ac=sub(c,a),ap=sub(p,a);
    const float d1=dot(ab,ap),d2=dot(ac,ap);
    if(d1<=0&&d2<=0){feature=4;return a;}
    const F3 bp=sub(p,b);const float d3=dot(ab,bp),d4=dot(ac,bp);
    if(d3>=0&&d4<=d3){feature=5;return b;}
    const float vc=d1*d4-d3*d2;
    if(vc<=0&&d1>=0&&d3<=0){const float v=d1/(d1-d3);feature=1;return add(a,mul(ab,v));}
    const F3 cp=sub(p,c);const float d5=dot(ab,cp),d6=dot(ac,cp);
    if(d6>=0&&d5<=d6){feature=6;return c;}
    const float vb=d5*d2-d1*d6;
    if(vb<=0&&d2>=0&&d6<=0){const float w=d2/(d2-d6);feature=3;return add(a,mul(ac,w));}
    const float va=d3*d6-d5*d4;
    if(va<=0&&(d4-d3)>=0&&(d5-d6)>=0){const float w=(d4-d3)/((d4-d3)+(d5-d6));feature=2;return add(b,mul(sub(c,b),w));}
    const float den=1.0f/(va+vb+vc),v=vb*den,w=vc*den;
    feature=0;return add(a,add(mul(ab,v),mul(ac,w)));
}
} // namespace mesh_sdf_detail

class MeshSdf {
    std::vector<MeshSdfTriangle> tris_;
    FloatBoxHierarchy bvh_;
public:
    // positions xyz, indices: triangle list (closed, consistently wound, CCW outward).
    void build(std::span<const std::array<float,3>> positions,std::span<const uint32_t> indices){
        if(indices.size()%3)throw std::invalid_argument("mesh sdf indices");
        for(uint32_t i:indices)if(i>=positions.size())throw std::invalid_argument("mesh sdf index range");
        using D3=std::array<double,3>;
        auto dsub=[](D3 a,D3 b){return D3{a[0]-b[0],a[1]-b[1],a[2]-b[2]};};
        auto dcross=[](D3 a,D3 b){return D3{a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};};
        auto dnorm=[](D3 a){const double l=std::sqrt(a[0]*a[0]+a[1]*a[1]+a[2]*a[2]);if(l>0)for(auto& x:a)x/=l;return a;};
        auto P=[&](uint32_t i){return D3{positions[i][0],positions[i][1],positions[i][2]};};
        const size_t n=indices.size()/3;
        std::vector<D3> face(n),vertexN(positions.size(),D3{0,0,0});
        std::map<std::pair<uint32_t,uint32_t>,D3> edgeN;
        for(size_t t=0;t<n;++t){
            const uint32_t v[3]={indices[3*t],indices[3*t+1],indices[3*t+2]};
            face[t]=dnorm(dcross(dsub(P(v[1]),P(v[0])),dsub(P(v[2]),P(v[0]))));
            for(int k=0;k<3;++k){
                const D3 e1=dnorm(dsub(P(v[(k+1)%3]),P(v[k]))),e2=dnorm(dsub(P(v[(k+2)%3]),P(v[k])));
                const double ang=std::acos(std::clamp(e1[0]*e2[0]+e1[1]*e2[1]+e1[2]*e2[2],-1.0,1.0));
                for(int a=0;a<3;++a)vertexN[v[k]][size_t(a)]+=ang*face[t][size_t(a)];
                auto key=std::minmax(v[k],v[(k+1)%3]);
                auto& e=edgeN[{key.first,key.second}];
                for(int a=0;a<3;++a)e[size_t(a)]+=face[t][size_t(a)];
            }
        }
        tris_.assign(n,{});
        std::vector<std::array<float,6>> boxes(n);
        auto f4=[](D3 a){return std::array<float,4>{float(a[0]),float(a[1]),float(a[2]),0};};
        for(size_t t=0;t<n;++t){
            const uint32_t v[3]={indices[3*t],indices[3*t+1],indices[3*t+2]};
            auto& T=tris_[t];
            T.a=f4(P(v[0]));T.b=f4(P(v[1]));T.c=f4(P(v[2]));
            T.nFace=f4(face[t]);
            auto en=[&](uint32_t x,uint32_t y){auto k=std::minmax(x,y);return f4(dnorm(edgeN[{k.first,k.second}]));};
            T.nAB=en(v[0],v[1]);T.nBC=en(v[1],v[2]);T.nCA=en(v[2],v[0]);
            T.nA=f4(dnorm(vertexN[v[0]]));T.nB=f4(dnorm(vertexN[v[1]]));T.nC=f4(dnorm(vertexN[v[2]]));
            for(int a=0;a<3;++a){
                boxes[t][size_t(a)]=std::min({T.a[size_t(a)],T.b[size_t(a)],T.c[size_t(a)]});
                boxes[t][size_t(a)+3]=std::max({T.a[size_t(a)],T.b[size_t(a)],T.c[size_t(a)]});
            }
        }
        bvh_.build(boxes,4);
    }
    const std::vector<MeshSdfTriangle>& triangles()const{return tris_;}
    const FloatBoxHierarchy& hierarchy()const{return bvh_;}
    // Signed distance at p (positive outside). Empty mesh: +infinity.
    MeshSdfHit query(const std::array<float,3>& p)const{
        using namespace mesh_sdf_detail;
        MeshSdfHit h;h.distance=INFINITY;
        if(bvh_.nodes.empty())return h;
        float best=INFINITY;F3 bestQ{};
        uint32_t stack[64];uint32_t top=0;stack[top++]=0;
        while(top){
            const auto& n=bvh_.nodes[stack[--top]];
            if(boxNodeDistance2(n,p)>best)continue;
            if(n.info[2]==FloatBoxHierarchy::kLeaf){
                for(uint32_t j=n.info[0];j<n.info[0]+n.info[1];++j){
                    const uint32_t t=bvh_.order[j];const auto& T=tris_[t];
                    uint32_t f;const F3 q=closest(p,xyz(T.a),xyz(T.b),xyz(T.c),f);
                    const F3 d=sub(p,q);const float d2=dot(d,d);
                    if(d2<best||(d2==best&&t<h.triangle)){best=d2;h.triangle=t;h.feature=f;bestQ=q;}
                }
                continue;
            }
            if(top+2>64)break;
            const float dl=boxNodeDistance2(bvh_.nodes[n.info[2]],p),dr=boxNodeDistance2(bvh_.nodes[n.info[3]],p);
            if(dl<=dr){stack[top++]=n.info[3];stack[top++]=n.info[2];}else{stack[top++]=n.info[2];stack[top++]=n.info[3];}
        }
        const auto& T=tris_[h.triangle];
        const std::array<float,4>* ns[7]={&T.nFace,&T.nAB,&T.nBC,&T.nCA,&T.nA,&T.nB,&T.nC};
        const float s=dot(sub(p,bestQ),xyz(*ns[h.feature]));
        h.distance=s<0?-std::sqrt(best):std::sqrt(best);
        return h;
    }
};

// Dense SDF on grid points origin + h*(i,j,k), i < nx etc.
struct SdfVolume {
    std::array<float,3> origin{};
    float h=1;
    uint32_t nx=0,ny=0,nz=0;
    std::vector<float> values;
    size_t index(uint32_t i,uint32_t j,uint32_t k)const{return (size_t(k)*ny+j)*nx+i;}
    void bake(const MeshSdf& mesh,std::array<float,3> o,float spacing,uint32_t x,uint32_t y,uint32_t z){
        if(!(spacing>0)||!x||!y||!z)throw std::invalid_argument("sdf volume");
        origin=o;h=spacing;nx=x;ny=y;nz=z;values.assign(size_t(x)*y*z,0);
        for(uint32_t k=0;k<z;++k)for(uint32_t j=0;j<y;++j)for(uint32_t i=0;i<x;++i)
            values[index(i,j,k)]=mesh.query({o[0]+spacing*float(i),o[1]+spacing*float(j),o[2]+spacing*float(k)}).distance;
    }
    // Trilinear, clamped to the volume.
    float sample(const std::array<float,3>& p)const{
        float f[3];uint32_t i0[3];const uint32_t n[3]={nx,ny,nz};
        for(int a=0;a<3;++a){
            const float g=std::clamp((p[size_t(a)]-origin[size_t(a)])/h,0.0f,float(n[a]-1));
            i0[a]=std::min(uint32_t(g),n[a]>1?n[a]-2:0);f[a]=n[a]>1?g-float(i0[a]):0;
        }
        auto v=[&](uint32_t dx,uint32_t dy,uint32_t dz){
            return values[index(std::min(i0[0]+dx,nx-1),std::min(i0[1]+dy,ny-1),std::min(i0[2]+dz,nz-1))];
        };
        const float x00=v(0,0,0)+(v(1,0,0)-v(0,0,0))*f[0],x10=v(0,1,0)+(v(1,1,0)-v(0,1,0))*f[0];
        const float x01=v(0,0,1)+(v(1,0,1)-v(0,0,1))*f[0],x11=v(0,1,1)+(v(1,1,1)-v(0,1,1))*f[0];
        const float y0=x00+(x10-x00)*f[1],y1=x01+(x11-x01)*f[1];
        return y0+(y1-y0)*f[2];
    }
    std::array<float,3> gradient(const std::array<float,3>& p)const{
        std::array<float,3> g{};
        for(int a=0;a<3;++a){auto q=p,r=p;q[size_t(a)]+=h*0.5f;r[size_t(a)]-=h*0.5f;g[size_t(a)]=(sample(q)-sample(r))/h;}
        return g;
    }
    // Sphere trace from o along unit d: first t with sample <= eps, or -1.
    float sphereTrace(const std::array<float,3>& o,const std::array<float,3>& d,float tMax,float eps=1e-3f,uint32_t steps=256)const{
        float t=0;
        for(uint32_t s=0;s<steps&&t<=tMax;++s){
            const float v=sample({o[0]+d[0]*t,o[1]+d[1]*t,o[2]+d[2]*t});
            if(v<=eps)return t;
            t+=std::max(v,eps);
        }
        return -1;
    }
};

} // namespace aiverse::spatial
