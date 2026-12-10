// SPATIUM stage 44: PVS, ray packets, motion BVH and incremental sweep and
// prune against brute-force oracles. Standalone (headers only).
#include "engine/spatial/IncrementalSap.h"
#include "engine/spatial/MotionBvh.h"
#include "engine/spatial/PairEvents.h"
#include "engine/spatial/PotentiallyVisibleSet.h"
#include "engine/spatial/RayPacket.h"
#include "engine/spatial/SweepAndPrune.h"
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <set>
#include <vector>

using namespace aiverse;
using namespace aiverse::spatial;
namespace alg=aiverse::lib::algorithms;

static int failures=0;
#define CHECK(cond) do{if(!(cond)){++failures;std::fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#cond);if(failures>20)std::exit(1);}}while(0)

using B3=alg::SpatialGrid<3,uint32_t>::Bounds;

// ---------------------------------------------------------------- packets
template<std::size_t W,std::size_t P>
static void packetCase(std::mt19937_64& rng,alg::BvhBuildPolicy policy,std::size_t& rays,RayPacketStats& pst,RayPacketStats& sst){
    std::uniform_int_distribution<int64_t> pos(-1000,1000),ext(0,80);
    const uint32_t n=400;
    std::vector<B3> boxes(n);
    std::vector<alg::BvhEntry<3,uint32_t>> entries;
    for(uint32_t i=0;i<n;++i){
        for(int k=0;k<3;++k){boxes[i].min[k]=pos(rng);boxes[i].max[k]=boxes[i].min[k]+ext(rng);}
        entries.push_back({i,boxes[i]});
    }
    alg::Bvh<3,uint32_t,W> bvh;bvh.build(entries,4,policy);
    auto boxHit=[&](uint32_t id,const Ray<3>& r)->std::optional<double>{
        double tn;if(rayIntervalAabb(prepareRay(r),boxes[id],r.tmin,r.tmax,tn))return tn;return std::nullopt;
    };
    // Sphere inscribed in the box (double math, hits inside the box).
    auto sphereHit=[&](uint32_t id,const Ray<3>& r)->std::optional<double>{
        const auto& b=boxes[id];
        double c[3],rad=1e30;
        for(int k=0;k<3;++k){c[k]=0.5*(double(b.min[k])+double(b.max[k]));rad=std::min(rad,0.5*double(b.max[k]-b.min[k]));}
        double oc[3];for(int k=0;k<3;++k)oc[k]=r.origin[k]-c[k];
        const double a=r.direction[0]*r.direction[0]+r.direction[1]*r.direction[1]+r.direction[2]*r.direction[2];
        const double hb=oc[0]*r.direction[0]+oc[1]*r.direction[1]+oc[2]*r.direction[2];
        const double cc=oc[0]*oc[0]+oc[1]*oc[1]+oc[2]*oc[2]-rad*rad*0.999;
        const double disc=hb*hb-a*cc;
        if(a==0||disc<0)return std::nullopt;
        const double s=std::sqrt(disc);
        double t=(-hb-s)/a;if(t<r.tmin)t=(-hb+s)/a;
        if(t<r.tmin||t>r.tmax)return std::nullopt;
        return t;
    };
    std::uniform_real_distribution<double> u(-1,1);
    for(int round=0;round<60;++round){
        RayPacket<3,P> packet;
        const bool coherent=round%3!=0;
        packet.count=round%5==0?uint32_t(1+rng()%P):uint32_t(P);
        const double base[3]={u(rng)*1200,u(rng)*1200,u(rng)*1200};
        double dir[3]={u(rng),u(rng),u(rng)};
        for(uint32_t i=0;i<P;++i){
            Ray<3> r;
            for(int k=0;k<3;++k){
                r.origin[k]=coherent?base[k]+u(rng)*5:u(rng)*1200;
                r.direction[k]=coherent?-base[k]/1200+dir[k]*0.05+u(rng)*0.02:u(rng);
            }
            if(round%7==0)r.direction[rng()%3]=0;   // parallel axis
            if(round%4==1){r.tmin=std::fabs(u(rng))*100;r.tmax=r.tmin+std::fabs(u(rng))*3000;}
            packet.rays[i]=r;
        }
        for(int prim=0;prim<2;++prim){
            auto run=[&](auto&& hitFn){
                const auto hits=bvhPacketClosest(bvh,packet,hitFn,&pst);
                for(uint32_t i=0;i<packet.count;++i){
                    ++rays;
                    const auto single=bvhRayClosest(bvh,packet.rays[i],hitFn,&sst);
                    CHECK(single.hit==hits[i].hit);
                    if(single.hit&&hits[i].hit){CHECK(single.t==hits[i].t);CHECK(single.id==hits[i].id);}
                    // Brute force over every entry.
                    RayHit<uint32_t> brute;
                    for(uint32_t id=0;id<n;++id){
                        const auto t=hitFn(id,packet.rays[i]);
                        if(t&&*t>=packet.rays[i].tmin&&*t<=packet.rays[i].tmax&&(!brute.hit||*t<brute.t||(*t==brute.t&&id<brute.id))){brute.hit=true;brute.t=*t;brute.id=id;}
                    }
                    if(prim==0){
                        CHECK(brute.hit==hits[i].hit);
                        if(brute.hit&&hits[i].hit){CHECK(brute.t==hits[i].t);CHECK(brute.id==hits[i].id);}
                    }
                }
                for(uint32_t i=packet.count;i<P;++i)CHECK(!hits[i].hit);
            };
            if(prim==0)run(boxHit);else run(sphereHit);
        }
    }
    // Batch helper equals per-ray results.
    std::vector<Ray<3>> batch;
    for(int i=0;i<37;++i){Ray<3> r;for(int k=0;k<3;++k){r.origin[k]=u(rng)*1200;r.direction[k]=u(rng);}batch.push_back(r);}
    std::vector<RayHit<uint32_t>> out;
    bvhRaysClosest<P>(bvh,std::span<const Ray<3>>(batch),boxHit,out);
    for(std::size_t i=0;i<batch.size();++i){
        const auto s=bvhRayClosest(bvh,batch[i],boxHit);
        CHECK(s.hit==out[i].hit&&(!s.hit||(s.t==out[i].t&&s.id==out[i].id)));
    }
}

