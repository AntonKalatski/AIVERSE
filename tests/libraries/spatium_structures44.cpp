// SPATIUM stage 44 structures: sparse brick volume, Delaunay
// tetrahedralization, kd-tree and bounding spheres, each against a
// brute-force oracle on deterministic pseudo-random inputs.
#include "engine/spatial/BoundingSphere.h"
#include "engine/spatial/KdTree.h"
#include "engine/spatial/SparseBrickVolume.h"
#include "engine/spatial/Tetrahedralization.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <map>
#include <tuple>
#include <vector>

using namespace aiverse::spatial;

namespace {

int failures=0;
void check(bool ok,const char* what){
    if(!ok){++failures;if(failures<20)std::cerr<<"SPATIUM structures44 FAIL: "<<what<<"\n";}
}

struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed):s(seed*0x9E3779B97F4A7C15ull+1){}
    uint64_t next(){s^=s<<13;s^=s>>7;s^=s<<17;return s;}
    int range(int lo,int hi){return lo+int(next()%uint64_t(hi-lo));}   // [lo,hi)
    float unit(){return float(next()>>40)/float(1ull<<24);}            // [0,1)
    float uniform(float lo,float hi){return lo+(hi-lo)*unit();}
};

using F3=std::array<float,3>;
using D3=std::array<double,3>;

// ---------------------------------------------------------------- bricks
struct BrickOrder {
    bool operator()(const VoxelCoord& a,const VoxelCoord& b)const{
        using V=SparseBrickVolume<float>;
        const auto ka=V::brickOf(a),kb=V::brickOf(b);
        if(ka!=kb)return ka<kb;
        return V::localIndex(a)<V::localIndex(b);
    }
};
using Reference=std::map<VoxelCoord,float,BrickOrder>;

struct Hit {VoxelCoord v;float value;double t0,t1;};
bool operator==(const Hit& a,const Hit& b){return a.v==b.v&&a.value==b.value&&a.t0==b.t0&&a.t1==b.t1;}

// Plain voxel-by-voxel DDA with the documented crossing rule.
std::vector<Hit> naiveMarch(const Reference& ref,const F3& o,const F3& d,float tMin,float tMax){
    std::vector<Hit> hits;
    VoxelCoord c{};int step[3];
    for(int a=0;a<3;++a){c[a]=int32_t(std::floor(double(o[a])+double(tMin)*double(d[a])));step[a]=d[a]>0?1:(d[a]<0?-1:0);}
    double tEnter=tMin;
    for(int guard=0;guard<1000000;++guard){
        int axis=0;double best=std::numeric_limits<double>::infinity();
        for(int a=0;a<3;++a){
            if(!step[a])continue;
            const double t=(double(step[a]>0?int64_t(c[a])+1:int64_t(c[a]))-double(o[a]))/double(d[a]);
            if(t<best){best=t;axis=a;}
        }
        auto it=ref.find(c);
        if(it!=ref.end())hits.push_back({c,it->second,tEnter,best<double(tMax)?best:double(tMax)});
        if(!(best<=double(tMax)))break;
        c[axis]+=step[axis];tEnter=best;
    }
    return hits;
}

