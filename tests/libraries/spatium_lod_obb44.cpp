// SPATIUM stage 44: quadtree LOD selection and oriented boxes.
// Brute-force oracles plus parity against verbatim legacy copies of the
// migrated owners (MACRO planView, planet CDLOD walk, physics static-box
// SAT/extent, local fog box SDF). Link: Macro.cpp and LocalFog.cpp (targets
// aiverse_macro and the render target that owns LocalFog.cpp).
#include "engine/spatial/QuadtreeLod.h"
#include "engine/spatial/OrientedBox.h"
#include "engine/render/Macro.h"
#include "engine/render/LocalFog.h"
#include "engine/physics/StaticBoxBatch.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace sp=aiverse::spatial;

static int failures=0;
#define CHECK(c) do{if(!(c)){++failures;if(failures<20)std::fprintf(stderr,"FAIL %s:%d %s\n",__FILE__,__LINE__,#c);}}while(0)

struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed):s(seed*0x9e3779b97f4a7c15ull+1){}
    uint64_t next(){s^=s<<13;s^=s>>7;s^=s<<17;return s;}
    double unit(){return double(next()>>11)*(1.0/9007199254740992.0);}
    double range(double a,double b){return a+(b-a)*unit();}
    uint32_t below(uint32_t n){return uint32_t(next()%n);}
};
template<class T> static bool same(const T& a,const T& b){return std::memcmp(&a,&b,sizeof(T))==0;}

// ===================================================================== legacy
namespace legacy_macro {
using namespace aiverse::render;
using namespace aiverse::render::macro;
bool finite(float v) { return std::isfinite(v); }
bool finite(float3 v) { return finite(v.x) && finite(v.y) && finite(v.z); }
bool unit(float3 v) { return finite(v) && std::abs(dot(v,v)-1.f) < 1e-4f; }
bool safeCellOrigin(int64_t x, uint32_t side) {
    return x <= std::numeric_limits<int64_t>::max() - int64_t(side-1);
}
bool validView(const ViewConfig& v) {
    if (uint8_t(v.maxDetail)>uint8_t(DetailLevel::Macro3) ||
        !finite(v.cameraPosition) || !unit(v.cameraForward) ||
        !finite(v.pixelScale) || v.pixelScale <= 0 ||
        !finite(v.nearDepth) || v.nearDepth <= 0 ||
        !finite(v.pointPixels) || !finite(v.surfelPixels) || !finite(v.analyticPixels) ||
        v.pointPixels <= 0 || v.pointPixels >= v.surfelPixels ||
        v.surfelPixels >= v.analyticPixels || !v.maxVisitedNodes ||
        v.maxVisitedNodes > maxPlanNodes || !v.maxRegions ||
        v.maxRegions > maxPlanNodes ||
        v.maxExplicitGrains > uint64_t(maxSideCells)*maxSideCells) return false;
    for (float x : v.worldToClip.m) if (!finite(x)) return false;
    return true;
}
struct Node { uint32_t u, v, side; };
struct Bounds { float3 centre; double radius, depth; };
Bounds bounds(const Patch& p, const ViewConfig& view, Node n) {
    const float half = float(n.side)*.5f;
    const float s = p.profile.cellMetres;
    const float3 c = p.origin + p.axisU*((float(n.u)+half)*s)
                             + p.axisV*((float(n.v)+half)*s);
    // Inflate for the accepted near-orthonormal frame tolerance.
    const double r = double(half)*s*1.4142135623730951*1.001 +
                     p.profile.maxHeight + p.profile.maxDiameter + p.maxSurfaceDisplacementMetres;
    // Allow roundoff of render-origin-relative float centre arithmetic.
    const double pad = 8.0*std::numeric_limits<float>::epsilon()*
        (std::abs(double(c.x))+std::abs(double(c.y))+std::abs(double(c.z))+r+1.0);
    const double d = (double(c.x)-view.cameraPosition.x)*view.cameraForward.x +
                     (double(c.y)-view.cameraPosition.y)*view.cameraForward.y +
                     (double(c.z)-view.cameraPosition.z)*view.cameraForward.z;
    return {c,r+pad,d};
}
bool outside(const ViewConfig& v, const Bounds& b) {
    if (!v.frustumCull) return false;
    // Homogeneous clip half-spaces. Plane need not be normalized.
    const auto plane = [&](int row, double sign, bool w) {
        double p[4]{};
        for(int i=0;i<4;++i)
            p[i]=(w?double(v.worldToClip.at(3,i)):0.0)+sign*v.worldToClip.at(row,i);
        const double length = std::sqrt(p[0]*p[0]+p[1]*p[1]+p[2]*p[2]);
        const double distance = p[0]*b.centre.x+p[1]*b.centre.y+p[2]*b.centre.z+p[3];
        return distance < -b.radius*length;
    };
    return plane(0,1,true) || plane(0,-1,true) ||
           plane(1,1,true) || plane(1,-1,true) ||
           plane(2,1,!v.clipDepthZeroToOne) || plane(2,-1,true);
}
Representation choose(const ViewConfig& v, double pixels) {
    if (v.maxDetail==DetailLevel::Macro3 && pixels >= v.analyticPixels) return Representation::Analytic;
    if ((v.maxDetail==DetailLevel::Macro3||v.maxDetail==DetailLevel::Macro2) &&
        pixels >= v.surfelPixels) return Representation::Surfel;
    if (v.maxDetail!=DetailLevel::Base && pixels >= v.pointPixels) return Representation::Point;
    return Representation::Aggregate;
}
double pixels(const ViewConfig& v, double diameter, double depth) {
    return diameter*v.pixelScale/(v.orthographic?1.0:std::max(double(v.nearDepth),depth));
}
bool legacyPlanView(const Patch& p, const ViewConfig& v, ViewPlan& out, std::string* error) {
    if (!validatePatch(p) || !validView(v)) {
        if(error) *error="invalid MACRO patch or view";
        return false;
    }
    ViewPlan plan{};
    plan.virtualGrains = uint64_t(p.sideCells)*p.sideCells;
    if(analyticOnlyLayout(p.profile.layoutVersion)){
        plan.regions.push_back({0,0,p.sideCells,Representation::Aggregate});
        plan.aggregateGrains=plan.virtualGrains;plan.visitedNodes=1;
        out=std::move(plan);if(error)error->clear();return true;
    }
    plan.regions.reserve(std::min(v.maxRegions,256u));
    std::vector<Node> pending;
    pending.reserve(48); // depth <= 15, at most 3 deferred siblings per level
    pending.push_back({0,0,p.sideCells});
    const auto emit=[&](Node n, Representation mode) {
        const Region r{n.u,n.v,n.side,mode};
        plan.regions.push_back(r);
        if(mode==Representation::Aggregate) plan.aggregateGrains+=r.grainCount();
        else plan.explicitGrains+=r.grainCount();
    };
    while (!pending.empty()) {
        const Node n=pending.back();
        pending.pop_back();
        ++plan.visitedNodes;
        const uint64_t count=uint64_t(n.side)*n.side;
        const Bounds b=bounds(p,v,n);
        if (outside(v,b)) { plan.culledGrains+=count; continue; }
        const auto nearMode=choose(v,pixels(v,grainMaximumTransverseMetres(p.profile),b.depth-b.radius));
        const auto farMode=choose(v,pixels(v,grainMaximumTransverseMetres(p.profile),b.depth+b.radius));
        if (nearMode==Representation::Aggregate) { emit(n,nearMode); continue; }
        const uint64_t remaining=v.maxExplicitGrains-plan.explicitGrains;
        const bool fits=count<=remaining;
        if(fits && (nearMode==farMode || n.side==1)) { emit(n,nearMode); continue; }
        // Every queued node needs at least one future visit and region slot.
        // Never subdivide if it would jeopardize coverage or bounded work.
        if (n.side>1 && remaining>0 &&
            uint64_t(plan.visitedNodes)+pending.size()+4<=v.maxVisitedNodes &&
            uint64_t(plan.regions.size())+pending.size()+4<=v.maxRegions) {
            const uint32_t h=n.side/2;
            std::array<Node,4> children{{{n.u,n.v,h},{n.u+h,n.v,h},
                                       {n.u,n.v+h,h},{n.u+h,n.v+h,h}}};
            // Far-to-near push, so nearest is popped first. Stable tie-break.
            std::sort(children.begin(),children.end(),[&](Node a,Node c) {
                const double da=bounds(p,v,a).depth, dc=bounds(p,v,c).depth;
                if(da!=dc) return da>dc;
                if(a.v!=c.v) return a.v>c.v;
                return a.u>c.u;
            });
            for(auto child:children) pending.push_back(child);
        } else {
            // If a mixed-LOD node still fits the grain budget, the
            // conservative higher detail is safe; otherwise retain base.
            plan.budgetLimited=true;
            emit(n,fits?nearMode:Representation::Aggregate);
        }
    }
    out=std::move(plan);
    if(error) error->clear();
    return true;
}
} // namespace legacy_macro

