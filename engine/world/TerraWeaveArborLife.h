// TerraWeave Arbor life: ONE tree topology for the whole life of a tree.
//
// The mature seeded skeleton (generateTree of the preset profile) is the
// reference topology. planArborLife gives every branch a birth time, a growth
// duration and a senescence schedule (when it starts to shed, how long it
// takes, how much of it remains); arborGrowthView evaluates them for one
// ArborLifeState into an ArborGrowthView: the visible fraction of every
// reference curve (a limb grows by extending its tip along its mature path and
// breaks by losing it again from the tip inward), its radii, every leaf
// cluster's position/scale, and per-branch bark / per-leaf colour tints.
// Every view of one plan has the same mesh layout (buildArborGrowthMesh), so
// hosts can blend vertex keys or evaluate the view per frame: growth and death
// are continuous, never a swap between differently branched trees.
//
// Presentation only (game-independent): live ForestScene/ForestEcology keep
// their own policies. Pure function of (preset profile, seed, state):
// deterministic, no clocks, no global state.
#pragma once
#include "engine/world/TerraWeaveArborMesh.h"
#include "engine/world/TerraWeaveTreePresets.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <vector>

namespace aiverse::terraweave {

struct ArborLifeState {
    uint32_t maturityPermille = 1000;   // growth clock: 0 seed, 1000 mature
    uint32_t sizePermille = 1000;       // whole-tree scale (plantAppearance)
    uint32_t leafCoveragePermille = 1000;
    uint32_t agingPermille = 0;         // leaf senescence colour, bark weathering
    uint32_t deadwoodPermille = 0;      // shedding / breakage / snag
    constexpr bool operator==(const ArborLifeState&) const = default;
};

// The state of the same ecology clock the stage recipes use
// (plantAppearance, treeCanopyAtGrowth, treeDeadwoodAtAge).
inline ArborLifeState arborLifeStateAt(const TreePreset& preset,const PlantEnvironment& environment,
                                       const CanopyPhenology& season={}) {
    const auto appearance=plantAppearance(environment);
    ArborLifeState s;
    s.maturityPermille=environment.matureTicks==0?1000u:
        uint32_t(std::min<uint64_t>(1000,environment.ageTicks*1000/environment.matureTicks));
    s.sizePermille=appearance.sizePermille;
    s.leafCoveragePermille=treeCanopyAtGrowth(preset,environment,season);
    s.agingPermille=appearance.agingPermille;
    s.deadwoodPermille=treeDeadwoodAtAge(environment);
    return s;
}

// Tint headroom: tints are stored as RGBA8 multipliers divided by these, and
// the host multiplies the bark/leaf material base colour by them once, so a
// green leaf texture can still turn yellow (red > 1) through vertex colour.
inline constexpr float kArborBarkTintHeadroom[3]={2.0f,2.0f,2.0f};
inline constexpr float kArborLeafTintHeadroom[3]={2.6f,1.15f,1.0f};

struct ArborBranchLife {
    float attach = 0;          // parameter on the parent's reference curve (0 for the trunk)
    float birth = 0, grow = 1; // growth clock (raw units, see ArborLifePlan::growthSpan)
    float shedStart = 1000, shedWindow = 100, finalKeep = 1; // deadwood clock (permille)
    uint32_t depth = 0;
};

struct ArborLifePlan {
    TreeSkeleton reference;
    std::vector<ArborBranchLife> branches;
    std::vector<float> leafFraction; // owner-curve parameter of each leaf on the mature tree
    std::vector<float> leafOrder;    // 0..1: leaves with high order colour and drop first
    float trunkLow = .2f;            // visible trunk fraction of a seedling
    float trunkSpan = .75f;          // raw growth time until the trunk reaches full height
    float growthSpan = 1;            // raw growth time of the whole crown (maturity 1000)
};

namespace arbor_life_detail {
inline float clamp01(float x){return std::clamp(x,0.f,1.f);}
inline float easeOut(float x){x=clamp01(x);return 1-(1-x)*(1-x);}
inline float smooth(float x){x=clamp01(x);return x*x*(3-2*x);}
inline float unit(uint64_t h){return float(h%100000u)*1e-5f;}
// Smallest x in [lo,hi] with f(x) >= target for a nondecreasing f (bisection,
// deterministic iteration count). Returns hi when never reached.
inline float firstReach(const std::function<float(float)>& f,float target,float lo,float hi) {
    if(f(lo)>=target)return lo;
    if(f(hi)<target)return hi;
    for(int i=0;i<40;++i){const float mid=.5f*(lo+hi);(f(mid)>=target?hi:lo)=mid;}
    return hi;
}
inline float projectOn(const TreeBranch& p,int32_t x,int32_t y,int32_t z) {
    const double dx=double(p.x1)-p.x0,dy=double(p.y1)-p.y0,dz=double(p.z1)-p.z0;
    const double ll=dx*dx+dy*dy+dz*dz;
    if(ll<=0)return 0;
    return float(std::clamp(((double(x)-p.x0)*dx+(double(y)-p.y0)*dy+(double(z)-p.z0)*dz)/ll,0.,1.));
}
inline uint32_t rgba(float r,float g,float b,const float headroom[3]) {
    const auto c=[](float v,float h){return uint32_t(std::clamp(v/h*255.f+.5f,0.f,255.f));};
    return c(r,headroom[0])|(c(g,headroom[1])<<8)|(c(b,headroom[2])<<16)|(255u<<24);
}
struct Rgb{float r,g,b;};
inline Rgb mix(Rgb a,Rgb b,float f){return {a.r+(b.r-a.r)*f,a.g+(b.g-a.g)*f,a.b+(b.b-a.b)*f};}
} // namespace arbor_life_detail

// Growth visible fraction of a branch at a raw growth time (no senescence).
inline float arborBranchGrowth(const ArborLifePlan& plan,size_t i,float rawTime) {
    using namespace arbor_life_detail;
    if(i==0)return plan.trunkLow+(1-plan.trunkLow)*easeOut(rawTime/plan.trunkSpan);
    const auto& b=plan.branches[i];
    return easeOut((rawTime-b.birth)/b.grow);
}
// Senescence keep fraction of a branch at a deadwood clock value.
inline float arborBranchKeep(const ArborBranchLife& b,float deadwood) {
    return 1-(1-b.finalKeep)*arbor_life_detail::smooth((deadwood-b.shedStart)/b.shedWindow);
}

inline ArborLifePlan planArborLife(TreeSkeleton reference) {
    using namespace arbor_life_detail;
    const size_t n=reference.branches.size();
    if(n==0||reference.branches[0].parent>=0)throw std::invalid_argument("TerraWeave Arbor life needs a trunk");
    ArborLifePlan plan;
    plan.branches.resize(n);
    float lowest=1;
    for(size_t i=1;i<n;++i) {
        const auto& b=reference.branches[i];
        if(b.parent<0||size_t(b.parent)>=i)throw std::invalid_argument("TerraWeave Arbor life requires preceding parents");
        auto& life=plan.branches[i];
        life.attach=projectOn(reference.branches[size_t(b.parent)],b.x0,b.y0,b.z0);
        life.depth=arborBranchDepth(reference,i);
        if(b.parent==0)lowest=std::min(lowest,life.attach);
    }
    // A seedling is the lowest part of the mature trunk with its first limbs
    // starting at the top; the leader then extends past every later limb.
    plan.trunkLow=std::clamp(lowest+.06f,.05f,.9f);
    plan.trunkSpan=.75f;
    float span=plan.trunkSpan;
    for(size_t i=1;i<n;++i) {
        auto& life=plan.branches[i];
        const size_t parent=size_t(reference.branches[i].parent);
        const uint64_t h=detail::mix64(reference.seed^uint64_t(i+1)*0x9e3779b97f4a7c15ULL^0x6c1fe0a5ULL);
        // Born once the parent's growing tip has passed the attachment point.
        const float need=std::min(1.f,life.attach+.03f);
        const float parentBirth=parent==0?0.f:plan.branches[parent].birth;
        life.birth=firstReach([&](float t){return arborBranchGrowth(plan,parent,t);},need,parentBirth,8.f)+
            unit(h)*.04f;
        // Limbs keep lengthening for most of the tree's youth (a sapling's
        // limbs are short), twigs mature faster.
        life.grow=life.depth<=1?.85f+unit(h>>20)*.10f:life.depth==2?.55f+unit(h>>20)*.08f:.35f+unit(h>>20)*.06f;
        span=std::max(span,life.birth+life.grow);
    }
    plan.growthSpan=span;
    // Senescence (deadwood clock 0..1000): fine twigs first, then secondary
    // shoots, scaffold limbs later (most keep a long snapped stub), the
    // trunk top last. A branch always finishes shedding before its parent's
    // break passes its attachment point, so nothing ever hangs in the air.
    auto& t=plan.branches[0];
    {
        const uint64_t h=detail::mix64(reference.seed^0x5eed0fdeadULL);
        t.shedStart=830+unit(h)*60;t.shedWindow=150;t.finalKeep=.70f+unit(h>>24)*.14f;
    }
    for(size_t i=1;i<n;++i) {
        auto& life=plan.branches[i];
        const uint64_t h=detail::mix64(reference.seed^uint64_t(i+1)*0xd1b54a32d192ed03ULL^0xdeadb00dULL);
        const float a=unit(h),c=unit(h>>17),d=unit(h>>34);
        if(life.depth>=3){life.shedStart=40+a*300;life.shedWindow=140;life.finalKeep=0;}
        else if(life.depth==2){life.shedStart=200+a*380;life.shedWindow=180;life.finalKeep=c<.55f?0.f:.15f+d*.25f;}
        else {
            // Scaffold limbs: shaded low limbs self-prune, most others snap
            // somewhere along their length and stay as strong stubs.
            const float height=life.attach;
            life.shedStart=470+a*330;life.shedWindow=230;
            const bool low=height<plan.trunkLow+.12f;
            life.finalKeep=low&&c<.5f?0.f:c<.28f?.12f+d*.18f:.45f+d*.40f;
        }
        life.shedStart=std::min(life.shedStart,1000-life.shedWindow);
        // Finish before the parent's break reaches this attachment.
        const auto& parent=plan.branches[size_t(reference.branches[i].parent)];
        if(parent.finalKeep<life.attach+.02f) {
            const float passes=firstReach([&](float dd){return 1-arborBranchKeep(parent,dd);},
                1-(life.attach+.02f),0,1000);
            if(life.shedStart+life.shedWindow>passes) {
                life.shedWindow=std::min(life.shedWindow,std::max(20.f,passes));
                life.shedStart=std::max(0.f,passes-life.shedWindow);
            }
            life.finalKeep=0; // nothing of it can remain beyond the break
        }
    }
    plan.leafFraction.resize(reference.leaves.size());
    plan.leafOrder.resize(reference.leaves.size());
    for(size_t l=0;l<reference.leaves.size();++l) {
        const auto& leaf=reference.leaves[l];
        plan.leafFraction[l]=leaf.parentBranch>=0&&size_t(leaf.parentBranch)<n?
            projectOn(reference.branches[size_t(leaf.parentBranch)],leaf.xCm,leaf.yCm,leaf.zCm):0.f;
        plan.leafOrder[l]=float(leaf.variation%1000u)*.001f;
    }
    plan.reference=std::move(reference);
    return plan;
}

inline ArborLifePlan planArborLife(const TreeProfile& matureProfile,uint64_t seed) {
    return planArborLife(generateTree(matureProfile,seed,TreeLOD::High));
}

inline ArborGrowthView arborGrowthView(const ArborLifePlan& plan,const ArborLifeState& state) {
    using namespace arbor_life_detail;
    if(state.maturityPermille>1000||state.sizePermille>2000||state.leafCoveragePermille>1000||
       state.agingPermille>1000||state.deadwoodPermille>1000)
        throw std::invalid_argument("TerraWeave Arbor life state");
    const auto& ref=plan.reference;
    const size_t n=ref.branches.size(),leaves=ref.leaves.size();
    ArborGrowthView v;
    v.reference=&plan.reference;
    v.visible.resize(n);v.startRadius.resize(n);v.endRadius.resize(n);v.tipTaper.resize(n);
    v.branchColor.resize(n);v.leafAt.resize(leaves);v.leafScale.resize(leaves);v.leafColor.resize(leaves);
    const float m=float(state.maturityPermille)*.001f,raw=m*plan.growthSpan;
    const float dead=float(state.deadwoodPermille),aging=float(state.agingPermille)*.001f;
    const float thick=.40f+.60f*m; // whole-tree girth beyond the size scale
    std::vector<float> grown(n),dying(n),keepEff(n);
    for(size_t i=0;i<n;++i) {
        const auto& b=ref.branches[i];const auto& life=plan.branches[i];
        float g=arborBranchGrowth(plan,i,raw);
        if(state.maturityPermille>=1000)g=1;  // exactly the mature tree
        float keep=arborBranchKeep(life,dead);
        // A branch whose attachment is past the parent's current tip does not exist.
        if(b.parent>=0) {
            const float parentTip=keepEff[size_t(b.parent)];
            const float exists=parentTip>=1?1.f:clamp01((parentTip-life.attach)/.02f);
            g*=exists;
        }
        grown[i]=g;
        dying[i]=clamp01((dead-life.shedStart)/life.shedWindow);
        keepEff[i]=g*keep;
        v.visible[i]=clamp01(g*keep);
        // Girth: thin while young; a broken end keeps the wood's thickness
        // at the break (blunt), a shed twig thins away with its length.
        const float girth=(b.parent<0?thick:thick*(.30f+.70f*g))*(life.finalKeep>0?1.f:std::sqrt(clamp01(keep)));
        const float r0=float(b.startRadiusCm)*girth,tip=float(b.endRadiusCm)*girth;
        const float broken=life.finalKeep>0?smooth(dying[i]):0.f;
        const float breakRadius=r0+(tip-r0)*v.visible[i];
        v.startRadius[i]=g>0?r0:0.f;
        v.endRadius[i]=g>0?tip+(breakRadius-tip)*broken:0.f;
        v.tipTaper[i]=b.parent<0?.55f*broken:.95f-.55f*broken; // trunk: 0 growing leader, >0 snapped top
    }
    // Bark tints: young shoots smooth olive-grey, mature brown (texture),
    // old darker, dead wood weathered silver-grey (per branch as it dies).
    const Rgb youngBark{.96f,1.10f,.86f},matureBark{1,1,1},oldBark{.88f,.86f,.84f},deadBark{1.30f,1.62f,1.98f};
    const float globalDead=clamp01((dead-300)/600);
    for(size_t i=0;i<n;++i) {
        const auto& life=plan.branches[i];
        const float barkAge=i==0?m:clamp01((raw-life.birth)/(.55f*plan.growthSpan));
        Rgb c=mix(youngBark,matureBark,smooth(barkAge));
        c=mix(c,oldBark,aging);
        const float deadness=std::max(globalDead,
            clamp01((dead-std::max(0.f,life.shedStart-220))/260)*clamp01(dead/40));
        c=mix(c,deadBark,smooth(deadness));
        v.branchColor[i]=rgba(c.r,c.g,c.b,kArborBarkTintHeadroom);
    }
    const Rgb moss{.62f,1.05f,.48f};
    v.mossColor=rgba(moss.r,moss.g,moss.b,kArborBarkTintHeadroom);
    v.moss=clamp01(aging*.75f+dead*.0004f)*clamp01(1.2f-dead*.0011f+.3f);
    // Leaves ride on their growing twig, fade in as it sprouts, colour and
    // drop one by one (high order first) and vanish before their twig sheds.
    const Rgb summer{1,1,1},yellow{2.35f,1.05f,.32f},brown{1.45f,.62f,.24f};
    const float cover=float(state.leafCoveragePermille);
    for(size_t l=0;l<leaves;++l) {
        const auto& leaf=ref.leaves[l];
        const size_t owner=leaf.parentBranch>=0&&size_t(leaf.parentBranch)<n?size_t(leaf.parentBranch):0;
        const float order=plan.leafOrder[l];
        v.leafAt[l]=plan.leafFraction[l]*v.visible[owner];
        const float sprout=smooth(grown[owner]/.35f);
        const float covered=clamp01((cover*1.1f-order*1000.f)/100.f);
        const float alive=1-clamp01(dying[owner]*4);
        v.leafScale[l]=sprout*covered*alive;
        // Each leaf starts turning at its own time; the first to turn drop first.
        float autumn=clamp01((aging-(1-order)*.55f)/.45f);
        autumn=std::max(autumn,clamp01(dying[owner]*3));
        const Rgb c=autumn<.5f?mix(summer,yellow,smooth(autumn*2)):mix(yellow,brown,smooth(autumn*2-1));
        v.leafColor[l]=rgba(c.r,c.g,c.b,kArborLeafTintHeadroom);
    }
    return v;
}

// Bark surface response by age for hosts that blend material parameters per
// frame: young bark is smooth (weak normal map, less rough), mature bark is the
// texture as authored, old and dead bark deeply furrowed, dry and rough.
struct ArborBarkSurface { float normalScale = 1, roughness = .9f, occlusion = 1; };
inline ArborBarkSurface arborBarkSurface(const ArborLifeState& s) {
    const float m=float(s.maturityPermille)*.001f,a=float(s.agingPermille)*.001f,d=float(s.deadwoodPermille)*.001f;
    ArborBarkSurface out;
    out.normalScale=.30f+.70f*m+.25f*a+.20f*d;
    out.roughness=std::min(1.f,.72f+.18f*m+.06f*a+.06f*d);
    out.occlusion=.55f+.45f*m;
    return out;
}

// Key ages for a blended life (dense where shape changes fast: early growth
// and death; sparse over the stable mature plateau).
inline std::vector<float> arborLifeKeyAges(const PlantEnvironment& environment,float maxAgeTicks,uint32_t count) {
    if(count<4||count>256||!(maxAgeTicks>0))throw std::invalid_argument("TerraWeave Arbor life keys");
    const float mature=float(std::max<uint64_t>(1,environment.matureTicks));
    const float life=float(environment.lifespanTicks?environment.lifespanTicks:uint64_t(mature*4));
    const float plateauEnd=std::clamp(life*.72f,mature,maxAgeTicks);
    const uint32_t growth=count*45/100,plateau=std::max(2u,count/10),death=count-growth-plateau;
    std::vector<float> out;
    const float first=std::min(mature*.02f,maxAgeTicks);
    for(uint32_t i=0;i<growth;++i){const float f=float(i)/float(growth);out.push_back(first+(std::min(mature,maxAgeTicks)-first)*f*(.35f+.65f*f));}
    for(uint32_t i=0;i<plateau;++i)out.push_back(std::min(mature,maxAgeTicks)+(plateauEnd-std::min(mature,maxAgeTicks))*float(i)/float(plateau));
    for(uint32_t i=0;i<death;++i)out.push_back(plateauEnd+(maxAgeTicks-plateauEnd)*float(i)/float(std::max(1u,death-1)));
    for(size_t i=1;i<out.size();++i)out[i]=std::max(out[i],out[i-1]+1e-3f);
    return out;
}

} // namespace aiverse::terraweave
