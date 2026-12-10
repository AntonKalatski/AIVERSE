// SPATIUM directional shadow-caster culling: conservative vs a ray oracle.
#include "engine/spatial/ShadowCasterCulling.h"
#include <cstdlib>
#include <iostream>
#include <random>

using namespace aiverse::spatial;
using V=std::array<float,3>;
static void check(bool ok,const char* what){if(!ok){std::cerr<<"SPATIUM shadow casters failure: "<<what<<"\n";std::exit(1);}}
struct Plane {double n[3],d;}; // inside: n.p+d>=0
static std::array<V,8> frustumCorners(){
    std::array<V,8> c{};
    for(int k=0;k<8;++k){const float z=(k&4)?-50.f:-1.f,s=-z*0.5f;c[k]={(k&1)?s:-s,(k&2)?s:-s,z};}
    return c;
}
static std::vector<Plane> planes(const std::array<V,8>& c){
    const int faces[6][3]={{0,1,2},{4,6,5},{0,4,1},{2,3,6},{0,2,4},{1,5,3}};
    double cen[3]{};for(auto& p:c)for(int i=0;i<3;++i)cen[i]+=p[i]/8;
    std::vector<Plane> out;
    for(auto& f:faces){
        const V& a=c[f[0]];const V& b=c[f[1]];const V& d=c[f[2]];
        double e1[3],e2[3],n[3];for(int i=0;i<3;++i){e1[i]=b[i]-a[i];e2[i]=d[i]-a[i];}
        n[0]=e1[1]*e2[2]-e1[2]*e2[1];n[1]=e1[2]*e2[0]-e1[0]*e2[2];n[2]=e1[0]*e2[1]-e1[1]*e2[0];
        double off=-(n[0]*a[0]+n[1]*a[1]+n[2]*a[2]);
        if(n[0]*cen[0]+n[1]*cen[1]+n[2]*cen[2]+off<0){for(auto& x:n)x=-x;off=-off;}
        out.push_back({{n[0],n[1],n[2]},off});
    }
    return out;
}
// Does the ray p + t*L (t>=0) enter the convex frustum?
static bool rayHits(const std::vector<Plane>& ps,const V& p,const V& L){
    double t0=0,t1=1e9;
    for(const auto& pl:ps){
        const double dn=pl.n[0]*L[0]+pl.n[1]*L[1]+pl.n[2]*L[2];
        const double dist=pl.n[0]*p[0]+pl.n[1]*p[1]+pl.n[2]*p[2]+pl.d;
        if(dn==0){if(dist<0)return false;continue;}
        const double t=-dist/dn;
        if(dn>0)t0=std::max(t0,t);else t1=std::min(t1,t);
        if(t0>t1)return false;
    }
    return true;
}
int main(){
    const auto corners=frustumCorners();
    const auto ps=planes(corners);
    std::mt19937 rng(9);
    auto uni=[&](float a,float b){return a+(b-a)*float(rng()%100000)/100000.f;};
    size_t culled=0,total=0;
    for(int l=0;l<8;++l){
        V L{uni(-1,1),uni(-1,-0.2f),uni(-1,1)};
        DirectionalShadowCull cull(corners,L);
        for(int i=0;i<3000;++i){
            V lo{uni(-150,150),uni(-60,120),uni(-160,60)};
            V hi{lo[0]+uni(0.5f,15),lo[1]+uni(0.5f,15),lo[2]+uni(0.5f,15)};
            const bool keep=cull.needed(lo,hi);
            ++total;culled+=!keep;
            if(keep)continue;
            for(int s=0;s<64;++s){
                const V p{uni(lo[0],hi[0]),uni(lo[1],hi[1]),uni(lo[2],hi[2])};
                check(!rayHits(ps,p,L),"culled caster never shadows into the frustum");
            }
            for(int k=0;k<8;++k){
                const V p{(k&1)?hi[0]:lo[0],(k&2)?hi[1]:lo[1],(k&4)?hi[2]:lo[2]};
                check(!rayHits(ps,p,L),"culled caster corner never shadows into the frustum");
            }
        }
    }
    check(culled>total/4,"culling removes a meaningful share");
    std::cout<<"SPATIUM shadow-caster culling PASS ("<<culled<<"/"<<total<<" culled)\n";
}