void testBricks(){
    using Volume=SparseBrickVolume<float>;
    std::size_t ops=0,regionCases=0,rayCases=0,rayHits=0,skippedBricks=0;
    for(uint64_t seed=1;seed<=6;++seed){
        Rng rng(seed);
        Volume vol(-1.0f);
        Reference ref;
        const int span=seed<=3?40:90;
        for(int op=0;op<6000;++op,++ops){
            // Clustered coordinates so bricks fill and empty repeatedly.
            const int cx=rng.range(-span,span),cy=rng.range(-span,span),cz=rng.range(-span/2,span/2);
            const VoxelCoord v{cx,cy,cz};
            const int kind=rng.range(0,10);
            if(kind<6){const float value=float(rng.range(0,1000));check(vol.set(v,value),"set");ref[v]=value;}
            else if(kind<9){const bool was=ref.erase(v)>0;check(vol.erase(v)==was,"erase result");}
            else{
                auto it=ref.find(v);
                check(vol.get(v)==(it==ref.end()?-1.0f:it->second),"get");
                check(vol.isActive(v)==(it!=ref.end()),"isActive");
                float out=0;check(vol.tryGet(v,out)==(it!=ref.end())&&(it==ref.end()||out==it->second),"tryGet");
            }
        }
        check(vol.activeVoxelCount()==ref.size(),"active count");
        std::map<VoxelCoord,int> bricks;
        for(const auto& [v,value]:ref)++bricks[Volume::brickOf(v)];
        check(vol.brickCount()==bricks.size(),"brick count");
        std::size_t brickVisits=0;
        auto bit=bricks.begin();
        vol.forEachBrick([&](const VoxelCoord& key,const Volume::Brick& b){
            check(bit!=bricks.end()&&bit->first==key&&int(b.activeCount)==bit->second,"brick order");
            if(bit!=bricks.end())++bit;
            ++brickVisits;
        });
        check(brickVisits==bricks.size(),"brick visits");
        std::vector<std::pair<VoxelCoord,float>> all,expected(ref.begin(),ref.end());
        vol.forEachActiveVoxel([&](const VoxelCoord& v,float value){all.push_back({v,value});});
        check(all==expected,"active voxel order");
        // Region visits (both dense and sparse brick paths).
        for(int q=0;q<300;++q,++regionCases){
            VoxelCoord lo{},hi{};
            const int ext=q%3==0?150:12;
            for(int a=0;a<3;++a){lo[a]=rng.range(-span-10,span+10);hi[a]=lo[a]+rng.range(-2,ext);}
            std::vector<std::pair<VoxelCoord,float>> got,want;
            const std::size_t n=vol.visitRegion(lo,hi,[&](const VoxelCoord& v,float value){got.push_back({v,value});});
            for(const auto& e:ref){
                bool in=true;for(int a=0;a<3;++a)in=in&&e.first[a]>=lo[a]&&e.first[a]<=hi[a];
                if(in)want.push_back(e);
            }
            check(got==want&&n==want.size(),"region visit");
        }
        // Ray march vs naive DDA.
        for(int r=0;r<400;++r,++rayCases){
            F3 o{rng.uniform(-span-20.0f,span+20.0f),rng.uniform(-span-20.0f,span+20.0f),rng.uniform(-span/2-5.0f,span/2+5.0f)};
            F3 d{rng.uniform(-1,1),rng.uniform(-1,1),rng.uniform(-1,1)};
            if(r%7==0)d[rng.range(0,3)]=0;
            if(r%23==0){d={0,0,0};d[rng.range(0,3)]=rng.unit()<0.5f?-1.0f:1.0f;}
            if(r%11==0)for(int a=0;a<3;++a)o[a]=std::floor(o[a]);   // start on lattice planes
            const float tMin=r%5==0?rng.uniform(0,10):0.0f,tMax=tMin+rng.uniform(1,260);
            std::vector<Hit> got;
            const auto status=vol.march(o,d,tMin,tMax,100000,[&](const VoxelCoord& v,float value,double t0,double t1){
                got.push_back({v,value,t0,t1});return false;});
            const auto want=naiveMarch(ref,o,d,tMin,tMax);
            check(status==BrickMarchStatus::Finished,"march finished");
            check(got==want,"march parity");
            rayHits+=got.size();
            // Stop at the first hit.
            if(!want.empty()){
                int calls=0;
                const auto s=vol.march(o,d,tMin,tMax,100000,[&](const VoxelCoord& v,float,double,double){++calls;return v==want.front().v;});
                check(s==BrickMarchStatus::Stopped&&calls==1,"march stop");
            }
            // Budget: count loop iterations, which include brick skips.
            std::size_t steps=0;
            const auto s=vol.march(o,d,tMin,tMax,3,[&](const VoxelCoord&,float,double,double){++steps;return false;});
            check(s==BrickMarchStatus::BudgetExhausted||s==BrickMarchStatus::Finished,"march budget");
            check(steps<=3,"march budget steps");
        }
        // Skipping really skips: a long ray through empty space costs few steps.
        {
            Volume sparse(0.0f);sparse.set({1000,3,3},5.0f);
            std::size_t calls=0;
            const auto s=sparse.march({0.5f,3.5f,3.5f},{1,0,0},0,1001,140,[&](const VoxelCoord& v,float value,double t0,double t1){
                ++calls;check(v==VoxelCoord{1000,3,3}&&value==5.0f&&t0==999.5&&t1==1000.5,"skip hit");return false;});
            check(s==BrickMarchStatus::Finished&&calls==1,"skip ray within 140 steps");
            skippedBricks+=125;
        }
        // Erase everything: bricks are released.
        for(const auto& e:ref)check(vol.erase(e.first),"erase all");
        check(vol.empty()&&vol.activeVoxelCount()==0&&vol.stats().brickCount==0,"empty after erase");
        check(vol.stats().pooledBricks>0,"brick pool retained");
    }
    // Coordinate limits, invalid march input, int payload.
    {
        SparseBrickVolume<int> v(7);
        check(!v.set({Volume::kCoordLimit,0,0},1)&&!v.set({0,-Volume::kCoordLimit,0},1),"range refused");
        check(v.set({Volume::kCoordLimit-1,-(Volume::kCoordLimit-1),-9},3),"range edge");
        check(v.get({Volume::kCoordLimit-1,-(Volume::kCoordLimit-1),-9})==3&&v.get({0,0,0})==7,"int payload");
        check(v.visitRegion({0,0,0},{-1,5,5},[](const VoxelCoord&,int){})==0,"empty region");
        const auto bad=v.march({0,0,0},{1,0,0},5,1,10,[](const VoxelCoord&,int,double,double){return false;});
        check(bad==BrickMarchStatus::Invalid,"invalid march");
        const auto nan=v.march({std::nanf(""),0,0},{1,0,0},0,1,10,[](const VoxelCoord&,int,double,double){return false;});
        check(nan==BrickMarchStatus::Invalid,"nan march");
        const auto st=v.stats();
        check(st.brickCount==1&&st.activeVoxelCount==1&&st.totalBytes>=st.brickBytes&&st.brickBytes>=sizeof(SparseBrickVolume<int>::Brick),"stats");
    }
    std::cout<<"SparseBrickVolume: ops="<<ops<<" regionCases="<<regionCases<<" rayCases="<<rayCases
             <<" rayHits="<<rayHits<<" skipCases=6\n";
    (void)skippedBricks;
}

