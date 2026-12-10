// SPATIUM stage 44 CPU references: clustered (froxel) light assignment and
// Jump Flooding (Voronoi + unsigned distance), checked against brute force.
#include "engine/spatial/ClusteredLightGrid.h"
#include "engine/spatial/JumpFlood.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <set>

using namespace aiverse::spatial;
static void check(bool ok,const char* what){if(!ok){std::cerr<<"SPATIUM stage 44 failure: "<<what<<"\n";std::exit(1);}}

namespace {
struct Rng {
    uint32_t s;
    uint32_t next(){s=s*1664525u+1013904223u;return s>>8;}
    double unit(){return double(next())/double(1u<<24);}
    double range(double a,double b){return a+(b-a)*unit();}
};
struct SourceLight { bool spot=false; double p[3]{},dir[3]{},range=0,angle=0; };

double boxDistance(const GpuBounds& b,const double p[3]){
    double s=0;
    for(int k=0;k<3;++k){const double d=std::clamp(p[k],double(b.lo[k]),double(b.hi[k]))-p[k];s+=d*d;}
    return std::sqrt(s);
}
bool insideCone(const SourceLight& l,const double q[3]){
    const double v[3]={q[0]-l.p[0],q[1]-l.p[1],q[2]-l.p[2]};
    const double len=std::sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]);
    if(len>l.range)return false;
    if(len==0)return true;
    return v[0]*l.dir[0]+v[1]*l.dir[1]+v[2]*l.dir[2]>=len*std::cos(l.angle);
}
bool sameLists(const ClusterLightLists& a,const ClusterLightLists& b){
    return a.valid&&b.valid&&a.ranges==b.ranges&&a.indices==b.indices&&a.total==b.total&&a.overflow==b.overflow;
}