namespace legacy_fog {
using namespace aiverse::render;
bool finite(float3 v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);}
bool validate(FogRegion& r){
    if((r.shape!=FogShape::Sphere&&r.shape!=FogShape::Obb)||!finite(r.center)||
       std::max({std::abs(r.center.x),std::abs(r.center.y),std::abs(r.center.z)})>1000000.f||
       !std::isfinite(r.feather)||r.feather<0||r.feather>50000)return false;
    if(r.shape==FogShape::Sphere){if(!std::isfinite(r.radius)||r.radius<=0||r.radius>50000)return false;r.orientation={};r.halfExtents={r.radius,r.radius,r.radius};}
    else {if(!finite(r.halfExtents)||std::min({r.halfExtents.x,r.halfExtents.y,r.halfExtents.z})<=0||std::max({r.halfExtents.x,r.halfExtents.y,r.halfExtents.z})>50000)return false;
        const auto q=r.orientation;const double n=double(q.x)*q.x+double(q.y)*q.y+double(q.z)*q.z+double(q.w)*q.w;
        if(!std::isfinite(n)||n<1e-12)return false;
        const float inv=float(1/std::sqrt(n));r.orientation={q.x*inv,q.y*inv,q.z*inv,q.w*inv};}
    return true;
}
float legacyFogRegionWeight(const FogRegion& region,float3 point){
    FogRegion r=region;if(!validate(r)||!finite(point))return 0;
    const auto p=point-r.center;float sdf=length(p)-r.radius;
    if(r.shape==FogShape::Obb){const auto q=r.orientation;
        const float3 d{std::abs(dot(p,q.rotate({1,0,0})))-r.halfExtents.x,std::abs(dot(p,q.rotate({0,1,0})))-r.halfExtents.y,std::abs(dot(p,q.rotate({0,0,1})))-r.halfExtents.z};
        sdf=length(float3{std::max(d.x,0.f),std::max(d.y,0.f),std::max(d.z,0.f)})+std::min(std::max({d.x,d.y,d.z}),0.f);}
    if(r.feather==0)return sdf<=0?1.f:0.f;
    const float t=std::clamp((sdf+r.feather)/r.feather,0.f,1.f);return 1-t*t*(3-2*t);
}
} // namespace legacy_fog