static void testPackets(){
    std::mt19937_64 rng(44001);
    std::size_t rays=0;RayPacketStats pst,sst;
    const alg::BvhBuildPolicy policies[]={alg::BvhBuildPolicy::Median,alg::BvhBuildPolicy::Sah,alg::BvhBuildPolicy::Ploc};
    for(auto policy:policies){
        packetCase<2,4>(rng,policy,rays,pst,sst);
        packetCase<2,8>(rng,policy,rays,pst,sst);
        packetCase<4,16>(rng,policy,rays,pst,sst);
        packetCase<8,8>(rng,policy,rays,pst,sst);
    }
    std::printf("packets: %zu rays compared (packet==single, box primitive ==brute); packet nodeTests=%zu packetRejects=%zu rayBoxTests=%zu prim=%zu; single nodeTests=%zu rayBoxTests=%zu prim=%zu\n",
        rays,pst.nodeTests,pst.packetRejects,pst.rayBoxTests,pst.primitiveTests,sst.nodeTests,sst.rayBoxTests,sst.primitiveTests);
    CHECK(pst.packetRejects>0);
}

// ---------------------------------------------------------------- motion
static void testMotion(){
    std::mt19937_64 rng(44002);
    using MB=MotionBvh<3,uint32_t>;
    std::uniform_int_distribution<int64_t> pos(-30000,30000),ext(0,3000),mv(-20000,20000);
    std::size_t checks=0,hits=0,rayChecks=0,rayHits=0;MB::Stats st;
    for(int scene=0;scene<6;++scene){
        const uint32_t n=300+scene*40;
        std::vector<MotionEntry<3,uint32_t>> es;
        for(uint32_t i=0;i<n;++i){
            MotionEntry<3,uint32_t> e;e.id=i*7+3;
            for(int k=0;k<3;++k){
                e.b0.min[k]=pos(rng);e.b0.max[k]=e.b0.min[k]+ext(rng);
                const int64_t d=mv(rng);
                e.b1.min[k]=e.b0.min[k]+d;e.b1.max[k]=e.b1.min[k]+ext(rng);   // also resizes
            }
            if(i%11==0)e.b1=e.b0;   // static
            es.push_back(e);
        }
        if(scene==5){es[0].b0.min={-kMotionCoordLimit,-kMotionCoordLimit,-kMotionCoordLimit};es[0].b1.max={kMotionCoordLimit,kMotionCoordLimit,kMotionCoordLimit};es[0].b1.min=es[0].b0.min;es[0].b0.max=es[0].b1.max;}
        MB bvh;bvh.build(es,1+scene%4);
        std::vector<uint32_t> got,want;
        for(int q=0;q<400;++q){
            B3 box;
            for(int k=0;k<3;++k){box.min[k]=pos(rng);box.max[k]=box.min[k]+ext(rng)*4;}
            MotionTime t;
            const int mode=q%4;
            if(mode==0)t={0,1};else if(mode==1)t={1,1};
            else{t.den=int64_t(1+rng()%kMotionTimeDenLimit);t.num=int64_t(rng()%uint64_t(t.den+1));}
            bvh.queryAt(box,t,got,&st);
            want.clear();for(const auto& e:es)if(MB::overlapsAt(e.b0,e.b1,box,t))want.push_back(e.id);
            std::sort(want.begin(),want.end());CHECK(got==want);hits+=want.size();
            // Outer integer bounds contain the exact interpolation.
            for(int s=0;s<3;++s){const auto& e=es[rng()%es.size()];const auto ob=MB::outerBoundsAt(e.b0,e.b1,t);
                for(int k=0;k<3;++k){CHECK(ob.min[k]*t.den<=MB::scaled(e.b0.min[k],e.b1.min[k],t));CHECK(ob.max[k]*t.den>=MB::scaled(e.b0.max[k],e.b1.max[k],t));}}
            bvh.queryUnion(box,got,&st);
            want.clear();for(const auto& e:es)if(MB::overlapsUnion(e.b0,e.b1,box))want.push_back(e.id);
            std::sort(want.begin(),want.end());CHECK(got==want);
            std::vector<uint32_t> unionIds=want;
            bvh.queryDuring(box,got,&st);
            want.clear();
            for(const auto& e:es){
                // Independent oracle: the feasible time set is a closed
                // interval whose ends are 0, 1 or a constraint boundary.
                std::vector<std::pair<int64_t,int64_t>> cand{{0,1},{1,1}};
                for(int k=0;k<3;++k){
                    const int64_t bm=e.b1.min[k]-e.b0.min[k],bx=e.b1.max[k]-e.b0.max[k];
                    if(bm)cand.push_back(bm>0?std::pair{box.max[k]-e.b0.min[k],bm}:std::pair{e.b0.min[k]-box.max[k],-bm});
                    if(bx)cand.push_back(bx>0?std::pair{box.min[k]-e.b0.max[k],bx}:std::pair{e.b0.max[k]-box.min[k],-bx});
                }
                bool any=false;
                for(auto [num,den]:cand){
                    if(num<0||num>den)continue;
                    if(MB::overlapsAt(e.b0,e.b1,box,MotionTime{num,den})){any=true;break;}
                }
                CHECK(any==MB::overlapsDuring(e.b0,e.b1,box));
                if(any)want.push_back(e.id);
            }
            std::sort(want.begin(),want.end());CHECK(got==want);
            CHECK(std::includes(unionIds.begin(),unionIds.end(),want.begin(),want.end()));
            // Sampled times: overlap at t implies overlap during.
            for(int s=0;s<4;++s){
                const auto& e=es[rng()%es.size()];
                const MotionTime ts{int64_t(rng()%1001),1000};
                if(MB::overlapsAt(e.b0,e.b1,box,ts))CHECK(MB::overlapsDuring(e.b0,e.b1,box));
            }
            ++checks;
            // Ray at time t.
            Ray<3> r;std::uniform_real_distribution<double> u(-1,1);
            for(int k=0;k<3;++k){r.origin[k]=u(rng)*60000;r.direction[k]=u(rng);}
            if(q%9==0)r.direction[q%3]=0;
            if(q%5==0){r.tmin=std::fabs(u(rng))*1000;r.tmax=r.tmin+std::fabs(u(rng))*400000;}
            const auto h=bvh.raycastAt(r,t,&st);
            RayHit<uint32_t> brute;const auto pr=prepareRay(r);
            for(const auto& e:es){
                const auto th=MB::rayAt(e.b0,e.b1,pr,t,pr.tmax);
                if(th&&(!brute.hit||*th<brute.t||(*th==brute.t&&e.id<brute.id))){brute.hit=true;brute.t=*th;brute.id=e.id;}
            }
            CHECK(h.hit==brute.hit);if(h.hit&&brute.hit){CHECK(h.t==brute.t);CHECK(h.id==brute.id);}
            ++rayChecks;rayHits+=brute.hit;
        }
    }
    bool threw=false;
    try{MB b;std::vector<MotionEntry<3,uint32_t>> bad(1);bad[0].b0.max[0]=kMotionCoordLimit+1;b.build(bad);}catch(const std::invalid_argument&){threw=true;}
    CHECK(threw);
    threw=false;
    try{MB b;std::vector<uint32_t> o;b.queryAt(B3{},MotionTime{2,1},o);}catch(const std::invalid_argument&){threw=true;}
    CHECK(threw);
    std::printf("motion: %zu box query sets x3 (at/union/during) == brute (%zu at-hits), %zu timed rays == brute (%zu hits); nodeVisits=%zu entryTests=%zu\n",
        checks,hits,rayChecks,rayHits,st.nodeVisits,st.entryTests);
}