// ---------------------------------------------------------------- Delaunay
using DT=DelaunayTetrahedralization;
D3 toD(const F3& p){return {p[0],p[1],p[2]};}

double orientD(const D3& a,const D3& b,const D3& c,const D3& d){
    const double u[3]={b[0]-a[0],b[1]-a[1],b[2]-a[2]},v[3]={c[0]-a[0],c[1]-a[1],c[2]-a[2]},w[3]={d[0]-a[0],d[1]-a[1],d[2]-a[2]};
    return u[0]*(v[1]*w[2]-v[2]*w[1])-u[1]*(v[0]*w[2]-v[2]*w[0])+u[2]*(v[0]*w[1]-v[1]*w[0]);
}
// Independent closest point on triangle: plane projection, else nearest edge point.
double closestTriangle(const D3& p,const D3& a,const D3& b,const D3& c){
    const auto sub=[](const D3& x,const D3& y){return D3{x[0]-y[0],x[1]-y[1],x[2]-y[2]};};
    const auto dot=[](const D3& x,const D3& y){return x[0]*y[0]+x[1]*y[1]+x[2]*y[2];};
    const D3 ab=sub(b,a),ac=sub(c,a),ap=sub(p,a);
    const double d00=dot(ab,ab),d01=dot(ab,ac),d11=dot(ac,ac),d20=dot(ap,ab),d21=dot(ap,ac);
    const double den=d00*d11-d01*d01;
    const double v=(d11*d20-d01*d21)/den,w=(d00*d21-d01*d20)/den;
    if(v>=0&&w>=0&&v+w<=1){
        D3 q{a[0]+v*ab[0]+w*ac[0],a[1]+v*ab[1]+w*ac[1],a[2]+v*ab[2]+w*ac[2]};
        return std::sqrt(dot(sub(p,q),sub(p,q)));
    }
    const auto seg=[&](const D3& x,const D3& y){
        const D3 xy=sub(y,x);double t=dot(sub(p,x),xy)/dot(xy,xy);t=std::clamp(t,0.0,1.0);
        const D3 q{x[0]+t*xy[0],x[1]+t*xy[1],x[2]+t*xy[2]};
        return std::sqrt(dot(sub(p,q),sub(p,q)));
    };
    return std::min({seg(a,b),seg(b,c),seg(c,a)});
}

struct DelaunayCounters {std::size_t sets=0,tets=0,sphereChecks=0,locates=0,outside=0,permutations=0;};

std::vector<std::array<uint32_t,4>> canonicalTets(const DT& dt,const std::vector<uint32_t>& idMap){
    std::vector<std::array<uint32_t,4>> out;
    for(const auto& t:dt.tetrahedra()){
        std::array<uint32_t,4> v{idMap[t.v[0]],idMap[t.v[1]],idMap[t.v[2]],idMap[t.v[3]]};
        int swaps=0;
        for(int i=0;i<4;++i)for(int j=0;j<3-i;++j)if(v[j]>v[j+1]){std::swap(v[j],v[j+1]);++swaps;}
        if(swaps&1)std::swap(v[2],v[3]);
        out.push_back(v);
    }
    std::sort(out.begin(),out.end());
    return out;
}