namespace legacy_phys {
using aiverse::physics::StaticBoxAxes;
using aiverse::physics::kStaticBoxIdentity;
using aiverse::physics::StaticBoxInput;
using aiverse::physics::StaticBoxBody;
using aiverse::physics::kStaticBoxBatchLimit;
namespace static_box_detail {
using V=std::array<double,3>;
inline double dot(const V& a,const V& b) {
    return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
}
inline V cross(const V& a,const V& b) {
    return {a[1]*b[2]-a[2]*b[1],a[2]*b[0]-a[0]*b[2],a[0]*b[1]-a[1]*b[0]};
}
inline bool validAxes(const StaticBoxAxes& a) {
    for(const auto& u:a)for(double v:u)if(!std::isfinite(v))return false;
    for(int i=0;i<3;++i)for(int j=0;j<3;++j)
        if(std::abs(dot(a[i],a[j])-(i==j?1.:0.))>1e-8)return false;
    return std::abs(dot(cross(a[0],a[1]),a[2])-1.)<=1e-8;
}
// Axes are columns of the local-to-world rotation. Quaternion order x,y,z,w.
inline bool rotation(const StaticBoxAxes& a,std::array<float,4>& out,StaticBoxAxes& reconstructed) {
    if(!validAxes(a))return false;
    const auto m=[&](int row,int col){return a[col][row];};
    std::array<double,4> q{};
    const double trace=m(0,0)+m(1,1)+m(2,2);
    if(trace>0) {
        const double s=2*std::sqrt(1+trace);
        q={(m(2,1)-m(1,2))/s,(m(0,2)-m(2,0))/s,(m(1,0)-m(0,1))/s,s/4};
    } else {
        int i=0;
        if(m(1,1)>m(i,i))i=1;
        if(m(2,2)>m(i,i))i=2;
        const int j=(i+1)%3,k=(i+2)%3;
        const double s=2*std::sqrt(1+m(i,i)-m(j,j)-m(k,k));
        q[i]=s/4;q[j]=(m(j,i)+m(i,j))/s;q[k]=(m(k,i)+m(i,k))/s;
        q[3]=(m(k,j)-m(j,k))/s;
    }
    const double n=std::sqrt(q[0]*q[0]+q[1]*q[1]+q[2]*q[2]+q[3]*q[3]);
    if(!std::isfinite(n)||n<=0)return false;
    // Canonical sign (including half turns), independent of matrix branch.
    for(int i=3;i>=0;--i)if(q[i]!=0){if(q[i]<0)for(auto& x:q)x=-x;break;}
    for(int i=0;i<4;++i)out[i]=static_cast<float>(q[i]/n);
    // Model the Scene's float quaternion normalization; precision check below
    // compares corners in double from the quantized, normalized descriptor.
    const float l=std::sqrt(out[0]*out[0]+out[1]*out[1]+out[2]*out[2]+out[3]*out[3]);
    if(!std::isfinite(l)||l<=0)return false;
    const double x=out[0]/l,y=out[1]/l,z=out[2]/l,w=out[3]/l;
    reconstructed={{{1-2*(y*y+z*z),2*(x*y+w*z),2*(x*z-w*y)},
                    {2*(x*y-w*z),1-2*(x*x+z*z),2*(y*z+w*x)},
                    {2*(x*z+w*y),2*(y*z-w*x),1-2*(x*x+y*y)}}};
    return true;
}
inline double projectedRadius(const StaticBoxAxes& a,const V& h,const V& n) {
    return h[0]*std::abs(dot(a[0],n))+h[1]*std::abs(dot(a[1],n))+h[2]*std::abs(dot(a[2],n));
}
// Source OBB SAT, with the original 1 nm shared-face tolerance. No contact
// margin or solver claim. Fast world-axis rejection precedes the 15 axes.
inline bool interiorsOverlap(const V& c,const StaticBoxAxes& a,const V& h,
                             const V& d,const StaticBoxAxes& b,const V& k) {
    const V delta{d[0]-c[0],d[1]-c[1],d[2]-c[2]};
    if(a==kStaticBoxIdentity&&b==kStaticBoxIdentity) {
        for(int i=0;i<3;++i)
            if(std::min(c[i]+h[i],d[i]+k[i])-std::max(c[i]-h[i],d[i]-k[i])<=1e-9)return false;
        return true;
    }
    const auto separated=[&](const V& axis) {
        const double len=std::sqrt(dot(axis,axis));
        if(len<=1e-12)return false;
        const V n{axis[0]/len,axis[1]/len,axis[2]/len};
        return projectedRadius(a,h,n)+projectedRadius(b,k,n)-std::abs(dot(delta,n))<=1e-9;
    };
    for(const auto& n:a)if(separated(n))return false;
    for(const auto& n:b)if(separated(n))return false;
    for(const auto& u:a)for(const auto& v:b)if(separated(cross(u,v)))return false;
    return true;
}
} // namespace static_box_detail
inline bool legacyPrepareStaticBoxes(const std::array<double,3>& translation,
                               const std::vector<StaticBoxInput>& boxes,
                               std::vector<StaticBoxBody>& out) {
    if (boxes.empty() || boxes.size() > kStaticBoxBatchLimit) return false;
    for (double t : translation) if (!std::isfinite(t) || std::abs(t) > 100000) return false;
    std::vector<StaticBoxBody> next;
    next.reserve(boxes.size());
    for (const auto& b : boxes) {
        StaticBoxBody d;
        StaticBoxAxes actual;
        if(!static_box_detail::rotation(b.axes,d.rotation,actual))return false;
        std::array<double,3> center{};
        for (std::size_t a=0; a<3; ++a) {
            const double c=b.centerM[a]+translation[a], h=b.halfExtentsM[a];
            if (!std::isfinite(b.centerM[a]) || !std::isfinite(h) || h<0.005 || h>10000 ||
                !std::isfinite(c) || std::abs(c)>100000) return false;
            center[a]=c;
            d.position[a]=static_cast<float>(c); d.size[a]=static_cast<float>(2*h);
        }
        // The entire world OBB must fit the backend coordinate envelope.
        // Worst corner error per coordinate (including quaternion conversion).
        for(std::size_t a=0;a<3;++a) {
            double extent=0,error=std::abs(double(d.position[a])-center[a]);
            for(std::size_t i=0;i<3;++i) {
                extent+=std::abs(b.axes[i][a])*b.halfExtentsM[i];
                error+=std::abs(actual[i][a]*(double(d.size[i])/2)-b.axes[i][a]*b.halfExtentsM[i]);
            }
            if(std::abs(center[a])+extent>100000||error>0.001)return false;
        }
        next.push_back(d);
    }
    // Reject overlapping interiors in source-local coordinates. Shared faces
    // are intentional; 1 nm numerical noise is tolerated, not a contact margin.
    for (std::size_t i=0; i<boxes.size(); ++i) for (std::size_t j=0; j<i; ++j) {
        const auto& x=boxes[i];const auto& y=boxes[j];
        if(static_box_detail::interiorsOverlap(x.centerM,x.axes,x.halfExtentsM,y.centerM,y.axes,y.halfExtentsM))return false;
    }
    std::sort(next.begin(),next.end(),[](const auto& a,const auto& b){
        if(a.position!=b.position)return a.position<b.position;
        if(a.size!=b.size)return a.size<b.size;
        return a.rotation<b.rotation;
    });
    out.swap(next);
    return true;
}
} // namespace legacy_phys

// ================================================================ MACRO parity
static aiverse::render::float3 f3(double x,double y,double z){return {float(x),float(y),float(z)};}
// Sequenced draws (function argument order is unspecified across compilers).
static aiverse::render::float3 rand3(Rng& r,double a,double b){const double x=r.range(a,b),y=r.range(a,b),z=r.range(a,b);return f3(x,y,z);}
static std::array<std::array<double,3>,3> randomAxes(Rng& r){
    double q[4];double n=0;
    do{n=0;for(double& x:q){x=r.range(-1,1);n+=x*x;}}while(n<1e-3||n>1);
    n=std::sqrt(n);for(double& x:q)x/=n;
    const double x=q[0],y=q[1],z=q[2],w=q[3];
    // columns of the rotation matrix = local axes in world
    return {{{1-2*(y*y+z*z),2*(x*y+w*z),2*(x*z-w*y)},
             {2*(x*y-w*z),1-2*(x*x+z*z),2*(y*z+w*x)},
             {2*(x*z+w*y),2*(y*z-w*x),1-2*(x*x+y*y)}}};
}
static void macroParity(){
    using namespace aiverse::render;
    using namespace aiverse::render::macro;
    Rng r(44);
    int planned=0,limited=0,regions=0;
    for(int it=0;it<1500;++it){
        Patch p;
        p.surfaceId=1+r.below(1000);
        p.firstCellU=int64_t(r.below(100000))-50000;p.firstCellV=int64_t(r.below(100000))-50000;
        p.sideCells=1u<<r.below(11);
        p.profile.seed=r.next();
        p.profile.cellMetres=float(r.range(.0002,.004));
        p.profile.minDiameter=p.profile.cellMetres*.3f;p.profile.maxDiameter=p.profile.cellMetres*.9f;
        p.profile.maxHeight=p.profile.cellMetres*.4f;
        p.profile.layoutVersion=uint8_t(1+r.below(10));
        const auto ax=randomAxes(r);
        p.axisU=f3(ax[0][0],ax[0][1],ax[0][2]);p.axisV=f3(ax[1][0],ax[1][1],ax[1][2]);
        p.origin=rand3(r,-2,2);
        p.maxSurfaceDisplacementMetres=float(r.range(0,.01));
        ViewConfig v;
        const float side=p.profile.cellMetres*float(p.sideCells);
        const float3 centre=p.origin+p.axisU*(side*.5f)+p.axisV*(side*.5f);
        const float3 offset=rand3(r,-1,1);
        v.cameraPosition=centre+offset*float(r.range(.05,3)*side+.01);
        const float3 target=centre+rand3(r,-1,1)*(side*.5f);
        v.cameraForward=normalize(target-v.cameraPosition);
        v.cameraForward=normalize(v.cameraForward);
        const bool zeroOne=r.below(2);
        v.clipDepthZeroToOne=zeroOne;
        const float fovY=float(r.range(.4,1.4)),aspect=float(r.range(.6,2));
        v.worldToClip=mat4::perspective(fovY,aspect,.01f,100.f,zeroOne)*
            mat4::lookAt(v.cameraPosition,v.cameraPosition+v.cameraForward,std::abs(v.cameraForward.y)>.9f?f3(1,0,0):f3(0,1,0));
        v.pixelScale=float(r.range(100,4000));
        v.orthographic=r.below(8)==0;v.frustumCull=r.below(6)!=0;
        v.maxVisitedNodes=r.below(3)?1+r.below(400):4096;
        v.maxRegions=r.below(3)?1+r.below(300):1024;
        v.maxExplicitGrains=r.below(3)?r.below(20000):65536;
        v.maxDetail=DetailLevel(r.below(4));
        ViewPlan a,b;std::string ea,eb;
        const bool oa=legacy_macro::legacyPlanView(p,v,a,&ea),ob=planView(p,v,b,&eb);
        CHECK(oa==ob);CHECK(ea==eb);
        if(!oa)continue;
        ++planned;limited+=a.budgetLimited;regions+=int(a.regions.size());
        CHECK(a.regions.size()==b.regions.size());
        for(size_t i=0;i<std::min(a.regions.size(),b.regions.size());++i){
            const auto& x=a.regions[i];const auto& y=b.regions[i];
            CHECK(x.u==y.u&&x.v==y.v&&x.side==y.side&&x.representation==y.representation);
        }
        CHECK(a.virtualGrains==b.virtualGrains&&a.explicitGrains==b.explicitGrains&&
              a.aggregateGrains==b.aggregateGrains&&a.culledGrains==b.culledGrains&&
              a.visitedNodes==b.visitedNodes&&a.budgetLimited==b.budgetLimited);
    }
    CHECK(planned>500&&limited>20);
    std::printf("macro planView parity: %d plans, %d budget-limited, %d regions\n",planned,limited,regions);
}