// ---------------------------------------------------------------- incremental SAP
template<std::size_t N>
static void sapCase(uint64_t seed,std::size_t& frames,std::size_t& pairsTotal,std::size_t& swaps,std::size_t& events,std::size_t& motionSwaps,std::size_t& motionFrames){
    using Bn=typename alg::SpatialGrid<N,uint64_t>::Bounds;
    std::mt19937_64 rng(seed);
    std::uniform_int_distribution<int64_t> pos(-2000,2000),ext(0,120),step(-15,15);
    std::map<uint64_t,Bn> world;
    uint64_t nextId=1;
    auto randomBox=[&]{Bn b;for(std::size_t k=0;k<N;++k){b.min[k]=pos(rng);b.max[k]=b.min[k]+ext(rng);}return b;};
    for(int i=0;i<300;++i)world[nextId++*3]=randomBox();
    IncrementalSap<N,uint64_t> sap;
    alg::SweepAndPrune<N,uint64_t> classic;
    alg::PairEvents<uint64_t> oracleEvents;
    bool firstFrame=true;
    // 200 frames with movement, insertions and removals, then 20 movement-only frames.
    for(int frame=0;frame<220;++frame){
        const bool churn=frame<200;
        const bool staged=frame%2==0;
        std::vector<uint64_t> erased,inserted;std::vector<std::pair<uint64_t,Bn>> moved;
        if(!firstFrame){
            for(auto& [id,b]:world){
                if(rng()%10<7){
                    for(std::size_t k=0;k<N;++k){const int64_t d=step(rng);b.min[k]+=d;b.max[k]+=d;if(rng()%8==0)b.max[k]=b.min[k]+ext(rng);}
                    if(rng()%200==0)b=randomBox();   // teleport
                    moved.push_back({id,b});
                }
            }
            const int removals=churn?int(rng()%8):0,additions=churn?int(rng()%8):0;
            for(int r=0;r<removals&&!world.empty();++r){
                auto it=world.begin();std::advance(it,std::ptrdiff_t(rng()%world.size()));
                erased.push_back(it->first);world.erase(it);
                std::erase_if(moved,[&](const auto& m){return m.first==erased.back();});
            }
            for(int a=0;a<additions;++a){const uint64_t id=nextId++*3;world[id]=randomBox();inserted.push_back(id);}
            // Erase and re-insert the same id in one frame.
            if(churn&&frame%17==5&&!world.empty()){
                auto it=world.begin();std::advance(it,std::ptrdiff_t(rng()%world.size()));
                const uint64_t id=it->first;
                bool wasNew=std::find(inserted.begin(),inserted.end(),id)!=inserted.end();
                if(!wasNew){
                    std::erase_if(moved,[&](const auto& m){return m.first==id;});
                    erased.push_back(id);it->second=randomBox();inserted.push_back(id);
                }
            }
        }
        if(staged&&!firstFrame){
            for(uint64_t id:erased)CHECK(sap.erase(id));
            for(auto& [id,b]:moved)sap.move(id,b);
            for(uint64_t id:inserted)sap.insert(id,world.at(id));
            sap.commit();
        }else{
            std::vector<alg::BvhEntry<N,uint64_t>> es;
            for(const auto& [id,b]:world)es.push_back({id,b});
            sap.update(es);
        }
        firstFrame=false;
        // Brute force.
        std::vector<std::pair<uint64_t,uint64_t>> brute;
        for(auto a=world.begin();a!=world.end();++a)for(auto b=std::next(a);b!=world.end();++b){
            bool hit=true;
            for(std::size_t k=0;k<N;++k)if(a->second.max[k]<b->second.min[k]||b->second.max[k]<a->second.min[k]){hit=false;break;}
            if(hit)brute.emplace_back(a->first,b->first);
        }
        CHECK(sap.pairs()==brute);
        std::vector<alg::BvhEntry<N,uint64_t>> es;
        for(const auto& [id,b]:world)es.push_back({id,b});
        classic.update(es);
        std::vector<std::pair<uint64_t,uint64_t>> cp;classic.pairs(cp);
        CHECK(cp==brute);
        oracleEvents.update(brute);
        CHECK(sap.began()==oracleEvents.began());
        CHECK(sap.ended()==oracleEvents.ended());
        CHECK(sap.size()==world.size());
        if(!churn){motionSwaps+=sap.lastCommit().swaps;++motionFrames;}
        ++frames;pairsTotal+=brute.size();events+=sap.began().size()+sap.ended().size();
    }
    swaps+=sap.stats().swaps;
}