void validateDelaunay(const std::vector<F3>& pts,DelaunayCounters& cnt,Rng& rng,bool permute){
    DT dt;
    check(dt.build(pts)==DT::Status::Ok,"delaunay build ok");
    if(dt.status()!=DT::Status::Ok)return;
    ++cnt.sets;
    const auto& tets=dt.tetrahedra();
    cnt.tets+=tets.size();
    std::vector<uint32_t> reps;
    for(uint32_t i=0;i<pts.size();++i){
        const uint32_t r=dt.representative(i);
        check(r<=i&&pts[r]==pts[i],"representative");
        if(r==i)reps.push_back(i);
    }
    check(reps.size()==dt.vertexCount(),"vertex count");
    std::vector<int> used(pts.size(),0);
    double volume=0;
    for(uint32_t ti=0;ti<tets.size();++ti){
        const auto& t=tets[ti];
        const D3 a=toD(pts[t.v[0]]),b=toD(pts[t.v[1]]),c=toD(pts[t.v[2]]),d=toD(pts[t.v[3]]);
        check(exact_predicates::orient3dExact(a,b,c,d)>0,"positive orientation");
        volume+=orientD(a,b,c,d)/6.0;
        for(uint32_t s=0;s<4;++s){
            check(dt.representative(t.v[s])==t.v[s],"vertex is representative");
            used[t.v[s]]=1;
            const uint32_t nb=t.n[s];
            if(nb==DT::kNone)continue;
            const auto& u=tets[nb];
            int back=-1,shared=0;
            for(int k=0;k<4;++k){
                if(u.n[k]==ti)back=k;
                for(int m=0;m<4;++m)if(m!=int(s)&&u.v[k]==t.v[m])++shared;
            }
            check(back>=0&&shared==3,"adjacency symmetric");
            check(back>=0&&std::find(t.v.begin(),t.v.end(),u.v[back])==t.v.end(),"opposite vertices differ");
        }
        // Empty circumsphere (exact).
        for(uint32_t p:reps){
            if(p==t.v[0]||p==t.v[1]||p==t.v[2]||p==t.v[3])continue;
            ++cnt.sphereChecks;
            check(exact_predicates::insphereExact(a,b,c,d,toD(pts[p]))>=0,"empty circumsphere");
        }
    }
    for(uint32_t p:reps)check(used[p],"every vertex used");
    // Convex hull: every point on the inner side of every hull face; hull volume matches.
    double hullVolume=0;
    const D3 ref=toD(pts[reps[0]]);
    for(const auto& h:dt.hullFaces()){
        const auto f=DT::outwardFace(tets[h.tet],h.slot);
        const D3 a=toD(pts[f[0]]),b=toD(pts[f[1]]),c=toD(pts[f[2]]);
        for(uint32_t p:reps)check(exact_predicates::orient3dExact(a,b,c,toD(pts[p]))<=0,"hull convex");
        hullVolume-=orientD(a,b,c,ref)/6.0;
    }
    check(std::fabs(volume-hullVolume)<=1e-9*std::max(1.0,std::fabs(hullVolume)),"tets tile the hull");
    // Point location.
    D3 lo=toD(pts[0]),hi=lo;
    for(const auto& p:pts)for(int k=0;k<3;++k){lo[k]=std::min(lo[k],double(p[k]));hi[k]=std::max(hi[k],double(p[k]));}
    uint32_t hint=0;
    for(int q=0;q<300;++q){
        F3 p{};
        for(int k=0;k<3;++k){const double e=hi[k]-lo[k];p[k]=float(lo[k]-0.2*e+1.4*e*rng.unit());}
        if(q%10==0)p=pts[uint32_t(rng.range(0,int(pts.size())))];
        if(q%10==1){const auto& t=tets[uint32_t(rng.range(0,int(tets.size())))];
            for(int k=0;k<3;++k)p[k]=0.5f*(pts[t.v[0]][k]+pts[t.v[1]][k]);}   // on an edge
        const auto loc=dt.locate(p,q%3==0?0:hint);
        ++cnt.locates;
        check(loc.valid,"locate valid");
        bool anyContains=false;
        for(const auto& t:tets){
            bool in=true;
            for(int s=0;s<4&&in;++s){
                std::array<D3,4> v{toD(pts[t.v[0]]),toD(pts[t.v[1]]),toD(pts[t.v[2]]),toD(pts[t.v[3]])};
                v[s]=toD(p);
                in=exact_predicates::orient3dExact(v[0],v[1],v[2],v[3])>=0;
            }
            if(in){anyContains=true;break;}
        }
        check(loc.inside==anyContains,"locate inside matches brute force");
        if(loc.inside){
            hint=loc.tet;
            double sum=0;D3 r{0,0,0};
            for(int s=0;s<4;++s){
                check(loc.weights[s]>=0,"weights non-negative");sum+=loc.weights[s];
                for(int k=0;k<3;++k)r[k]+=double(loc.weights[s])*pts[loc.vertices[s]][k];
            }
            check(std::fabs(sum-1)<1e-5,"weights sum");
            const double scale=std::max({hi[0]-lo[0],hi[1]-lo[1],hi[2]-lo[2]});
            for(int k=0;k<3;++k)check(std::fabs(r[k]-p[k])<=2e-5*scale,"weights reproduce point");
            for(int s=0;s<4;++s){
                std::array<D3,4> v{toD(pts[loc.vertices[0]]),toD(pts[loc.vertices[1]]),toD(pts[loc.vertices[2]]),toD(pts[loc.vertices[3]])};
                v[s]=toD(p);
                check(exact_predicates::orient3dExact(v[0],v[1],v[2],v[3])>=0,"located tet contains point");
            }
        }else{
            ++cnt.outside;
            double best=std::numeric_limits<double>::infinity();
            for(const auto& h:dt.hullFaces()){
                const auto f=DT::outwardFace(tets[h.tet],h.slot);
                best=std::min(best,closestTriangle(toD(p),toD(pts[f[0]]),toD(pts[f[1]]),toD(pts[f[2]])));
            }
            check(std::fabs(double(loc.distance)-best)<=1e-5*std::max(1.0,best),"outside distance = nearest hull face");
            check(loc.vertices[3]==DT::kNone&&loc.weights[3]==0,"outside flag");
            D3 r{0,0,0};double sum=0;
            for(int s=0;s<3;++s){sum+=loc.weights[s];for(int k=0;k<3;++k)r[k]+=double(loc.weights[s])*pts[loc.vertices[s]][k];}
            double d=0;for(int k=0;k<3;++k)d+=(r[k]-p[k])*(r[k]-p[k]);
            check(std::fabs(sum-1)<1e-5&&std::fabs(std::sqrt(d)-loc.distance)<=1e-4*std::max(1.0,best),"outside weights give closest point");
        }
    }
    // Insertion-order independence: a permuted input yields the same tetrahedra.
    if(permute){
        std::vector<uint32_t> perm(pts.size());
        for(uint32_t i=0;i<perm.size();++i)perm[i]=i;
        for(std::size_t i=perm.size();i>1;--i)std::swap(perm[i-1],perm[std::size_t(rng.range(0,int(i)))]);
        std::vector<F3> shuffled(pts.size());
        for(uint32_t i=0;i<perm.size();++i)shuffled[i]=pts[perm[i]];
        DT other;
        check(other.build(shuffled)==DT::Status::Ok,"permuted build");
        std::vector<uint32_t> identity(pts.size());
        for(uint32_t i=0;i<identity.size();++i)identity[i]=i;
        check(canonicalTets(other,perm)==canonicalTets(dt,identity),"insertion order independent");
        ++cnt.permutations;
        DT again;again.build(pts);
        bool same=again.tetrahedra().size()==tets.size();
        for(std::size_t i=0;same&&i<tets.size();++i)same=again.tetrahedra()[i].v==tets[i].v&&again.tetrahedra()[i].n==tets[i].n;
        check(same,"rebuild identical");
    }
}