// ============================================================ planet CDLOD walk
// The planet walk (engine/view/game/GamePlanetRender.cpp) needs a GPU device;
// this reproduces its tree build and traversal verbatim with the GPU-free
// predicates (horizon, frustum, distance, build budget) mocked per chunk.
namespace planet {
constexpr int kGrid=16;
struct Chunk {
    int face=0,x0=0,y0=0,size=0,level=0,child=-1;
    bool built=false,caveDescendant=false,caveCut=false,hidden=false,outside=false;
    float d=0;
};
struct Item{int chunk;float s,e;};
struct World {
    std::vector<Chunk> chunks;int levels=1;float lodRange=48;
    void buildTree(int idx){
        {const Chunk& c=chunks[size_t(idx)];if(c.level==0||c.size<=kGrid)return;}
        const int first=int(chunks.size());const Chunk parent=chunks[size_t(idx)];const int half=parent.size/2;
        for(int k=0;k<4;++k){Chunk ch;ch.face=parent.face;ch.size=half;ch.level=parent.level-1;
            ch.x0=parent.x0+(k&1)*half;ch.y0=parent.y0+(k>>1)*half;chunks.push_back(ch);}
        chunks[size_t(idx)].child=first;
        for(int k=0;k<4;++k)buildTree(first+k);
    }
};
struct Out{std::vector<Item> items;std::vector<int> builds;int drawn=0,horizon=0,frustum=0;};
static Out legacyWalk(World b,int buildBudget){
    Out o;
    auto buildChunk=[&](Chunk& c){c.built=true;o.builds.push_back(int(&c-b.chunks.data()));};
        std::vector<std::pair<int, int>> stack;   // chunk, parent-drawn flag
        for (int f = 0; f < 6; ++f) stack.push_back({f, 0});
        while (!stack.empty()) {
            const int ci = stack.back().first;
            stack.pop_back();
            Chunk& c = b.chunks[size_t(ci)];
            if(c.hidden) {
                ++o.horizon;continue;
            }
            if (c.outside) { ++o.frustum; continue; }
            const float d = c.d;
            const float range = b.lodRange * float(1 << c.level);
            const bool split = c.child >= 0 && (c.caveDescendant||d < range);
            if (split) {
                bool ready = true;
                for (int k = 0; k < 4; ++k) if (!b.chunks[size_t(c.child + k)].built) ready = false;
                if (!ready && buildBudget > 0) {
                    for (int k = 0; k < 4; ++k) { Chunk& ch = b.chunks[size_t(c.child + k)]; if (!ch.built) { buildChunk(ch); --buildBudget; } }
                    ready = true;
                }
                if (ready||c.caveDescendant) { for (int k = 0; k < 4; ++k) stack.push_back({c.child + k, 0}); continue; }
            }
            if (!c.built) buildChunk(c);
            const float end = range * 2.0f, start = end * 0.75f;
            o.items.push_back({ci, !c.caveCut&&c.level + 1 < b.levels ? start : 1e9f, !c.caveCut&&c.level + 1 < b.levels ? end : 2e9f});
            ++o.drawn;
        }
    return o;
}
static Out spatiumWalk(World b,int buildBudget){
    Out o;
    auto buildChunk=[&](Chunk& c){c.built=true;o.builds.push_back(int(&c-b.chunks.data()));};
        static constexpr std::array<int,6> faceRoots{0,1,2,3,4,5};
        ::aiverse::spatial::refineQuadtreeDepthFirst<int>(faceRoots,
            [&](const int& ci,std::size_t,std::array<int,4>& children) {
            using ::aiverse::spatial::QuadRefine;
            Chunk& c = b.chunks[size_t(ci)];
            if(c.hidden) {
                ++o.horizon;return QuadRefine::Cull;
            }
            if (c.outside) { ++o.frustum; return QuadRefine::Cull; }
            const float d = c.d;
            const float range = b.lodRange * float(1 << c.level);
            const bool split = c.child >= 0 && (c.caveDescendant||d < range);
            if (split) {
                bool ready = true;
                for (int k = 0; k < 4; ++k) if (!b.chunks[size_t(c.child + k)].built) ready = false;
                if (!ready && buildBudget > 0) {
                    for (int k = 0; k < 4; ++k) { Chunk& ch = b.chunks[size_t(c.child + k)]; if (!ch.built) { buildChunk(ch); --buildBudget; } }
                    ready = true;
                }
                if (ready||c.caveDescendant) { for (int k = 0; k < 4; ++k) children[size_t(k)] = c.child + k; return QuadRefine::Split; }
            }
            if (!c.built) buildChunk(c);
            const float end = range * 2.0f, start = end * 0.75f;
            o.items.push_back({ci, !c.caveCut&&c.level + 1 < b.levels ? start : 1e9f, !c.caveCut&&c.level + 1 < b.levels ? end : 2e9f});
            ++o.drawn;
            return QuadRefine::Select;
        });
    return o;
}
} // namespace planet
static void planetParity(){
    Rng r(4401);
    size_t items=0;
    for(int it=0;it<400;++it){
        planet::World w;
        const int N=planet::kGrid<<r.below(5);
        w.levels=1;while((planet::kGrid<<(w.levels-1))<N)++w.levels;
        for(int f=0;f<6;++f){planet::Chunk c;c.face=f;c.size=N;c.level=w.levels-1;w.chunks.push_back(c);}
        for(int f=0;f<6;++f)w.buildTree(f);
        w.lodRange=float(r.range(8,96));
        for(auto& c:w.chunks){
            c.built=r.below(3)==0;c.hidden=r.below(9)==0;c.outside=r.below(9)==0;
            c.caveDescendant=r.below(25)==0;c.caveCut=r.below(20)==0;
            c.d=float(r.range(0,w.lodRange*float(2<<c.level)));
        }
        const int budget=int(r.below(40));
        const auto a=planet::legacyWalk(w,budget),b=planet::spatiumWalk(w,budget);
        CHECK(a.items.size()==b.items.size());
        for(size_t i=0;i<std::min(a.items.size(),b.items.size());++i)
            CHECK(a.items[i].chunk==b.items[i].chunk&&same(a.items[i].s,b.items[i].s)&&same(a.items[i].e,b.items[i].e));
        CHECK(a.builds==b.builds);CHECK(a.drawn==b.drawn&&a.horizon==b.horizon&&a.frustum==b.frustum);
        items+=a.items.size();
    }
    std::printf("planet CDLOD walk parity: 400 trees, %zu drawn chunks\n",items);
}

