// SPATIUM stage 45: shape casts, GJK distance, cascaded shadow culling, grid
// navigation (Dijkstra fields, flow directions, A*, HPA*) and the CPU side of
// the GPU kNN packer, against brute-force oracles. Standalone (headers only).
#include "engine/spatial/CascadedShadowCulling.h"
#include "engine/spatial/GpuKdTreeKnn.h"
#include "engine/spatial/GridPathfinding.h"
#include "engine/spatial/ShapeCast.h"
#include "libraries/include/aiverselib/algorithms/GeometryEPA.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

using namespace aiverse;
using namespace aiverse::spatial;
namespace alg=aiverse::lib::algorithms;

static int failures=0;
#define CHECK(cond) do{if(!(cond)){++failures;std::fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#cond);if(failures>20)std::exit(1);}}while(0)

// Distance from point c to box b grown by e (0 inside).
static double grownBoxDistance(const GpuShape& s,const GpuBounds& b,double t){
    double sum=0;
    for(int a=0;a<3;++a){
        const double c=double(s.origin[a])+double(s.dir[a])*t,lo=double(b.lo[a])-s.extent[a],hi=double(b.hi[a])+s.extent[a];
        const double d=c<lo?lo-c:c>hi?c-hi:0;sum+=d*d;
    }
    return std::sqrt(sum);
}
static void testShapeCast(){
    std::mt19937 rng(45);
    std::uniform_real_distribution<float> u(-1,1),pos(0,1);
    size_t hits=0,misses=0;
    for(int it=0;it<3000;++it){
        GpuBounds b;for(int a=0;a<3;++a){const float c=u(rng)*5,e=0.2f+pos(rng)*2;b.lo[a]=c-e;b.hi[a]=c+e;}
        GpuShape s;
        for(int a=0;a<3;++a){s.origin[a]=u(rng)*15;s.dir[a]=(it%2?(b.lo[a]+b.hi[a])/2+u(rng)*3-s.origin[a]:u(rng))/20;}
        if(it%11==0)s.dir[2]=0;
        s.extent={it%3==0?0:pos(rng)*1.5f,it%3==0?0:pos(rng)*1.5f,it%3==0?0:pos(rng)*1.5f,it%3==1?0:0.1f+pos(rng)*1.5f};
        s.origin[3]=0;s.dir[3]=40;
        float t;
        const double r=s.extent[3];
        if(shapeCastBox(s,b,s.dir[3],t)){
            ++hits;
            const double d=grownBoxDistance(s,b,t);
            if(t>0)CHECK(std::fabs(d-r)<=2e-3*(1+r));else CHECK(d<=r+1e-4);
            if(t>1e-3)CHECK(grownBoxDistance(s,b,t-1e-3)>=r-1e-4);
        }else{
            ++misses;
            for(int k=0;k<=400;++k)CHECK(grownBoxDistance(s,b,40.0*k/400)>=r-1e-4);
        }
    }
    CHECK(hits>300&&misses>300);
    // Packet traversal equals brute force.
    std::vector<GpuBounds> boxes(3000);
    for(auto& b:boxes)for(int a=0;a<3;++a){const float c=u(rng)*80,e=0.1f+pos(rng)*3;b.lo[a]=c-e;b.hi[a]=c+e;}
    const auto pk=buildGpuWideBvh(boxes);
    std::vector<GpuShape> shapes(800);
    for(auto& s:shapes){for(int a=0;a<3;++a){s.origin[a]=u(rng)*90;s.dir[a]=u(rng);}s.extent={pos(rng),pos(rng),pos(rng),pos(rng)};s.dir[3]=200;}
    const auto want=shapeCastReference(boxes,shapes);
    for(size_t i=0;i<shapes.size();++i){const auto h=shapeCastPacket(pk,shapes[i]);CHECK(h.index==want[i].index&&(h.index==~0u||h.t==want[i].t));}
    GpuShape bad;bad.extent={-1,0,0,0};CHECK(shapeCastReference(boxes,std::vector<GpuShape>{bad})[0].index==~0u);
    std::printf("  shape cast: %zu hits, %zu misses checked by sampling; packet == brute force\n",hits,misses);
}
static void testConvexDistance(){
    std::mt19937 rng(7);
    std::uniform_real_distribution<double> u(-1,1),pos(0.2,2);
    for(int it=0;it<2000;++it){
        // Two boxes: exact distance is the box-box gap.
        alg::Point3d ca{u(rng)*6,u(rng)*6,u(rng)*6},cb{u(rng)*6,u(rng)*6,u(rng)*6},ea{pos(rng),pos(rng),pos(rng)},eb{pos(rng),pos(rng),pos(rng)};
        std::vector<alg::Point3d> A,B;
        for(int k=0;k<8;++k){
            A.push_back({ca.x+((k&1)?ea.x:-ea.x),ca.y+((k&2)?ea.y:-ea.y),ca.z+((k&4)?ea.z:-ea.z)});
            B.push_back({cb.x+((k&1)?eb.x:-eb.x),cb.y+((k&2)?eb.y:-eb.y),cb.z+((k&4)?eb.z:-eb.z)});
        }
        double gap2=0;
        const double ac[3]={ca.x,ca.y,ca.z},bc[3]={cb.x,cb.y,cb.z},ae[3]={ea.x,ea.y,ea.z},be[3]={eb.x,eb.y,eb.z};
        for(int a=0;a<3;++a){const double g=std::fabs(ac[a]-bc[a])-ae[a]-be[a];if(g>0)gap2+=g*g;}
        const auto r=alg::convexDistance(A,B);
        if(gap2>1e-8){
            CHECK(r.status==alg::ConvexQuery::Separated);
            CHECK(std::fabs(r.distance-std::sqrt(gap2))<=1e-6);
            const auto w=r.witnessA-r.witnessB;CHECK(std::fabs(std::sqrt(alg::dot(w,w))-r.distance)<=1e-6);
        }else if(gap2==0){
            double overlap=1e9;for(int a=0;a<3;++a)overlap=std::min(overlap,ae[a]+be[a]-std::fabs(ac[a]-bc[a]));
            if(overlap>1e-6)CHECK(r.status==alg::ConvexQuery::Intersecting);
        }
        // Point clouds: never more than the closest vertex pair, agrees with convexIntersect.
        std::vector<alg::Point3d> P,Q;
        for(int k=0;k<12;++k){P.push_back({ca.x+u(rng)*ea.x,ca.y+u(rng)*ea.y,ca.z+u(rng)*ea.z});Q.push_back({cb.x+u(rng)*eb.x,cb.y+u(rng)*eb.y,cb.z+u(rng)*eb.z});}
        const auto rp=alg::convexDistance(P,Q);
        double minPair=1e300;for(auto& p:P)for(auto& q:Q)minPair=std::min(minPair,std::sqrt(alg::squaredDistance(p,q)));
        const auto inter=alg::convexIntersect(P,Q);
        if(rp.status==alg::ConvexQuery::Separated){CHECK(rp.distance<=minPair+1e-9);if(rp.distance>1e-6)CHECK(inter!=alg::ConvexQuery::Intersecting);}
        if(rp.status==alg::ConvexQuery::Intersecting)CHECK(inter!=alg::ConvexQuery::Separated);
    }
    CHECK(alg::convexDistance({},std::vector<alg::Point3d>{{0,0,0}}).status==alg::ConvexQuery::Invalid);
    std::printf("  convexDistance: boxes exact, point clouds bounded by closest vertex pair\n");
}
static void testCascades(){
    const auto s=practicalCascadeSplits(0.5f,500,4,0.8f);
    CHECK(s.size()==5&&s.front()==0.5f&&s.back()==500.f);
    for(size_t i=1;i<s.size();++i)CHECK(s[i]>s[i-1]);
    ShadowCamera cam;cam.eye={0,20,0};cam.forward={1,-0.3f,0.2f};cam.nearZ=0.5f;cam.farZ=500;
    const CascadedShadowCull csm(cam,{0.3f,-1,0.1f},4);
    CHECK(csm.cascades().size()==4);
    std::mt19937 rng(3);std::uniform_real_distribution<float> u(-1,1);
    size_t inside=0;
    for(int it=0;it<20000;++it){
        // A caster box around a point inside cascade c's slice must keep bit c.
        const uint32_t c=uint32_t(it%4);
        const auto& cs=csm.cascades()[c];
        const float z=cs.nearZ+(cs.farZ-cs.nearZ)*(0.5f+0.5f*u(rng));
        const auto corners=cameraSliceCorners(cam,z,z);
        const float a=0.5f+0.5f*u(rng),b=0.5f+0.5f*u(rng);
        std::array<float,3> p{};
        for(int k=0;k<3;++k)p[k]=(corners[0][k]*(1-a)+corners[1][k]*a)*(1-b)+(corners[2][k]*(1-a)+corners[3][k]*a)*b;
        const uint32_t m=csm.casterMask({p[0]-0.1f,p[1]-0.1f,p[2]-0.1f},{p[0]+0.1f,p[1]+0.1f,p[2]+0.1f});
        CHECK(m&(1u<<c));inside+=(m>>c)&1u;
        // Equal to the per-cascade DirectionalShadowCull.
        const std::array<float,3> lo{p[0]+u(rng)*50,p[1]+u(rng)*50,p[2]+u(rng)*50},hi{lo[0]+2,lo[1]+2,lo[2]+2};
        uint32_t want=0;for(size_t k=0;k<4;++k)if(csm.cascades()[k].cull.needed(lo,hi))want|=1u<<k;
        CHECK(csm.casterMask(lo,hi)==want);
    }
    // Texel snapping: a sub-texel camera move keeps the cascade centre.
    ShadowCamera moved=cam;moved.eye[0]+=1e-4f;
    const CascadedShadowCull csm2(moved,{0.3f,-1,0.1f},4);
    size_t stable=0;for(size_t k=0;k<4;++k)stable+=csm.cascades()[k].centre[0]==csm2.cascades()[k].centre[0];
    CHECK(stable>=3);
    std::printf("  cascades: %zu in-slice casters kept, masks equal per-cascade culling\n",inside);
}
static NavGrid navGrid(std::mt19937& rng,uint32_t w,uint32_t h,int walls){
    NavGrid g(w,h);
    for(auto& c:g.cost){const int x=int(rng()%100);c=x<walls?0:uint8_t(1+(x%9==0?rng()%4:0));}
    for(uint32_t x=6;x<w;x+=11)for(uint32_t y=0;y<h;++y)if(rng()%8)g.cost[size_t(y)*w+x]=0;
    return g;
}
static void testNavigation(){
    std::mt19937 rng(11);
    size_t hpaPaths=0;double ratioSum=0;
    for(int sc=0;sc<4;++sc){
        const uint32_t W=20+sc*37,H=15+sc*23;
        const auto g=navGrid(rng,W,H,18);
        const uint32_t goal=rng()%g.cells();
        const auto field=gridIntegrationField(g,{goal});
        const auto dir=gridFlowDirections(g,field);
        for(int k=0;k<60;++k){
            const uint32_t x=rng()%g.cells();
            const auto p=gridAStar(g,x,goal);
            CHECK(p.found()==(field[x]!=kGridInfinity&&g.cost[x]!=0));
            if(!p.found())continue;
            CHECK(p.cost==field[x]);
            CHECK(gridPathCost(g,p.cells)==p.cost);
            // Following the flow reaches the goal with exactly the field cost.
            uint32_t at=x,sum=0,steps=0;
            while(at!=goal&&steps<g.cells()){uint32_t c=0;const int32_t n=g.step(at,dir[at],c);CHECK(n>=0);if(n<0)break;sum+=c;at=uint32_t(n);++steps;}
            CHECK(at==goal&&sum==field[x]);
        }
        GridHpa hpa;hpa.build(g,8);
        for(uint32_t c=0;c<hpa.clusterNodes().size();++c){auto t=hpa.intraTable(c);hpa.setIntraTable(c,t);CHECK(hpa.intraTable(c)==t);}
        for(int k=0;k<120;++k){
            const uint32_t a=rng()%g.cells(),b=rng()%g.cells();
            const auto exact=gridAStar(g,a,b);
            const auto h=hpa.find(a,b);
            CHECK(h.found()==exact.found());
            if(!h.found()||!exact.found())continue;
            CHECK(h.cells.front()==a&&h.cells.back()==b);
            CHECK(gridPathCost(g,h.cells)==h.cost);
            CHECK(h.cost>=exact.cost);
            ++hpaPaths;ratioSum+=exact.cost?double(h.cost)/exact.cost:1.0;
        }
    }
    CHECK(hpaPaths>100&&ratioSum/hpaPaths<1.25);
    // integerDijkstra on an explicit graph.
    std::vector<uint32_t> v(4,kGridInfinity);
    const std::vector<std::pair<uint32_t,uint32_t>> seeds{{0,0}};
    integerDijkstra<uint32_t>(v,seeds,[](uint32_t u,auto&& visit){if(u<3){visit(u+1,5);}if(u==0)visit(3,12);});
    CHECK((v==std::vector<uint32_t>{0,5,10,12}));
    std::printf("  navigation: fields == A*, flow descends exactly, %zu HPA* paths, mean cost ratio %.3f\n",hpaPaths,ratioSum/hpaPaths);
}
static void testKnnPacker(){
    std::mt19937 rng(5);
    std::vector<KdTree<3>::Point> pts(500);
    for(auto& p:pts)for(auto& x:p)x=float(int(rng()%2001)-1000);
    KdTree<3> tree;CHECK(tree.build(pts,4));
    GpuKnnPacket pk;CHECK(packGpuKnn(tree,pk));
    CHECK(pk.order.size()==500&&pk.nodes.size()==tree.nodes().size());
    std::vector<std::array<int32_t,4>> qs{{0,0,0,0},{1500,-20,3,0}};
    const auto rows=gpuKnnReference(tree,qs,5);
    for(size_t q=0;q<qs.size();++q){
        std::vector<std::pair<uint32_t,uint32_t>> all;
        for(uint32_t i=0;i<500;++i){uint32_t d=0;for(int a=0;a<3;++a){const int64_t e=int64_t(pts[i][a])-qs[q][a];d+=uint32_t(e*e);}all.push_back({d,i});}
        std::sort(all.begin(),all.end());
        for(size_t j=0;j<5;++j)CHECK(rows[q*5+j][0]==all[j].second&&rows[q*5+j][1]==all[j].first);
    }
    pts[3][1]=0.5f;KdTree<3> frac;CHECK(frac.build(pts,4));CHECK(!packGpuKnn(frac,pk));
    std::printf("  kNN packer: rows equal brute force, fractional coordinates rejected\n");
}
int main(){
    testShapeCast();
    testConvexDistance();
    testCascades();
    testNavigation();
    testKnnPacker();
    if(failures){std::printf("spatium_queries45: %d FAILURES\n",failures);return 1;}
    std::printf("spatium_queries45: all checks passed\n");
    return 0;
}