void testDelaunay(){
    // Predicate conventions and exactness.
    {
        const D3 a{0,0,0},b{1,0,0},c{0,1,0},d{0,0,1};
        check(exact_predicates::orient3d(a,b,c,d)>0,"orient sign");
        check(exact_predicates::insphere(a,b,c,d,{0.25,0.25,0.25})<0,"insphere inside");
        check(exact_predicates::insphere(a,b,c,d,{5,5,5})>0,"insphere outside");
        check(exact_predicates::insphere(a,b,c,d,{1,1,0})==0,"insphere on sphere");
        // Cospherical cube corners far from the origin: exactly zero.
        const double o=1048576.5;
        check(exact_predicates::insphere({o,o,o},{o+1,o,o},{o,o+1,o},{o,o,o+1},{o+1,o+1,o+1})==0,"insphere exact far");
        check(exact_predicates::orient3d({o,o,o},{o+1,o+1,o},{o+2,o+2,o},{o,o+3,o+7})==0,"orient exact collinear");
        Rng rng(77);std::size_t agree=0;
        for(int i=0;i<2000;++i){
            // Nearly coplanar: filter result must equal the exact one.
            D3 p[4];
            for(int k=0;k<3;++k)for(int j=0;j<3;++j)p[k][j]=rng.uniform(-1,1);
            const double s=rng.uniform(0,1),t=rng.uniform(0,1);
            for(int j=0;j<3;++j)p[3][j]=p[0][j]+s*(p[1][j]-p[0][j])+t*(p[2][j]-p[0][j]);
            p[3][rng.range(0,3)]+=double(rng.range(-2,3))*1e-17;
            agree+=exact_predicates::orient3d(p[0],p[1],p[2],p[3])==exact_predicates::orient3dExact(p[0],p[1],p[2],p[3]);
        }
        check(agree==2000,"filter agrees with exact");
    }
    // Failures.
    {
        DT dt;
        const std::vector<F3> three{{0,0,0},{1,0,0},{0,1,0}};
        check(dt.build(three)==DT::Status::TooFewPoints&&dt.tetrahedra().empty(),"too few");
        const std::vector<F3> dup{{0,0,0},{1,0,0},{0,1,0},{0,1,0},{1,0,0}};
        check(dt.build(dup)==DT::Status::TooFewPoints,"too few unique");
        std::vector<F3> planar;Rng r(5);
        for(int i=0;i<50;++i)planar.push_back({r.uniform(-1,1),r.uniform(-1,1),2.0f});
        check(dt.build(planar)==DT::Status::Degenerate&&!dt.locate({0,0,0}).valid,"coplanar");
        std::vector<F3> line;
        for(int i=0;i<20;++i)line.push_back({float(i),float(2*i),float(-i)});
        check(dt.build(line)==DT::Status::Degenerate,"collinear");
        std::vector<F3> bad{{0,0,0},{1,0,0},{0,1,0},{0,0,std::numeric_limits<float>::infinity()}};
        check(dt.build(bad)==DT::Status::NonFinite,"non-finite");
    }
    DelaunayCounters cnt;
    for(uint64_t seed=1;seed<=4;++seed){
        Rng rng(seed+100);
        std::vector<F3> pts;
        const int n=seed==1?8:(seed==2?60:200);
        for(int i=0;i<n;++i)pts.push_back({rng.uniform(-10,10),rng.uniform(-10,10),rng.uniform(-3,3)});
        validateDelaunay(pts,cnt,rng,true);
    }
    {   // Probe lattice: maximally cospherical.
        Rng rng(201);
        std::vector<F3> pts;
        for(int z=0;z<4;++z)for(int y=0;y<5;++y)for(int x=0;x<5;++x)pts.push_back({float(x)*2.0f,float(y)*2.0f,float(z)*3.0f});
        validateDelaunay(pts,cnt,rng,true);
        // Lattice plus duplicates and an interior jittered layer.
        for(int i=0;i<30;++i)pts.push_back(pts[std::size_t(rng.range(0,100))]);
        for(int i=0;i<20;++i)pts.push_back({float(rng.range(0,9)),float(rng.range(0,9)),float(rng.range(0,10))});
        validateDelaunay(pts,cnt,rng,false);
    }
    {   // Points on a sphere (all cospherical) plus a few on its axes.
        Rng rng(301);
        std::vector<F3> pts{{3,0,0},{-3,0,0},{0,3,0},{0,-3,0},{0,0,3},{0,0,-3}};
        for(int i=0;i<12;++i){const float s=i%2?1.0f:-1.0f;pts.push_back({s*1.0f,2.0f,2.0f});pts.push_back({2.0f,s*2.0f,1.0f});}
        std::sort(pts.begin(),pts.end());pts.erase(std::unique(pts.begin(),pts.end()),pts.end());
        validateDelaunay(pts,cnt,rng,true);
    }
    {   // Many coplanar subsets: points on three parallel planes with integer coordinates.
        Rng rng(401);
        std::vector<F3> pts;
        for(int i=0;i<90;++i)pts.push_back({float(rng.range(-6,7)),float(rng.range(-6,7)),float(2*rng.range(0,3))});
        validateDelaunay(pts,cnt,rng,false);
        std::sort(pts.begin(),pts.end());pts.erase(std::unique(pts.begin(),pts.end()),pts.end());
        validateDelaunay(pts,cnt,rng,true);
    }
    std::cout<<"Delaunay: sets="<<cnt.sets<<" tets="<<cnt.tets<<" emptySphereChecks="<<cnt.sphereChecks
             <<" locates="<<cnt.locates<<" outside="<<cnt.outside<<" permutationChecks="<<cnt.permutations<<"\n";
}