// ======================================================= QuadtreeLod oracle
struct QBounds{double cx,cy,size;};
struct QOps {
    sp::QuadLodConfig cfg;double camX=0,camY=0,camH=1,scale=1,visX=0,visY=0,visR=1;uint64_t seed=0;
    QBounds bounds(sp::QuadNodeId n) const {
        const double s=1.0/double(1u<<n.level);
        return {(n.x+.5)*s,(n.y+.5)*s,s};
    }
    float error(sp::QuadNodeId,const QBounds& b) const {
        const double dx=b.cx-camX,dy=b.cy-camY;
        const double dist=std::max(std::sqrt(dx*dx+dy*dy+camH*camH)-b.size*.7071,1e-3);
        return float(scale*b.size/dist);
    }
    bool visible(sp::QuadNodeId,const QBounds& b) const {
        const double dx=std::max(std::abs(b.cx-visX)-b.size*.5,0.0),dy=std::max(std::abs(b.cy-visY)-b.size*.5,0.0);
        return dx*dx+dy*dy<=visR*visR;
    }
};
using Key=std::tuple<uint32_t,uint32_t,uint32_t>;
static Key key(sp::QuadNodeId n){return {n.level,n.x,n.y};}
// Least fixpoint: split a leaf when (visible && error>threshold && level<max)
// or when a finest-cell neighbour is more than one level finer.
static std::set<Key> oracleTree(const QOps& ops){
    const auto& c=ops.cfg;
    std::set<Key> leaves;
    for(uint32_t y=0;y<c.rootsY;++y)for(uint32_t x=0;x<c.rootsX;++x)leaves.insert({0,x,y});
    const uint32_t W=c.rootsX<<c.maxLevel,H=c.rootsY<<c.maxLevel;
    for(;;){
        std::vector<int> level(size_t(W)*H,-1);
        for(const auto& [l,x,y]:leaves){
            const uint32_t s=1u<<(c.maxLevel-l);
            for(uint32_t j=y*s;j<(y+1)*s;++j)for(uint32_t i=x*s;i<(x+1)*s;++i)level[size_t(j)*W+i]=int(l);
        }
        std::set<Key> split;
        for(const auto& [l,x,y]:leaves){
            const sp::QuadNodeId n{l,x,y};const auto b=ops.bounds(n);
            if(l<c.maxLevel&&ops.visible(n,b)&&ops.error(n,b)>c.threshold)split.insert({l,x,y});
        }
        if(c.restricted)for(uint32_t j=0;j<H;++j)for(uint32_t i=0;i<W;++i){
            const int a=level[size_t(j)*W+i];
            const auto check=[&](uint32_t i2,uint32_t j2){
                const int b=level[size_t(j2)*W+i2];
                if(b>a+1){const uint32_t sh=c.maxLevel-uint32_t(a);split.insert({uint32_t(a),i>>sh,j>>sh});}
            };
            if(i+1<W)check(i+1,j);
            if(i>0)check(i-1,j);
            if(j+1<H)check(i,j+1);
            if(j>0)check(i,j-1);
        }
        if(split.empty())return leaves;
        for(const auto& k:split){
            leaves.erase(k);
            const auto [l,x,y]=k;
            for(unsigned q=0;q<4;++q){const auto ch=sp::quadChild({l,x,y},q);leaves.insert(key(ch));}
        }
    }
}
static void quadLod(){
    Rng r(4402);
    int unlimited=0,limitedRuns=0,forced=0;size_t total=0;
    for(int it=0;it<300;++it){
        QOps ops;
        auto& c=ops.cfg;
        c.rootsX=1+r.below(3);c.rootsY=1+r.below(2);c.maxLevel=r.below(6);
        c.threshold=float(r.range(.2,2));c.restricted=r.below(5)!=0;c.morphWidth=r.below(2)?float(r.range(.1,1)):0.f;
        ops.camX=r.range(-.5,double(c.rootsX)+.5);ops.camY=r.range(-.5,double(c.rootsY)+.5);ops.camH=r.range(.01,.5);
        ops.scale=r.range(.5,20);ops.visX=r.range(0,c.rootsX);ops.visY=r.range(0,c.rootsY);ops.visR=r.range(.1,2.5);
        c.maxLeaves=1u<<20;c.maxVisits=1u<<22;
        sp::QuadLodResult res;
        CHECK(sp::selectQuadtreeLod(c,ops,res));
        const auto oracle=oracleTree(ops);
        std::set<Key> got;
        for(const auto& l:res.leaves){got.insert(key(l.node));const auto b=ops.bounds(l.node);CHECK(ops.visible(l.node,b));}
        for(const auto& l:res.culled){got.insert(key(l.node));const auto b=ops.bounds(l.node);CHECK(!ops.visible(l.node,b));}
        CHECK(got.size()==res.leaves.size()+res.culled.size());
        CHECK(got==oracle);
        CHECK(!res.budgetLimited&&!res.visitLimited);
        ++unlimited;forced+=int(res.forcedSplits);total+=res.leaves.size();
        // sorted (root, Morton); morph from the parent error
        for(size_t i=1;i<res.leaves.size();++i){
            const auto& a=res.leaves[i-1];const auto& b=res.leaves[i];
            CHECK(std::make_pair(a.root,sp::quadLeafMortonKey(c,a.node))<std::make_pair(b.root,sp::quadLeafMortonKey(c,b.node)));
        }
        for(const auto& l:res.leaves){
            CHECK(l.root==(l.node.x>>l.node.level)+(l.node.y>>l.node.level)*c.rootsX);
            CHECK(same(l.error,ops.error(l.node,ops.bounds(l.node))));
            CHECK(l.morph>=0.f&&l.morph<=1.f);
            if(l.node.level==0||c.morphWidth==0)CHECK(l.morph==0.f);
            else{
                const auto p=sp::quadParent(l.node);const float pe=ops.error(p,ops.bounds(p));
                const float t=(c.threshold*(1.f+c.morphWidth)-pe)/(c.threshold*c.morphWidth);
                CHECK(same(l.morph,!(pe>c.threshold)?1.f:std::clamp(t,0.f,1.f)));
            }
        }
        // Budget-limited: bounded, complete cover, balanced, coarsening of the
        // unlimited tree, deterministic.
        const uint32_t all=uint32_t(oracle.size()),roots=c.rootsX*c.rootsY;
        if(all<=roots)continue; // nothing to split
        for(uint32_t budget:{all/3,all/2,all-1}){
            QOps lim=ops;lim.cfg.maxLeaves=std::max(budget,roots);
            sp::QuadLodResult a,b;
            CHECK(sp::selectQuadtreeLod(lim.cfg,lim,a));CHECK(sp::selectQuadtreeLod(lim.cfg,lim,b));
            ++limitedRuns;
            CHECK(a.leaves.size()+a.culled.size()<=lim.cfg.maxLeaves);
            CHECK(a.budgetLimited);
            CHECK(a.leaves.size()==b.leaves.size()&&a.culled.size()==b.culled.size());
            for(size_t i=0;i<std::min(a.leaves.size(),b.leaves.size());++i)
                CHECK(a.leaves[i].node==b.leaves[i].node&&same(a.leaves[i].morph,b.leaves[i].morph));
            const uint32_t W=c.rootsX<<c.maxLevel,H=c.rootsY<<c.maxLevel;
            std::vector<int> level(size_t(W)*H,-1),full(size_t(W)*H,-1);
            bool overlap=false;
            const auto paint=[&](std::vector<int>& g,uint32_t l,uint32_t x,uint32_t y){
                const uint32_t s=1u<<(c.maxLevel-l);
                for(uint32_t j=y*s;j<(y+1)*s;++j)for(uint32_t i=x*s;i<(x+1)*s;++i){
                    int& v=g[size_t(j)*W+i];if(v>=0)overlap=true;v=int(l);
                }
            };
            for(const auto& v:{&a.leaves,&a.culled})for(const auto& l:*v)paint(level,l.node.level,l.node.x,l.node.y);
            CHECK(!overlap);
            for(const auto& [l,x,y]:oracle)paint(full,l,x,y);
            for(size_t i=0;i<level.size();++i){CHECK(level[i]>=0);CHECK(level[i]<=full[i]);}
            if(c.restricted)for(uint32_t j=0;j<H;++j)for(uint32_t i=0;i+1<W;++i)
                CHECK(std::abs(level[size_t(j)*W+i]-level[size_t(j)*W+i+1])<=1);
            if(c.restricted)for(uint32_t j=0;j+1<H;++j)for(uint32_t i=0;i<W;++i)
                CHECK(std::abs(level[size_t(j)*W+i]-level[size_t(j+1)*W+i])<=1);
        }
    }
    // visit budget and invalid configurations
    {
        QOps ops;ops.cfg.maxLevel=6;ops.scale=50;ops.camH=.01;ops.visR=10;ops.cfg.maxVisits=33;
        sp::QuadLodResult res;CHECK(sp::selectQuadtreeLod(ops.cfg,ops,res));
        CHECK(res.visitLimited&&res.visits<=33);
        sp::QuadLodConfig bad;bad.maxLevel=25;CHECK(!sp::selectQuadtreeLod(bad,ops,res));
        bad=sp::QuadLodConfig{};bad.threshold=0;CHECK(!sp::selectQuadtreeLod(bad,ops,res));
        bad=sp::QuadLodConfig{};bad.rootsX=0;CHECK(!sp::selectQuadtreeLod(bad,ops,res));
    }
    // depth-first core: visit order on an implicit tree vs explicit recursion
    {
        std::vector<sp::QuadNodeId> got,want;
        const sp::QuadNodeId root{0,0,0};
        const auto stats=sp::refineQuadtreeDepthFirst<sp::QuadNodeId>(std::span<const sp::QuadNodeId>(&root,1),
            [&](const sp::QuadNodeId& n,std::size_t,std::array<sp::QuadNodeId,4>& ch){
                got.push_back(n);
                if(n.level<3&&((n.x+n.y)%3)!=1){for(unsigned k=0;k<4;++k)ch[k]=sp::quadChild(n,k);return sp::QuadRefine::Split;}
                return sp::QuadRefine::Select;});
        const auto rec=[&](auto&& self,sp::QuadNodeId n)->void{
            want.push_back(n);
            if(n.level<3&&((n.x+n.y)%3)!=1)for(unsigned k=4;k-->0;)self(self,sp::quadChild(n,k));
        };
        rec(rec,root);
        CHECK(got==want);CHECK(stats.visited==want.size()&&stats.split+stats.selected==stats.visited);
    }
    std::printf("quadtree LOD: %d unlimited runs match the restricted fixpoint oracle (%zu visible leaves, %d forced splits), %d budget-limited runs bounded/balanced/coarsened\n",
                unlimited,total,forced,limitedRuns);
}

