#include "Macro.h"
#include "engine/spatial/QuadtreeLod.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <utility>

namespace aiverse::render::macro {
namespace {

bool finite(float v) { return std::isfinite(v); }
bool finite(float3 v) { return finite(v.x) && finite(v.y) && finite(v.z); }
bool unit(float3 v) { return finite(v) && std::abs(dot(v,v)-1.f) < 1e-4f; }
bool safeCellOrigin(int64_t x, uint32_t side) {
    return x <= std::numeric_limits<int64_t>::max() - int64_t(side-1);
}
uint64_t mix(uint64_t z) {
    z += 0x9e3779b97f4a7c15ULL;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}
float random01(uint64_t key, uint64_t channel) {
    // Top 24 bits; exact binary float in [0,1).
    return float(mix(key ^ mix(channel)) >> 40) * (1.f / 16777216.f);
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
} // namespace

bool validatePatch(const Patch& p) {
    const auto& g = p.profile;
    return p.surfaceId != 0 && p.sideCells && p.sideCells <= maxSideCells &&
        !(p.sideCells & (p.sideCells-1)) &&
        safeCellOrigin(p.firstCellU,p.sideCells) && safeCellOrigin(p.firstCellV,p.sideCells) &&
        finite(p.origin) && std::abs(p.origin.x) <= 1e7f &&
        std::abs(p.origin.y) <= 1e7f && std::abs(p.origin.z) <= 1e7f &&
        unit(p.axisU) && unit(p.axisV) && std::abs(dot(p.axisU,p.axisV)) < 1e-4f &&
        finite(p.maxSurfaceDisplacementMetres) && p.maxSurfaceDisplacementMetres>=0 &&
        p.maxSurfaceDisplacementMetres<=10.f &&
        finite(g.cellMetres) && g.cellMetres >= 1e-6f &&
        double(g.cellMetres)*p.sideCells <= 1e6 &&
        finite(g.minDiameter) && finite(g.maxDiameter) &&
        g.minDiameter > 0 && g.minDiameter <= g.maxDiameter &&
        g.maxDiameter <= 2.f*g.cellMetres &&
        finite(g.maxHeight) && g.maxHeight >= 0 && g.maxHeight <= 2.f*g.cellMetres &&
        finite(g.minAspect) && g.minAspect > 0 && g.minAspect <= 1 &&
        validGrainLayoutShape(g)&&
        finite(g.microShadowStrength)&&g.microShadowStrength>=0.f&&g.microShadowStrength<=1.f;
}

bool sampleGrain(const Patch& p, uint32_t u, uint32_t v, Grain& out) {
    if (!validatePatch(p) || analyticOnlyLayout(p.profile.layoutVersion) || u>=p.sideCells || v>=p.sideCells) return false;
    Grain g{};
    g.cellU = p.firstCellU+u;
    g.cellV = p.firstCellV+v;
    g.hash = mix(mix(p.surfaceId)^mix(p.profile.seed^0x62bbULL)^
                 mix(uint64_t(g.cellU)^0x91a3ULL)^mix(uint64_t(g.cellV)^0xde3fULL));
    const auto& m = p.profile;
    g.localCentre = {
        float((double(u)+.1+.8*random01(g.hash,1))*m.cellMetres),
        random01(g.hash,2)*m.maxHeight,
        float((double(v)+.1+.8*random01(g.hash,3))*m.cellMetres)};
    g.diameter = m.minDiameter+(m.maxDiameter-m.minDiameter)*random01(g.hash,4);
    g.aspect = m.minAspect+(1.f-m.minAspect)*random01(g.hash,5);
    g.rotationRadians = random01(g.hash,6)*6.28318530718f;
    if(fibreLayout(m.layoutVersion)){
        // The separate explicit-point reference retains its historical
        // surfaceId/64-bit hash domain, but uses the same bounded morphology.
        g.aspect=m.minAspect+(grainAspectUpper(m)-m.minAspect)*random01(g.hash,5);
        const float r=.5f*g.diameter/m.cellMetres;
        const float ex=m.layoutVersion==5?r:r*g.aspect;
        const float ey=m.layoutVersion==5?r*g.aspect:r;
        g.localCentre.x=float((double(u)+ex+(1.f-2.f*ex)*random01(g.hash,1))*m.cellMetres);
        g.localCentre.z=float((double(v)+ey+(1.f-2.f*ey)*random01(g.hash,3))*m.cellMetres);
        g.rotationRadians=m.layoutVersion==5?0.f:1.57079632679f;
    }
    g.variation = random01(g.hash,7);
    out = g;
    return true;
}

bool planView(const Patch& p, const ViewConfig& v, ViewPlan& out, std::string* error) {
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
    const auto emit=[&](Node n, Representation mode) {
        const Region r{n.u,n.v,n.side,mode};
        plan.regions.push_back(r);
        if(mode==Representation::Aggregate) plan.aggregateGrains+=r.grainCount();
        else plan.explicitGrains+=r.grainCount();
    };
    // SPATIUM owns the depth-first walk (LIFO, children pushed in array
    // order); MACRO keeps its bounds, representation choice and budgets.
    const Node root{0,0,p.sideCells};
    spatial::refineQuadtreeDepthFirst<Node>(std::span<const Node>(&root,1),
        [&](const Node& n,std::size_t queued,std::array<Node,4>& children) {
        ++plan.visitedNodes;
        const uint64_t count=uint64_t(n.side)*n.side;
        const Bounds b=bounds(p,v,n);
        if (outside(v,b)) { plan.culledGrains+=count; return spatial::QuadRefine::Cull; }
        const auto nearMode=choose(v,pixels(v,grainMaximumTransverseMetres(p.profile),b.depth-b.radius));
        const auto farMode=choose(v,pixels(v,grainMaximumTransverseMetres(p.profile),b.depth+b.radius));
        if (nearMode==Representation::Aggregate) { emit(n,nearMode); return spatial::QuadRefine::Select; }
        const uint64_t remaining=v.maxExplicitGrains-plan.explicitGrains;
        const bool fits=count<=remaining;
        if(fits && (nearMode==farMode || n.side==1)) { emit(n,nearMode); return spatial::QuadRefine::Select; }
        // Every queued node needs at least one future visit and region slot.
        // Never subdivide if it would jeopardize coverage or bounded work.
        if (n.side>1 && remaining>0 &&
            uint64_t(plan.visitedNodes)+queued+4<=v.maxVisitedNodes &&
            uint64_t(plan.regions.size())+queued+4<=v.maxRegions) {
            const uint32_t h=n.side/2;
            children={{{n.u,n.v,h},{n.u+h,n.v,h},{n.u,n.v+h,h},{n.u+h,n.v+h,h}}};
            // Far-to-near push, so nearest is popped first. Stable tie-break.
            std::sort(children.begin(),children.end(),[&](Node a,Node c) {
                const double da=bounds(p,v,a).depth, dc=bounds(p,v,c).depth;
                if(da!=dc) return da>dc;
                if(a.v!=c.v) return a.v>c.v;
                return a.u>c.u;
            });
            return spatial::QuadRefine::Split;
        }
        // If a mixed-LOD node still fits the grain budget, the
        // conservative higher detail is safe; otherwise retain base.
        plan.budgetLimited=true;
        emit(n,fits?nearMode:Representation::Aggregate);
        return spatial::QuadRefine::Select;
    },pending);
    out=std::move(plan);
    if(error) error->clear();
    return true;
}
bool planScene(std::span<const ScenePatch> patches,const ViewConfig& view,
               ScenePlan& out,std::string* error) {
    const auto fail=[&](const char* why){if(error)*error=why;return false;};
    if(!validView(view)||patches.size()>maxScenePatches)
        return fail("invalid MACRO scene view or patch count");
    struct Root { uint32_t index; double nearDepth; };
    std::vector<Root> roots;
    roots.reserve(patches.size());
    ScenePlan next;
    next.patches.resize(patches.size());
    next.regions.reserve(std::min(view.maxRegions,1024u));
    for(uint32_t i=0;i<patches.size();++i){
        const auto& input=patches[i];
        if(!validatePatch(input.patch)||uint8_t(input.maxDetail)>uint8_t(DetailLevel::Macro3))
            return fail("invalid MACRO scene patch or detail cap");
        const auto& p=input.patch;
        const uint64_t count=uint64_t(p.sideCells)*p.sideCells;
        next.virtualGrains+=count;
        if(!input.ready||input.maxDetail==DetailLevel::Base||view.maxDetail==DetailLevel::Base){
            auto& dst=next.patches[i];
            dst.route=input.ready?PatchRoute::BaseDisabled:PatchRoute::BaseUnavailable;
            dst.aggregateGrains=count;
            next.aggregateGrains+=count;
            continue;
        }
        const auto sphere=bounds(p,view,{0,0,p.sideCells});
        roots.push_back({i,sphere.depth-sphere.radius});
    }
    std::sort(roots.begin(),roots.end(),[&](const Root& a,const Root& b){
        if(a.nearDepth!=b.nearDepth)return a.nearDepth<b.nearDepth;
        const auto& x=patches[a.index].patch;
        const auto& y=patches[b.index].patch;
        if(x.surfaceId!=y.surfaceId)return x.surfaceId<y.surfaceId;
        if(x.firstCellU!=y.firstCellU)return x.firstCellU<y.firstCellU;
        if(x.firstCellV!=y.firstCellV)return x.firstCellV<y.firstCellV;
        if(x.sideCells!=y.sideCells)return x.sideCells<y.sideCells;
        if(x.profile.seed!=y.profile.seed)return x.profile.seed<y.profile.seed;
        return a.index<b.index;
    });
    for(const Root& root:roots){
        const auto& input=patches[root.index];
        auto& dst=next.patches[root.index];
        const auto& p=input.patch;
        ViewConfig local=view;
        local.maxVisitedNodes-=next.visitedNodes;
        local.maxRegions-=uint32_t(next.regions.size());
        local.maxExplicitGrains-=next.explicitGrains;
        if(uint8_t(input.maxDetail)<uint8_t(local.maxDetail))local.maxDetail=input.maxDetail;
        if(!local.maxVisitedNodes||!local.maxRegions||!local.maxExplicitGrains){
            dst.route=PatchRoute::BaseBudget;
            dst.aggregateGrains=uint64_t(p.sideCells)*p.sideCells;
            next.aggregateGrains+=dst.aggregateGrains;
            next.budgetLimited=true;
            continue;
        }
        ViewPlan plan;
        if(!planView(p,local,plan,error))return false;
        dst.route=PatchRoute::Planned;
        dst.firstRegion=uint32_t(next.regions.size());
        dst.regionCount=uint32_t(plan.regions.size());
        dst.explicitGrains=plan.explicitGrains;
        dst.aggregateGrains=plan.aggregateGrains;
        dst.culledGrains=plan.culledGrains;
        dst.visitedNodes=plan.visitedNodes;
        next.explicitGrains+=plan.explicitGrains;
        next.aggregateGrains+=plan.aggregateGrains;
        next.culledGrains+=plan.culledGrains;
        next.visitedNodes+=plan.visitedNodes;
        next.budgetLimited|=plan.budgetLimited;
        next.regions.insert(next.regions.end(),plan.regions.begin(),plan.regions.end());
    }
    out=std::move(next);if(error)error->clear();return true;
}

} // namespace aiverse::render::macro