void clusteredLights(){
    ClusterGridConfig c;
    c.tilesX=16;c.tilesY=9;c.slices=24;c.nearZ=0.1f;c.farZ=500.f;
    c.tanHalfFovX=1.2f;c.tanHalfFovY=0.675f;c.capacity=1u<<20;
    check(validClusterGridConfig(c),"valid config");
    auto bad=c;bad.farZ=bad.nearZ;check(!validClusterGridConfig(bad),"far > near required");
    bad=c;bad.tilesX=1024;bad.tilesY=1024;check(!validClusterGridConfig(bad),"cluster budget");
    const auto bounds=buildClusterBounds(c);
    check(bounds.size()==c.clusters(),"bounds count");
    check(clusterSliceDepth(c,0)==double(c.nearZ)&&clusterSliceDepth(c,c.slices)==double(c.farZ),"slice end depths");
    // Frustum-chunk samples lie in their cluster AABB; interior samples map
    // back to the cluster through the shading lookup.
    Rng rng{7};
    size_t lookups=0;
    for(uint32_t k=0;k<c.slices;++k)for(uint32_t y=0;y<c.tilesY;++y)for(uint32_t x=0;x<c.tilesX;++x){
        const uint32_t cell=x+c.tilesX*(y+c.tilesY*k);
        const double d0=clusterSliceDepth(c,k),d1=clusterSliceDepth(c,k+1);
        for(int s=0;s<12;++s){
            const bool corner=s<8;
            const double fu=corner?double(s&1):rng.range(0.1,0.9),fv=corner?double((s>>1)&1):rng.range(0.1,0.9);
            const double fd=corner?double((s>>2)&1):rng.range(0.1,0.9);
            const double u=-1+2*(x+fu)/c.tilesX,v=-1+2*(y+fv)/c.tilesY,d=d0+(d1-d0)*fd;
            const double q[3]={u*c.tanHalfFovX*d,v*c.tanHalfFovY*d,-d};
            check(boxDistance(bounds[cell],q)==0,"frustum chunk inside cluster AABB");
            if(!corner){check(clusterIndexOf(c,float(u),float(v),float(d))==cell,"shading lookup");++lookups;}
        }
    }
    // Lights: spheres and spots of all sizes, inside, around and behind the frustum.
    std::vector<SourceLight> src;
    std::vector<GpuClusterLight> lights;
    for(int i=0;i<420;++i){
        SourceLight s;
        const double d=i%37==0?rng.range(-5,0.3):std::exp(rng.range(std::log(0.05),std::log(650.0)));
        const double u=rng.range(-1.4,1.4),v=rng.range(-1.4,1.4);
        s.p[0]=u*c.tanHalfFovX*std::max(d,0.1);s.p[1]=v*c.tanHalfFovY*std::max(d,0.1);s.p[2]=-d;
        s.range=i%53==0?rng.range(50,200):std::exp(rng.range(std::log(0.02),std::log(25.0)));
        s.spot=i%3!=0;
        if(s.spot){
            double a[3]={rng.range(-1,1),rng.range(-1,1),rng.range(-1,1)};
            if(i%5==0)a[0]=a[1]=0; // along the view axis
            const double n=std::sqrt(a[0]*a[0]+a[1]*a[1]+a[2]*a[2]);
            for(int k=0;k<3;++k)s.dir[k]=a[k]/n;
            s.angle=rng.range(0.03,1.45);
            lights.push_back(makeClusterSpotLight({float(s.p[0]),float(s.p[1]),float(s.p[2])},
                {float(s.dir[0]),float(s.dir[1]),float(s.dir[2])},float(s.range),float(s.angle)));
        }else lights.push_back(makeClusterSphereLight({float(s.p[0]),float(s.p[1]),float(s.p[2])},float(s.range)));
        src.push_back(s);
    }
    const auto exact=clusterLightsReference(c,lights,0.f);
    const auto ref=clusterLightsReference(c,lights);
    const auto loose=clusterLightsReference(c,lights,2.f);
    const auto fast=buildClusterLights(c,lights);
    check(ref.valid&&exact.valid&&loose.valid&&fast.valid,"reference built");
    check(sameLists(ref,fast),"fast CPU binner equals brute-force reference");
    check(!ref.overflow&&ref.indices.size()==ref.total,"no overflow at large capacity");
    uint64_t listed=0,truth=0,sampledTruth=0,marginOnly=0,maxPer=0;
    for(uint32_t cell=0;cell<c.clusters();++cell){
        const auto list=ref.cluster(cell);
        check(ref.ranges[cell][1]==list.size(),"count matches list");
        if(cell)check(ref.ranges[cell][0]==ref.ranges[cell-1][0]+ref.ranges[cell-1][1],"CSR offsets");
        for(size_t k=1;k<list.size();++k)check(list[k-1]<list[k],"ascending unique light indices");
        const std::set<uint32_t> in(list.begin(),list.end());
        const auto e=exact.cluster(cell),lo=loose.cluster(cell);
        for(uint32_t i:e)check(in.count(i),"exact(0) is a subset of the reference");
        const std::set<uint32_t> outer(lo.begin(),lo.end());
        for(uint32_t i:list)check(outer.count(i),"reference is a subset of reference(2)");
        marginOnly+=list.size()-e.size();
        listed+=list.size();maxPer=std::max<uint64_t>(maxPer,list.size());
        const auto& b=bounds[cell];
        for(uint32_t i=0;i<src.size();++i){
            const auto& s=src[i];
            const double scale=s.range+std::fabs(s.p[0])+std::fabs(s.p[1])+std::fabs(s.p[2]);
            if(!s.spot){
                const double dist=boxDistance(b,s.p);
                if(dist<=s.range){++truth;check(in.count(i),"sphere light touching the cluster is listed");}
                if(in.count(i))check(dist<=s.range+3e-5*scale+1e-6,"listed sphere light is within the margin");
                continue;
            }
            // Spot truth: samples of the cluster AABB inside the true cone.
            bool hit=false;
            const double cp[3]={std::clamp(s.p[0],double(b.lo[0]),double(b.hi[0])),
                                std::clamp(s.p[1],double(b.lo[1]),double(b.hi[1])),
                                std::clamp(s.p[2],double(b.lo[2]),double(b.hi[2]))};
            hit=insideCone(s,cp);
            for(int z=0;z<5&&!hit;++z)for(int y=0;y<5&&!hit;++y)for(int x=0;x<5&&!hit;++x){
                const double q[3]={b.lo[0]+(b.hi[0]-b.lo[0])*x/4.0,b.lo[1]+(b.hi[1]-b.lo[1])*y/4.0,b.lo[2]+(b.hi[2]-b.lo[2])*z/4.0};
                hit=insideCone(s,q);
            }
            for(int t=1;t<=16&&!hit;++t){ // along the axis
                const double q[3]={s.p[0]+s.dir[0]*s.range*t/16,s.p[1]+s.dir[1]*s.range*t/16,s.p[2]+s.dir[2]*s.range*t/16};
                hit=boxDistance(b,q)==0;
            }
            if(hit){++sampledTruth;check(in.count(i),"spot light whose cone reaches the cluster is listed");}
            if(in.count(i)){
                const double bs[3]={lights[i].sphere[0],lights[i].sphere[1],lights[i].sphere[2]};
                check(boxDistance(b,bs)<=lights[i].sphere[3]+3e-5*scale+1e-6,"listed spot: bounding sphere within margin");
            }
        }
    }
    check(listed>2000&&truth>200&&sampledTruth>200,"non-trivial light scene");
    // Capacity overflow: full counts/offsets kept, stored prefix truncated.
    auto small=c;small.capacity=ref.total/3;
    const auto clipped=buildClusterLights(small,lights);
    check(clipped.valid&&clipped.overflow&&clipped.total==ref.total&&clipped.indices.size()==small.capacity,"overflow flag");
    check(clipped.ranges==ref.ranges,"ranges unchanged by capacity");
    check(std::equal(clipped.indices.begin(),clipped.indices.end(),ref.indices.begin()),"stored prefix");
    uint32_t truncated=0;for(uint32_t cell=0;cell<c.clusters();++cell)truncated+=clipped.truncated(cell);
    check(truncated>0&&!ref.truncated(c.clusters()-1),"truncated clusters reported");
    // Invalid input.
    auto nan=lights;nan[3].sphere[0]=std::numeric_limits<float>::quiet_NaN();
    check(!clusterLightsReference(c,nan).valid&&!buildClusterLights(c,nan).valid,"NaN light rejected");
    check(buildClusterLights(c,{}).valid&&buildClusterLights(c,{}).total==0,"no lights");
    // A second configuration: few thick slices, wide FOV (AABBs much larger than chunks).
    ClusterGridConfig w;w.tilesX=8;w.tilesY=8;w.slices=3;w.nearZ=0.5f;w.farZ=2000.f;w.tanHalfFovX=3.f;w.tanHalfFovY=3.f;
    check(sameLists(clusterLightsReference(w,lights),buildClusterLights(w,lights)),"fast binner equals reference (thick slices)");
    std::printf("SPATIUM clustered lights CPU PASS: %u clusters, %zu lights, %llu references (max %llu/cluster), "
                "%llu sphere + %llu sampled spot truth pairs listed, %llu margin-only pairs, %zu lookups\n",
                c.clusters(),lights.size(),(unsigned long long)listed,(unsigned long long)maxPer,
                (unsigned long long)truth,(unsigned long long)sampledTruth,(unsigned long long)marginOnly,lookups);
}