static void testSap(){
    std::size_t frames=0,pairs=0,swaps=0,events=0,motionSwaps=0,motionFrames=0;
    sapCase<3>(44003,frames,pairs,swaps,events,motionSwaps,motionFrames);
    sapCase<2>(44004,frames,pairs,swaps,events,motionSwaps,motionFrames);
    sapCase<1>(44005,frames,pairs,swaps,events,motionSwaps,motionFrames);
    // Staging errors.
    IncrementalSap<2,uint32_t> s;
    alg::SpatialGrid<2,uint32_t>::Bounds b{{0,0},{1,1}},bad{{2,0},{1,1}};
    bool threw=false;try{s.insert(1,bad);}catch(const std::invalid_argument&){threw=true;}CHECK(threw);
    s.insert(1,b);threw=false;try{s.insert(1,b);}catch(const std::invalid_argument&){threw=true;}CHECK(threw);
    s.insert(2,{{1,1},{3,3}});s.commit();   // touching corners overlap
    CHECK(s.pairs().size()==1&&s.began().size()==1);
    threw=false;try{s.move(9,b);}catch(const std::invalid_argument&){threw=true;}CHECK(threw);
    CHECK(!s.erase(9));
    s.move(2,{{2,2},{3,3}});s.commit();CHECK(s.pairs().empty()&&s.ended().size()==1&&s.lastCommit().swaps>0);
    std::printf("incremental sap: %zu frames (3D/2D/1D) == brute force == SweepAndPrune, events == PairEvents; %zu pairs total, %zu events, %zu endpoint swaps (%.1f per frame; %.1f per movement-only frame)\n",
        frames,pairs,events,swaps,double(swaps)/double(frames),double(motionSwaps)/double(motionFrames));
}