// ---------------------------------------------------------------- kd-tree
template<std::size_t Dim>
void kdCase(const std::vector<std::array<float,Dim>>& pts,uint32_t leaf,Rng& rng,std::size_t& queries){
    KdTree<Dim> tree;
    check(tree.build(pts,leaf),"kd build");
    using N=typename KdTree<Dim>::Neighbor;
    for(int q=0;q<60;++q,++queries){
        std::array<float,Dim> p{};
        for(std::size_t k=0;k<Dim;++k)p[k]=float(rng.range(-12,13))*0.5f;
        if(q%4==0&&!pts.empty())p=pts[std::size_t(rng.range(0,int(pts.size())))];
        const float r=float(rng.range(0,12))*0.5f;
        std::vector<uint32_t> got,want;
        tree.radius(p,r,got);
        for(uint32_t i=0;i<pts.size();++i)if(KdTree<Dim>::squaredDistance(pts[i],p)<=double(r)*double(r))want.push_back(i);
        check(got==want,"kd radius");
        std::vector<N> all;
        for(uint32_t i=0;i<pts.size();++i)all.push_back({i,KdTree<Dim>::squaredDistance(pts[i],p)});
        std::sort(all.begin(),all.end(),[](const N& a,const N& b){
            return a.distanceSquared<b.distanceSquared||(a.distanceSquared==b.distanceSquared&&a.id<b.id);});
        for(std::size_t k:{std::size_t(1),std::size_t(3),std::size_t(10),pts.size()+5}){
            std::vector<N> knn;
            tree.nearestK(p,k,knn);
            const std::size_t m=std::min(k,all.size());
            bool same=knn.size()==m;
            for(std::size_t i=0;same&&i<m;++i)same=knn[i].id==all[i].id&&knn[i].distanceSquared==all[i].distanceSquared;
            check(same,"kd knn");
        }
        N best;
        const bool found=tree.nearest(p,best);
        check(found==!all.empty()&&(!found||(best.id==all[0].id&&best.distanceSquared==all[0].distanceSquared)),"kd nearest");
    }
}