void jumpFloodCase(const char* name,JumpFloodGrid g,uint32_t seedCount,uint32_t seed){
    Rng rng{seed};
    std::vector<GpuJumpFloodSeed> seeds(seedCount);
    for(auto& s:seeds)s.cell={rng.next()%g.nx,rng.next()%g.ny,rng.next()%g.nz,0};
    if(seedCount>4){
        seeds[seedCount-1]=seeds[1];                 // duplicate cell: smaller id wins
        seeds[2].cell={g.nx,0,0,0};                  // outside the grid: ignored
    }
    const auto exact=nearestSeedBruteForce(g,seeds);
    check(exact.valid,"brute force");
    if(seedCount>4)for(size_t i=0;i<exact.ids.size();++i)check(exact.ids[i]!=2&&exact.ids[i]!=seedCount-1,"ignored seeds");
    for(auto v:{JumpFloodVariant::Standard,JumpFloodVariant::OnePlus,JumpFloodVariant::PlusOne,JumpFloodVariant::PlusTwo}){
        const auto r=jumpFloodReference(g,seeds,v);
        check(r.valid&&r.ids.size()==g.cells()&&r.dist2.size()==g.cells(),"JFA result");
        for(uint32_t z=0,i=0;z<g.nz;++z)for(uint32_t y=0;y<g.ny;++y)for(uint32_t x=0;x<g.nx;++x,++i){
            check(r.ids[i]!=kJumpFloodNone,"full coverage");
            check(r.dist2[i]==jumpFloodDist2(x,y,z,seeds[r.ids[i]]),"dist2 of the chosen seed");
            check(r.dist2[i]>=exact.dist2[i],"JFA never beats the exact nearest");
        }
        for(uint32_t s=0;s<seedCount;++s){
            if(!jumpFloodSeedInside(g,seeds[s]))continue;
            const size_t i=seeds[s].cell[0]+size_t(g.nx)*(seeds[s].cell[1]+size_t(g.ny)*seeds[s].cell[2]);
            check(r.dist2[i]==0&&r.ids[i]==exact.ids[i],"seed cell keeps the smallest id");
        }
        const auto st=compareJumpFlood(r,exact);
        const char* vn=v==JumpFloodVariant::Standard?"JFA":v==JumpFloodVariant::OnePlus?"1+JFA":v==JumpFloodVariant::PlusOne?"JFA+1":"JFA+2";
        std::printf("  %s %ux%ux%u seeds=%u %-6s steps=%zu wrongDist=%llu (%.4f%%) wrongId=%llu maxErr=%.3f meanErr=%.6f cells\n",
                    name,g.nx,g.ny,g.nz,seedCount,vn,jumpFloodSteps(g,v).size(),(unsigned long long)st.wrongDistance,
                    100.0*st.errorRate(),(unsigned long long)st.wrongId,st.maxDistanceError,st.meanDistanceError);
        check(st.errorRate()<0.02,"JFA error rate below 2%");
    }
}