// ---------------------------------------------------------------- PVS
struct RoomGrid {
    int gx,gy,gz;double L=10;
    struct Rect {double u0,u1,v0,v1;};
    std::map<std::pair<uint32_t,int>,Rect> walls;   // (lower cell, axis) -> portal
    std::vector<PvsPortal> portals;
    uint32_t cell(int i,int j,int k)const{return uint32_t(i+gx*(j+gy*k));}
    uint32_t cells()const{return uint32_t(gx*gy*gz);}
    void addPortal(int i,int j,int k,int axis,Rect r){
        int d[3]={0,0,0};d[axis]=1;
        const uint32_t a=cell(i,j,k),b=cell(i+d[0],j+d[1],k+d[2]);
        walls[{a,axis}]=r;
        const double plane=(axis==0?i+1:axis==1?j+1:k+1)*L;
        const int ua=(axis+1)%3,va=(axis+2)%3;
        PvsPortal p;p.a=a;p.b=b;
        const double uv[4][2]={{r.u0,r.v0},{r.u1,r.v0},{r.u1,r.v1},{r.u0,r.v1}};
        for(auto& c:uv){PortalGraph::Vec3 v{};v[axis]=plane;v[ua]=c[0];v[va]=c[1];p.polygon.push_back(v);}
        portals.push_back(p);
    }
};