void testKdTree(){
    std::size_t queries=0,sets=0;
    for(uint64_t seed=1;seed<=5;++seed){
        Rng rng(seed+500);
        for(int n:{0,1,2,7,64,700}){
            std::vector<F3> pts;
            for(int i=0;i<n;++i){
                // Half-integer lattice: many equal coordinates and exact distance ties.
                pts.push_back({float(rng.range(-10,11))*0.5f,float(rng.range(-10,11))*0.5f,float(rng.range(-4,5))*0.5f});
                if(i%9==0&&i)pts.push_back(pts[std::size_t(i-1)]);   // duplicates
            }
            for(uint32_t leaf:{1u,4u,16u}){kdCase<3>(pts,leaf,rng,queries);++sets;}
            std::vector<std::array<float,2>> flat;
            for(const auto& p:pts)flat.push_back({p[0],p[1]});
            kdCase<2>(flat,4,rng,queries);++sets;
        }
    }
    KdTree<3> t;
    std::vector<F3> bad{{0,0,0},{std::nanf(""),0,0}};
    check(!t.build(bad)&&t.empty(),"kd non-finite refused");
    check(!t.build(std::vector<F3>{{0,0,0}},0),"kd leaf 0 refused");
    std::cout<<"KdTree: sets="<<sets<<" queries="<<queries<<" (radius + 4 knn sizes + nearest each)\n";
}

// ---------------------------------------------------------------- spheres
// Smallest sphere with the given points on its boundary (independent formulas).
bool boundarySphere(const std::vector<D3>& s,D3& c,double& r){
    const auto sub=[](const D3& x,const D3& y){return D3{x[0]-y[0],x[1]-y[1],x[2]-y[2]};};
    const auto dot=[](const D3& x,const D3& y){return x[0]*y[0]+x[1]*y[1]+x[2]*y[2];};
    const auto cross=[](const D3& x,const D3& y){return D3{x[1]*y[2]-x[2]*y[1],x[2]*y[0]-x[0]*y[2],x[0]*y[1]-x[1]*y[0]};};
    if(s.size()==1){c=s[0];r=0;return true;}
    if(s.size()==2){for(int k=0;k<3;++k)c[k]=0.5*(s[0][k]+s[1][k]);r=0.5*std::sqrt(dot(sub(s[0],s[1]),sub(s[0],s[1])));return true;}
    if(s.size()==3){
        const D3 u=sub(s[1],s[0]),v=sub(s[2],s[0]),w=cross(u,v);
        const double ww=dot(w,w);
        if(!(ww>1e-18*dot(u,u)*dot(v,v)))return false;
        const D3 a=cross(v,w),b=cross(w,u);
        for(int k=0;k<3;++k)c[k]=s[0][k]+(dot(u,u)*a[k]+dot(v,v)*b[k])/(2*ww);
        r=std::sqrt(dot(sub(c,s[0]),sub(c,s[0])));return true;
    }
    const D3 u=sub(s[1],s[0]),v=sub(s[2],s[0]),w=sub(s[3],s[0]);
    const double det=dot(u,cross(v,w));
    if(!(std::fabs(det)>1e-12*std::sqrt(dot(u,u)*dot(v,v)*dot(w,w))))return false;
    const D3 x=cross(v,w),y=cross(w,u),z=cross(u,v);
    for(int k=0;k<3;++k)c[k]=s[0][k]+(dot(u,u)*x[k]+dot(v,v)*y[k]+dot(w,w)*z[k])/(2*det);
    r=std::sqrt(dot(sub(c,s[0]),sub(c,s[0])));return true;
}
double bruteMinRadius(const std::vector<F3>& pts){
    std::vector<D3> p;for(const auto& q:pts)p.push_back(toD(q));
    const std::size_t n=p.size();double best=std::numeric_limits<double>::infinity();
    std::vector<std::size_t> idx;
    const auto tryset=[&](){
        std::vector<D3> s;for(auto i:idx)s.push_back(p[i]);
        D3 c;double r;
        if(!boundarySphere(s,c,r)||r>=best)return;
        for(const auto& q:p){double d=0;for(int k=0;k<3;++k)d+=(q[k]-c[k])*(q[k]-c[k]);if(std::sqrt(d)>r*(1+1e-9)+1e-9)return;}
        best=r;
    };
    for(std::size_t a=0;a<n;++a){idx={a};tryset();
        for(std::size_t b=a+1;b<n;++b){idx={a,b};tryset();
            for(std::size_t c=b+1;c<n;++c){idx={a,b,c};tryset();
                for(std::size_t d=c+1;d<n;++d){idx={a,b,c,d};tryset();}}}}
    return best;
}
bool contains(const BoundingSphere& s,const F3& p,float pr=0){
    const double d=std::sqrt(std::pow(double(p[0])-s.center[0],2)+std::pow(double(p[1])-s.center[1],2)+std::pow(double(p[2])-s.center[2],2));
    return d+pr<=double(s.radius);
}