// ================================================================ OBB oracles
using V3=std::array<double,3>;
static sp::OrientedBox<double> randomBox(Rng& r,double spread){
    sp::OrientedBox<double> b;
    b.axes=randomAxes(r);
    for(int i=0;i<3;++i){b.center[i]=r.range(-spread,spread);b.halfExtents[i]=r.range(.05,2);}
    return b;
}
static V3 corner(const sp::OrientedBox<double>& b,int k,double grow=0){
    V3 p=b.center;
    for(int i=0;i<3;++i){const double s=((k>>i)&1)?1:-1;for(int j=0;j<3;++j)p[j]+=b.axes[i][j]*s*(b.halfExtents[i]+grow);}
    return p;
}
static V3 local(const sp::OrientedBox<double>& b,const V3& p){
    V3 q{};for(int i=0;i<3;++i){double s=0;for(int j=0;j<3;++j)s+=(p[j]-b.center[j])*b.axes[i][j];q[i]=s;}return q;
}
static bool insideGrow(const sp::OrientedBox<double>& b,const V3& p,double grow){
    const V3 l=local(b,p);for(int i=0;i<3;++i)if(std::abs(l[i])>b.halfExtents[i]+grow)return false;return true;
}
// Independent parametric segment clip against a grown box.
static bool segmentHits(const sp::OrientedBox<double>& b,const V3& p0,const V3& p1,double grow){
    const V3 a=local(b,p0),e=local(b,p1);double lo=0,hi=1;
    for(int i=0;i<3;++i){
        const double h=b.halfExtents[i]+grow,d=e[i]-a[i];
        if(d==0){if(a[i]<-h||a[i]>h)return false;continue;}
        double t0=(-h-a[i])/d,t1=(h-a[i])/d;if(t0>t1)std::swap(t0,t1);
        lo=std::max(lo,t0);hi=std::min(hi,t1);if(lo>hi)return false;
    }
    return true;
}
static bool oracleOverlap(const sp::OrientedBox<double>& a,const sp::OrientedBox<double>& b,double grow){
    for(int k=0;k<8;++k){if(insideGrow(b,corner(a,k,grow),grow))return true;if(insideGrow(a,corner(b,k,grow),grow))return true;}
    for(int pass=0;pass<2;++pass){
        const auto& x=pass?b:a;const auto& y=pass?a:b;
        for(int k=0;k<8;++k)for(int i=0;i<3;++i)if(!((k>>i)&1))
            if(segmentHits(y,corner(x,k,grow),corner(x,k|(1<<i),grow),grow))return true;
    }
    return false;
}
static void obbOracles(){
    Rng r(4403);
    int overlaps=0,ambiguous=0,rays=0,rejected=0;
    for(int it=0;it<20000;++it){
        const auto a=randomBox(r,2.5),b=randomBox(r,2.5);
        const bool got=sp::obbOverlap(a,b);
        const bool loose=oracleOverlap(a,b,1e-7),tight=oracleOverlap(a,b,-1e-7);
        if(loose!=tight){++ambiguous;continue;}
        CHECK(got==loose);overlaps+=got;
        // OBB-AABB
        V3 lo,hi;for(int i=0;i<3;++i){lo[i]=r.range(-3,2);hi[i]=lo[i]+r.range(.1,2);}
        const auto box=sp::obbFromAabb(lo,hi);
        const bool ab=sp::obbAabbOverlap(a,lo,hi);
        const bool al=oracleOverlap(a,box,1e-7),at=oracleOverlap(a,box,-1e-7);
        if(al==at)CHECK(ab==al);
        // interiors overlap (physics rule) never exceeds the closed test
        if(sp::obbInteriorsOverlap(a,b,1e-9,1e-12))CHECK(got);
        // world AABB contains corners and is tight
        sp::obbWorldAabb(a,lo,hi);
        V3 cl{1e30,1e30,1e30},ch{-1e30,-1e30,-1e30};
        for(int k=0;k<8;++k){const V3 p=corner(a,k);for(int i=0;i<3;++i){cl[i]=std::min(cl[i],p[i]);ch[i]=std::max(ch[i],p[i]);}}
        for(int i=0;i<3;++i){CHECK(std::abs(cl[i]-lo[i])<1e-12);CHECK(std::abs(ch[i]-hi[i])<1e-12);}
        // point queries
        const V3 p{r.range(-4,4),r.range(-4,4),r.range(-4,4)};
        const double sd=sp::obbSignedDistance(a,p);
        const V3 cp=sp::obbClosestPoint(a,p);
        CHECK(insideGrow(a,cp,1e-9));
        const double cd=std::sqrt((cp[0]-p[0])*(cp[0]-p[0])+(cp[1]-p[1])*(cp[1]-p[1])+(cp[2]-p[2])*(cp[2]-p[2]));
        const V3 l=local(a,p);
        if(insideGrow(a,p,0)){
            double face=1e30;for(int i=0;i<3;++i)face=std::min(face,a.halfExtents[i]-std::abs(l[i]));
            CHECK(std::abs(sd+face)<1e-9);CHECK(sp::obbContains(a,p));CHECK(sp::obbDistance(a,p)==0);
        }else{
            CHECK(std::abs(sd-cd)<1e-9);CHECK(sd>0);
            for(int k=0;k<8;++k){const V3 q=corner(a,k);CHECK(cd<=std::sqrt((q[0]-p[0])*(q[0]-p[0])+(q[1]-p[1])*(q[1]-p[1])+(q[2]-p[2])*(q[2]-p[2]))+1e-9);}
        }
        // ray: sampled points agree with the returned range
        V3 o{r.range(-4,4),r.range(-4,4),r.range(-4,4)},d{r.range(-1,1),r.range(-1,1),r.range(-1,1)};
        if(it%7==0)d=a.axes[r.below(3)];
        const double tMin=r.below(3)?0:r.range(-2,1),tMax=r.range(1,10);
        sp::ObbRayHit<double> hit;
        const bool hr=sp::obbRay(a,o,d,tMin,tMax,hit);
        rays+=hr;
        for(int s=0;s<=200;++s){
            const double t=tMin+(tMax-tMin)*s/200;
            const V3 q{o[0]+d[0]*t,o[1]+d[1]*t,o[2]+d[2]*t};
            if(insideGrow(a,q,-1e-7))CHECK(hr&&t>=hit.t0-1e-9&&t<=hit.t1+1e-9);
            if(hr&&t>hit.t0+1e-6&&t<hit.t1-1e-6)CHECK(insideGrow(a,q,1e-7));
        }
        if(hr){
            CHECK(hit.t0>=tMin&&hit.t1<=tMax&&hit.t0<=hit.t1);
            const V3 q{o[0]+d[0]*hit.t0,o[1]+d[1]*hit.t0,o[2]+d[2]*hit.t0};CHECK(insideGrow(a,q,1e-7));
        }
        // frustum: plane-only test equals "all corners behind one plane"
        using namespace aiverse::render;
        const float3 eye=rand3(r,-5,5);
        const float fovY=float(r.range(.5,1.5)),aspect=float(r.range(.7,2));
        const float3 look=rand3(r,-1,1);
        const mat4 vp=mat4::perspective(fovY,aspect,.1f,30.f,false)*mat4::lookAt(eye,look,f3(0,1,0));
        std::array<std::array<double,4>,6> planes{};
        for(int i=0;i<6;++i){const int row=i/2;const double s=(i&1)?-1:1;
            for(int k=0;k<4;++k)planes[size_t(i)][size_t(k)]=double(vp.at(3,k))+s*double(vp.at(row,k));}
        const bool out=sp::obbFrustumOutside(planes,a);
        rejected+=out;
        const auto behind=[&](double g){
            for(const auto& pl:planes){bool all=true;
                for(int k=0;k<8;++k){const V3 q=corner(a,k,g);if(pl[0]*q[0]+pl[1]*q[1]+pl[2]*q[2]+pl[3]>=0){all=false;break;}}
                if(all)return true;}
            return false;};
        const bool bl=behind(1e-7),bt=behind(-1e-7);
        if(bl==bt)CHECK(out==bl);
    }
    CHECK(overlaps>2000&&rays>1000&&rejected>500&&ambiguous<20);
    std::printf("obb oracles: 20000 pairs (%d overlapping, %d skipped as within 1e-7 of touching), %d ray hits, %d frustum rejections\n",
                overlaps,ambiguous,rays,rejected);
}
template<class T>
static void obbFit(){
    Rng r(4404+sizeof(T));
    double worst=0;
    for(int it=0;it<300;++it){
        const auto truth=randomBox(r,50);
        std::vector<sp::ObbVec<T>> pts;
        const int n=1+int(r.below(400));
        const bool shaped=it%3!=0;
        sp::OrientedBox<double> tb=truth;if(shaped){tb.halfExtents={4,2,.5};}
        for(int i=0;i<n;++i){
            V3 p=tb.center;
            for(int a=0;a<3;++a){const double s=r.range(-1,1)*tb.halfExtents[a];for(int j=0;j<3;++j)p[j]+=tb.axes[a][j]*s;}
            if(it%10==0)p={double(r.below(4)),0,0};  // degenerate: collinear duplicates
            pts.push_back({T(p[0]),T(p[1]),T(p[2])});
        }
        sp::OrientedBox<T> box,again;
        CHECK(sp::fitOrientedBox<T>(pts,box));CHECK(sp::fitOrientedBox<T>(pts,again));
        CHECK(std::memcmp(&box,&again,sizeof box)==0);
        CHECK(sp::obbAxesOrthonormal<T>(box.axes,T(sizeof(T)==4?1e-5:1e-12)));
        for(const auto& p:pts)CHECK(sp::obbContains(box,p));
        double lo[3]={1e30,1e30,1e30},hi[3]={-1e30,-1e30,-1e30};
        for(const auto& p:pts)for(int i=0;i<3;++i){lo[i]=std::min(lo[i],double(p[i]));hi[i]=std::max(hi[i],double(p[i]));}
        const double vol=8.0*double(box.halfExtents[0])*double(box.halfExtents[1])*double(box.halfExtents[2]);
        const double aabb=(hi[0]-lo[0])*(hi[1]-lo[1])*(hi[2]-lo[2]);
        const double pad=sizeof(T)==4?1e-3:1e-9;
        CHECK(vol<=aabb*(1+pad)+pad*1e-3);
        if(shaped&&n>=200&&it%10!=0){const double ratio=vol/(8*4*2*.5);worst=std::max(worst,ratio);CHECK(ratio<=1.1);}
    }
    std::vector<sp::ObbVec<T>> none;sp::OrientedBox<T> b;CHECK(!sp::fitOrientedBox<T>(none,b));
    std::vector<sp::ObbVec<T>> bad{{T(0),std::numeric_limits<T>::quiet_NaN(),T(0)}};CHECK(!sp::fitOrientedBox<T>(bad,b));
    std::printf("obb fit (%s): 300 clouds contained, <= AABB volume, worst shaped volume ratio %.4f\n",sizeof(T)==4?"float":"double",worst);
}