static RoomGrid randomRooms(std::mt19937_64& rng,int gx,int gy,int gz,double prob){
    RoomGrid g;g.gx=gx;g.gy=gy;g.gz=gz;
    std::uniform_real_distribution<double> u(0,1);
    for(int k=0;k<gz;++k)for(int j=0;j<gy;++j)for(int i=0;i<gx;++i)for(int axis=0;axis<3;++axis){
        const int idx[3]={i,j,k},lim[3]={gx,gy,gz};
        if(idx[axis]+1>=lim[axis]||u(rng)>prob)continue;
        const int ua=(axis+1)%3,va=(axis+2)%3;
        auto span=[&](int a,double& lo,double& hi){
            const double base=idx[a]*g.L;
            const double w=1.5+u(rng)*5;
            lo=base+0.5+u(rng)*(g.L-1-w);hi=lo+w;
        };
        RoomGrid::Rect r;span(ua,r.u0,r.u1);span(va,r.v0,r.v1);
        g.addPortal(i,j,k,axis,r);
    }
    return g;
}

// Ray walk through the rooms: every cell entered before the first wall hit
// is truly visible from the start cell.
static void sampleTruth(const RoomGrid& g,std::mt19937_64& rng,std::vector<uint8_t>& truth,int raysPerCell){
    std::uniform_real_distribution<double> u(0,1),s(-1,1);
    const uint32_t C=g.cells();
    for(int k0=0;k0<g.gz;++k0)for(int j0=0;j0<g.gy;++j0)for(int i0=0;i0<g.gx;++i0){
        const uint32_t a=g.cell(i0,j0,k0);
        truth[std::size_t(a)*C+a]=1;
        for(int r=0;r<raysPerCell;++r){
            int c[3]={i0,j0,k0};const int lim[3]={g.gx,g.gy,g.gz};
            double p[3],d[3];
            for(int q=0;q<3;++q){p[q]=(c[q]+0.001+0.998*u(rng))*g.L;d[q]=s(rng);}
            for(int step=0;step<64;++step){
                double best=1e300,second=1e300;int ax=-1;
                for(int q=0;q<3;++q){
                    if(d[q]==0)continue;
                    const double plane=(d[q]>0?c[q]+1:c[q])*g.L;
                    const double t=(plane-p[q])/d[q];
                    if(t<best){second=best;best=t;ax=q;}else if(t<second)second=t;
                }
                if(ax<0||second-best<1e-9)break;     // edge/corner crossing: ambiguous
                double hit[3];for(int q=0;q<3;++q)hit[q]=p[q]+d[q]*best;
                int n[3]={c[0],c[1],c[2]};n[ax]+=d[ax]>0?1:-1;
                if(n[ax]<0||n[ax]>=lim[ax])break;
                const uint32_t lower=d[ax]>0?g.cell(c[0],c[1],c[2]):g.cell(n[0],n[1],n[2]);
                auto it=g.walls.find({lower,ax});
                if(it==g.walls.end())break;
                const int ua=(ax+1)%3,va=(ax+2)%3;const auto& R=it->second;
                const double m=1e-7;
                if(!(hit[ua]>R.u0+m&&hit[ua]<R.u1-m&&hit[va]>R.v0+m&&hit[va]<R.v1-m))break;
                for(int q=0;q<3;++q){p[q]=hit[q];c[q]=n[q];}
                truth[std::size_t(a)*C+g.cell(c[0],c[1],c[2])]=1;
            }
        }
    }
}