void testBoundingSpheres(){
    std::size_t small=0,large=0,degenerate=0,merges=0;
    Rng rng(900);
    for(int t=0;t<600;++t,++small){
        const int n=1+t%9;
        std::vector<F3> pts;
        for(int i=0;i<n;++i){
            if(t%5==0)pts.push_back({float(rng.range(-3,4)),float(rng.range(-3,4)),0.0f});          // coplanar, ties
            else if(t%7==0)pts.push_back({float(rng.range(-3,4)),2.0f*float(rng.range(-3,4)),1.0f}); // degenerate mixes
            else pts.push_back({rng.uniform(-5,5),rng.uniform(-5,5),rng.uniform(-5,5)});
        }
        const auto w=minimalBoundingSphere(pts),r=ritterBoundingSphere(pts);
        bool all=w.valid()&&r.valid();
        for(const auto& p:pts)all=all&&contains(w,p)&&contains(r,p);
        check(all,"spheres contain points");
        const double opt=bruteMinRadius(pts);
        check(std::fabs(double(w.radius)-opt)<=1e-5*std::max(1.0,opt),"welzl optimal (brute force)");
        check(double(r.radius)>=opt-1e-5*std::max(1.0,opt),"ritter >= optimum");
    }
    for(int n:{100,2000,20000}){
        ++large;
        std::vector<F3> pts;
        for(int i=0;i<n;++i){
            // Points on/in an ellipsoid shell, sorted along x (adversarial order for naive Welzl).
            const float a=rng.uniform(0,6.2831853f),b=rng.uniform(-1,1),s=std::sqrt(1-b*b),rad=i%3?1.0f:rng.unit();
            pts.push_back({7.0f+4.0f*rad*s*std::cos(a),-2.0f+2.0f*rad*s*std::sin(a),1.5f*rad*b});
        }
        std::sort(pts.begin(),pts.end());
        const auto w=minimalBoundingSphere(pts),r=ritterBoundingSphere(pts);
        bool all=true;for(const auto& p:pts)all=all&&contains(w,p)&&contains(r,p);
        check(all,"large spheres contain");
        // Lower bound: half the largest distance from the farthest pair found from point 0.
        double far=0;
        for(const auto& p:pts)for(const auto& q:{pts.front(),pts.back()})
            far=std::max(far,std::sqrt(std::pow(double(p[0])-q[0],2)+std::pow(double(p[1])-q[1],2)+std::pow(double(p[2])-q[2],2)));
        check(double(w.radius)>=far*0.5-1e-4&&w.radius<=r.radius*(1+1e-6f),"welzl between bounds");
        check(w.radius<=4.0001f,"welzl tight on ellipsoid");
        const auto again=minimalBoundingSphere(pts);
        check(again.center==w.center&&again.radius==w.radius,"welzl deterministic");
    }
    {
        ++degenerate;
        std::vector<F3> same(10,F3{1,2,3});
        const auto w=minimalBoundingSphere(same);
        check(w.valid()&&w.radius==0&&w.center==F3{1,2,3},"identical points");
        std::vector<F3> line;for(int i=0;i<=10;++i)line.push_back({float(i),0,0});
        const auto l=minimalBoundingSphere(line);
        check(std::fabs(l.radius-5)<1e-5f&&std::fabs(l.center[0]-5)<1e-5f,"collinear");
        check(!minimalBoundingSphere(std::vector<F3>{}).valid()&&!ritterBoundingSphere(std::vector<F3>{}).valid(),"empty");
        check(!minimalBoundingSphere(std::vector<F3>{{0,0,std::nanf("")}}).valid(),"nan");
    }
    for(int t=0;t<300;++t,++merges){
        BoundingSphere a{{rng.uniform(-5,5),rng.uniform(-5,5),rng.uniform(-5,5)},rng.uniform(0,3)};
        BoundingSphere b{{rng.uniform(-5,5),rng.uniform(-5,5),rng.uniform(-5,5)},rng.uniform(0,3)};
        if(t%10==0)b={a.center,a.radius*0.5f};
        const auto m=mergeBoundingSpheres(a,b);
        check(contains(m,a.center,a.radius)&&contains(m,b.center,b.radius),"merge contains");
        double d=0;for(int k=0;k<3;++k)d+=std::pow(double(a.center[k])-b.center[k],2);
        const double opt=std::max({double(a.radius),double(b.radius),(std::sqrt(d)+a.radius+b.radius)*0.5});
        check(double(m.radius)<=opt*(1+1e-5)+1e-6,"merge optimal");
        std::vector<BoundingSphere> many{a,b,BoundingSphere{},BoundingSphere{{1,1,1},0.5f}};
        const auto u=boundingSphereOfSpheres(many);
        check(contains(u,a.center,a.radius)&&contains(u,b.center,b.radius)&&contains(u,{1,1,1},0.5f),"union contains");
    }
    std::cout<<"BoundingSphere: smallBruteForce="<<small<<" large="<<large<<" degenerateSets="<<degenerate<<" merges="<<merges<<"\n";
}

} // namespace

int main(){
    testBricks();
    testDelaunay();
    testKdTree();
    testBoundingSpheres();
    if(failures){std::cerr<<"SPATIUM structures44 FAILED checks="<<failures<<"\n";return 1;}
    std::cout<<"SPATIUM structures44 PASS\n";
    return 0;
}