// ======================================================= physics + fog parity
static void physicsParity(){
    using namespace aiverse::physics;
    Rng r(4405);
    int accepted=0,pairs=0,overl=0;
    for(int it=0;it<3000;++it){
        std::vector<StaticBoxInput> boxes;
        const int n=1+int(r.below(6));
        for(int i=0;i<n;++i){
            StaticBoxInput b;
            const int kind=int(r.below(4));
            if(kind>0)b.axes=randomAxes(r);
            if(kind==3)b.axes[0][0]+=1e-9*r.range(-20,20); // near/over the frame tolerance
            for(int a=0;a<3;++a){b.centerM[a]=r.range(-6,6);b.halfExtentsM[a]=r.range(.004,1.5);}
            if(i>0&&r.below(3)==0){ // shared face with the previous box
                b.axes=boxes.back().axes;const int a=int(r.below(3));
                for(int j=0;j<3;++j)b.centerM[j]=boxes.back().centerM[j]+b.axes[a][j]*(boxes.back().halfExtentsM[a]+b.halfExtentsM[a])*(r.below(2)?1:1+1e-12);
                for(int k=0;k<3;++k)if(k!=a)b.halfExtentsM[k]=boxes.back().halfExtentsM[k];
            }
            boxes.push_back(b);
        }
        const std::array<double,3> t{r.range(-10,10),r.range(-10,10),r.range(-10,10)};
        std::vector<StaticBoxBody> x,y;
        const bool ox=legacy_phys::legacyPrepareStaticBoxes(t,boxes,x),oy=prepareStaticBoxes(t,boxes,y);
        CHECK(ox==oy);accepted+=ox;
        CHECK(x.size()==y.size());
        for(size_t i=0;i<std::min(x.size(),y.size());++i)CHECK(x[i].position==y[i].position&&x[i].size==y[i].size&&x[i].rotation==y[i].rotation);
        for(const auto& b:boxes){
            CHECK(legacy_phys::static_box_detail::validAxes(b.axes)==static_box_detail::validAxes(b.axes));
            const std::array<double,3> nrm{r.range(-1,1),r.range(-1,1),r.range(-1,1)};
            CHECK(same(legacy_phys::static_box_detail::projectedRadius(b.axes,b.halfExtentsM,nrm),
                       static_box_detail::projectedRadius(b.axes,b.halfExtentsM,nrm)));
        }
        for(size_t i=0;i<boxes.size();++i)for(size_t j=0;j<i;++j){
            const auto& p=boxes[i];const auto& q=boxes[j];
            const bool l=legacy_phys::static_box_detail::interiorsOverlap(p.centerM,p.axes,p.halfExtentsM,q.centerM,q.axes,q.halfExtentsM);
            CHECK(l==static_box_detail::interiorsOverlap(p.centerM,p.axes,p.halfExtentsM,q.centerM,q.axes,q.halfExtentsM));
            ++pairs;overl+=l;
        }
    }
    CHECK(accepted>200&&overl>50&&pairs-overl>50);
    std::printf("physics static-box parity: 3000 batches (%d accepted), %d SAT pairs (%d overlapping)\n",accepted,pairs,overl);
}
static void fogParity(){
    using namespace aiverse::render;
    Rng r(4406);
    int inside=0,n=0;
    for(int it=0;it<100000;++it){
        FogRegion g;
        g.shape=r.below(4)?FogShape::Obb:FogShape::Sphere;
        g.center=rand3(r,-100,100);
        g.radius=float(r.range(.5,40));
        g.halfExtents=rand3(r,.5,40);
        g.orientation={float(r.range(-1,1)),float(r.range(-1,1)),float(r.range(-1,1)),float(r.range(-1,1))};
        g.feather=r.below(5)?float(r.range(0,10)):0.f;
        const float3 p=g.center+rand3(r,-60,60);
        const float a=legacy_fog::legacyFogRegionWeight(g,p),b=fogRegionWeight(g,p);
        CHECK(same(a,b));inside+=a>0;++n;
    }
    CHECK(inside>1000);
    std::printf("local fog region weight parity: %d samples bit-identical (%d nonzero)\n",n,inside);
}

int main(){
    macroParity();
    planetParity();
    quadLod();
    obbOracles();
    obbFit<float>();
    obbFit<double>();
    physicsParity();
    fogParity();
    if(failures){std::fprintf(stderr,"%d failures\n",failures);return 1;}
    std::printf("spatium_lod_obb44: all checks passed\n");
    return 0;
}