static void testPvs(){
    // Deterministic corner case: (0,0)->(1,0)->(1,1)->(0,1) needs the line
    // to go +x then back -x: (0,0) cannot see (0,1).
    {
        RoomGrid g;g.gx=2;g.gy=2;g.gz=1;
        g.addPortal(0,0,0,0,{1,2,4,6});     // x-wall between (0,0)-(1,0), y in [1,2]
        g.addPortal(1,0,0,1,{4,6,18,19});   // y-wall between (1,0)-(1,1), x in [18,19] (u=z,v=x)
        g.addPortal(0,1,0,0,{18,19,4,6});   // x-wall between (0,1)-(1,1), y in [18,19]
        const auto pvs=PotentiallyVisibleSet::build(g.cells(),g.portals);
        CHECK(pvs.visible(g.cell(0,0,0),g.cell(1,0,0)));
        CHECK(pvs.visible(g.cell(0,0,0),g.cell(1,1,0)));
        CHECK(!pvs.visible(g.cell(0,0,0),g.cell(0,1,0)));
        CHECK(!pvs.visible(g.cell(0,1,0),g.cell(0,0,0)));
        // Straight corridor with centred small portals: all visible.
        RoomGrid h;h.gx=5;h.gy=1;h.gz=1;
        for(int i=0;i<4;++i)h.addPortal(i,0,0,0,{4.5,5.5,4.5,5.5});
        const auto line=PotentiallyVisibleSet::build(h.cells(),h.portals);
        CHECK(line.visible(0,4));CHECK(line.visiblePairCount()==25);
    }
    std::mt19937_64 rng(44006);
    std::size_t truthPairs=0,pvsPairs=0,reachPairs=0,runtimeChecks=0,runtimeViolations=0,visits=0;
    for(int scene=0;scene<4;++scene){
        const RoomGrid g=scene<2?randomRooms(rng,6,5,2,0.6):randomRooms(rng,4,4,3,0.5);
        const uint32_t C=g.cells();
        PvsBuildStats st;
        const auto pvs=PotentiallyVisibleSet::build(C,g.portals,{},&st);
        visits+=st.visits;
        CHECK(st.budgetExhaustedCells==0);
        std::vector<uint8_t> truth(std::size_t(C)*C,0);
        sampleTruth(g,rng,truth,4000);
        for(uint32_t a=0;a<C;++a)for(uint32_t b=0;b<C;++b){
            if(truth[std::size_t(a)*C+b]){++truthPairs;CHECK(pvs.visible(a,b));}
            CHECK(pvs.visible(a,b)==pvs.visible(b,a));
        }
        pvsPairs+=pvs.visiblePairCount();
        // Graph reachability (upper bound without geometry).
        const auto graph=makePortalGraph(C,g.portals);
        for(uint32_t a=0;a<C;++a){
            std::vector<uint8_t> seen(C,0);std::vector<uint32_t> stack{a};seen[a]=1;
            while(!stack.empty()){const uint32_t c=stack.back();stack.pop_back();++reachPairs;
                for(const auto& p:g.portals){if(p.a==c&&!seen[p.b]){seen[p.b]=1;stack.push_back(p.b);}if(p.b==c&&!seen[p.a]){seen[p.a]=1;stack.push_back(p.a);}}}
            // Runtime from-point walk stays inside the precomputed set.
            std::uniform_real_distribution<double> u(0.01,0.99);
            const int i=int(a)%g.gx,j=int(a)/g.gx%g.gy,k=int(a)/(g.gx*g.gy);
            for(int s=0;s<20;++s){
                const PortalGraph::Vec3 eye{(i+u(rng))*g.L,(j+u(rng))*g.L,(k+u(rng))*g.L};
                for(uint32_t c:graph.visibleCells(a,eye,{})){++runtimeChecks;if(!pvs.visible(a,c))++runtimeViolations;}
            }
        }
        // Serialization round trip and corruption detection.
        const auto words=pvs.serialize();
        PotentiallyVisibleSet back;
        CHECK(PotentiallyVisibleSet::load(words,back)==PvsLoadError::None);CHECK(back==pvs);
        PotentiallyVisibleSet fromBytes;
        CHECK(PotentiallyVisibleSet::loadBytes(pvs.serializeBytes(),fromBytes)==PvsLoadError::None);CHECK(fromBytes==pvs);
        auto bad=words;bad[0]^=1;CHECK(PotentiallyVisibleSet::load(bad,back)==PvsLoadError::BadMagic);
        bad=words;bad[1]=2;CHECK(PotentiallyVisibleSet::load(bad,back)==PvsLoadError::BadVersion);
        bad=words;bad[3]+=1;CHECK(PotentiallyVisibleSet::load(bad,back)==PvsLoadError::BadHeader);
        bad=words;bad.pop_back();CHECK(PotentiallyVisibleSet::load(bad,back)==PvsLoadError::SizeMismatch);
        bad=words;bad[PotentiallyVisibleSet::kHeaderWords+1]^=0x10;CHECK(PotentiallyVisibleSet::load(bad,back)==PvsLoadError::BadChecksum);
        CHECK(PotentiallyVisibleSet::load(std::span<const uint32_t>(words.data(),3),back)==PvsLoadError::TooShort);
        auto badBytes=pvs.serializeBytes();badBytes.pop_back();
        CHECK(PotentiallyVisibleSet::loadBytes(badBytes,back)==PvsLoadError::SizeMismatch);
        CHECK(back==pvs);   // failed loads left it untouched
        if(C%32){   // padding bit set, checksum recomputed by re-serializing via a forged copy
            bad=words;bad[PotentiallyVisibleSet::kHeaderWords+pvs.wordsPerRow()-1]|=0x80000000u;
            // recompute FNV-1a checksum exactly as the format defines
            uint32_t h=2166136261u;for(std::size_t w=0;w<bad.size();++w){if(w==5)continue;for(int q=0;q<4;++q){h^=(bad[w]>>(8*q))&0xffu;h*=16777619u;}}
            bad[5]=h;CHECK(PotentiallyVisibleSet::load(bad,back)==PvsLoadError::BadPadding);
        }
        // Exhausted budget falls back to graph reachability (conservative).
        if(scene==0){
            PvsBuildOptions tiny;tiny.visitBudgetPerCell=1;PvsBuildStats ts;
            const auto coarse=PotentiallyVisibleSet::build(C,g.portals,tiny,&ts);
            CHECK(ts.budgetExhaustedCells>0);
            for(uint32_t x=0;x<C;++x)for(uint32_t y=0;y<C;++y)if(pvs.visible(x,y))CHECK(coarse.visible(x,y));
        }
        std::printf("pvs scene %d: %u cells, %zu portals, %zu bytes, visits=%zu clippedAway=%zu\n",scene,C,g.portals.size(),pvs.byteSize(),st.visits,st.clippedAway);
    }
    CHECK(runtimeViolations==0);
    CHECK(pvsPairs<reachPairs);
    std::printf("pvs: sampled truly-visible ordered pairs=%zu all marked; pvs pairs=%zu; graph-reachable pairs=%zu; runtime PortalGraph cells checked=%zu violations=%zu; visits=%zu\n",
        truthPairs,pvsPairs,reachPairs,runtimeChecks,runtimeViolations,visits);
}

int main(){
    testPackets();
    testMotion();
    testSap();
    testPvs();
    if(failures){std::printf("spatium_queries44: %d FAILURES\n",failures);return 1;}
    std::printf("spatium_queries44: all checks passed\n");
    return 0;
}