void jumpFlood(){
    check(jumpFloodSteps({256,256,1}).size()==8&&jumpFloodSteps({256,256,1}).front()==128,"steps 256");
    check(jumpFloodSteps({100,37,1})==std::vector<uint32_t>({64,32,16,8,4,2,1}),"steps non power of two");
    check(jumpFloodSteps({1,1,1}).empty(),"single cell: no step");
    check(jumpFloodSteps({8,8,8},JumpFloodVariant::OnePlus)==std::vector<uint32_t>({1,4,2,1}),"1+JFA");
    check(jumpFloodSteps({8,8,8},JumpFloodVariant::PlusTwo)==std::vector<uint32_t>({4,2,1,2,1}),"JFA+2");
    check(!validJumpFloodGrid({0,4,1})&&!validJumpFloodGrid({40000,1,1}),"grid validation");
    // Tie-break: cell 2 is equidistant from both seeds; the smaller id wins.
    const std::vector<GpuJumpFloodSeed> tie={{{4,0,0,0}},{{0,0,0,0}}};
    const auto t=jumpFloodReference({5,1,1},tie);
    check(t.ids==std::vector<uint32_t>({1,1,0,0,0})&&t.dist2==std::vector<uint32_t>({0,1,4,1,0}),"tie-break smaller id");
    check(nearestSeedBruteForce({5,1,1},tie).ids==t.ids,"tie-break brute force");
    const auto none=jumpFloodReference({4,4,1},{});
    check(none.valid&&none.ids[5]==kJumpFloodNone&&none.dist2[5]==kJumpFloodNone,"no seeds");
    const std::vector<GpuJumpFloodSeed> one={{{0,0,0,0}}};
    check(jumpFloodReference({1,1,1},one).ids==std::vector<uint32_t>({0}),"single cell");
    std::printf("SPATIUM jump flood CPU error statistics (JFA vs brute-force exact nearest):\n");
    jumpFloodCase("2D",{256,256,1},64,3);
    jumpFloodCase("2D",{100,37,1},300,5);
    jumpFloodCase("2D",{512,128,1},1000,9);
    jumpFloodCase("3D",{40,40,40},50,11);
    jumpFloodCase("3D",{33,17,9},200,13);
    std::printf("SPATIUM jump flood CPU PASS\n");
}
} // namespace

int main(){
    clusteredLights();
    jumpFlood();
    return 0;
}
