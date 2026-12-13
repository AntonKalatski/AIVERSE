#pragma once
#include "engine/render/SunShadowProjection.h"
#include "engine/world/VegetationOwnershipCatalog.h"
#include "engine/world/TerraWeaveHorizon.h"
#include <array>
#include <span>
#include <vector>

namespace aiverse::terraweave {
// Explicit host-authored partition of possible Horizon caster geometry.
// IDs identify disjoint owner groups, NOT camera-selected bake cells.
// Bounds include every possible caster of each group (including padding).
struct HorizonVsmCoverageCell {
    uint64_t id=0;
    std::array<int64_t,3> loCm{},hiCm{};
};
inline bool horizonVsmRebase(const HorizonVsmCoverageCell& cell,
        const std::array<int64_t,3>& origin,render::SunVsmWorldBounds& out){
    constexpr int64_t limit=1000000000000LL;
    float lo[3],hi[3];
    for(size_t i=0;i<3;++i){
        if(cell.loCm[i]<-limit||cell.hiCm[i]>limit||
           cell.loCm[i]>cell.hiCm[i]||origin[i]<-limit||origin[i]>limit)return false;
        const double a=double(cell.loCm[i]-origin[i])*.01;
        const double b=double(cell.hiCm[i]-origin[i])*.01;
        if(a < -render::kSunVsmFiniteWorldLimit||b > render::kSunVsmFiniteWorldLimit)return false;
        lo[i]=std::nextafter(float(a),-std::numeric_limits<float>::infinity());
        hi[i]=std::nextafter(float(b),std::numeric_limits<float>::infinity());
    }
    const render::SunVsmWorldBounds next{{lo[0],lo[1],lo[2]},{hi[0],hi[1],hi[2]}};
    if(!next.valid())return false;
    out=next;return true;
}
// Conservative membership evidence: every point of a group must be
// covered by a fully evaluated single-tier lattice. Mixed-tier edges,
// partial visibility, unvisited tiles and legacy archives remain omitted.
// This is spatial sampling coverage, not an assertion of depth parity.
inline std::optional<std::vector<uint64_t>> horizonVsmEvaluatedGroups(
        const VegetationOwnershipCatalog& ownership,const HorizonBake& bake,
        const HorizonSettings& settings){
    if(!ownership.current(bake.ownershipRevision)||
       bake.evaluatedOwnershipTiles.size()>2048)return {};
    using TileKey=std::pair<int64_t,int64_t>;
    std::set<TileKey> middle,far;
    for(const auto& t:bake.evaluatedOwnershipTiles){
        const int64_t side=t.middle?settings.middleTileCm:settings.distantTileCm;
        if(side<=0||t.sideCm!=side||t.x%side||t.z%side||
           t.x < -kWorldLimitCm||t.z < -kWorldLimitCm||
           t.x > kWorldLimitCm-side||t.z > kWorldLimitCm-side)return {};
        if(!(t.middle?middle:far).emplace(t.x/side,t.z/side).second)return {};
    }
    const auto covered=[](const VegetationOwnershipRect& a,int64_t side,
            const std::set<TileKey>& tiles){
        if(side<=0||tiles.empty())return false;
        const int64_t x0=detail::floorDiv(a.minX,side),z0=detail::floorDiv(a.minZ,side);
        const int64_t x1=detail::floorDiv(a.maxX-1,side),z1=detail::floorDiv(a.maxZ-1,side);
        const uint64_t nx=uint64_t(x1-x0+1),nz=uint64_t(z1-z0+1);
        if(nx>tiles.size()||nz>tiles.size()||nx*nz>tiles.size())return false;
        for(int64_t z=z0;z<=z1;++z)for(int64_t x=x0;x<=x1;++x)
            if(!tiles.contains({x,z}))return false;
        return true;
    };
    std::vector<uint64_t> represented;
    for(const auto& group:ownership.groups()){
        if(group.owner!=VegetationOwner::Horizon)continue;
        if(covered(group.area,settings.middleTileCm,middle)||
           covered(group.area,settings.distantTileCm,far))represented.push_back(group.id);
    }
    return represented;
}

struct HorizonVsmCoverage {
    uint64_t sourceRevision=0;
    std::vector<HorizonVsmCoverageCell> cells;
    // The host explicitly attests completeness and disjoint near/far
    // ownership. No inference from loaded chunks or overlapping AABBs.
    bool complete=false,disjointNearForest=false;
    uint64_t ownershipRevision=0; // zero for the legacy explicit host route
    // First reference route: one resident region represents exactly one
    // declared group. The host certifies its membership, not just its AABB.
    // Conservative potential caster bounds, not a proof of which groups
    // are fully represented by a particular camera-dependent bake.
    // height interval includes ALL authored and procedural height samples.
    static std::optional<HorizonVsmCoverage> fromOwnership(
            const VegetationOwnershipCatalog& ownership,uint64_t source,
            int64_t minHeightCm,int64_t maxHeightCm,int64_t maxTileCm,
            int64_t canopyHeightCm,int64_t windPaddingCm){
        if(!ownership.revision()||!source||minHeightCm>maxHeightCm||
           minHeightCm < -1000000000LL||maxHeightCm>1000000000LL||
           maxTileCm<1||maxTileCm>400000||canopyHeightCm<100||canopyHeightCm>10000||
           windPaddingCm<65||windPaddingCm>10000)return {};
        HorizonVsmCoverage out;out.sourceRevision=source;out.ownershipRevision=ownership.revision();
        // A sample can occur anywhere along a card, so expand its owner
        // rectangle by a FULL tile, plus wind and float/rounding slack.
        const int64_t pad=maxTileCm+windPaddingCm+16;
        for(const auto& g:ownership.groups()){
            if(g.owner!=VegetationOwner::Horizon)continue;
            const auto& a=g.area;
            out.cells.push_back({g.id,
                {a.minX-pad,minHeightCm-250-windPaddingCm-16,a.minZ-pad},
                {a.maxX+pad,maxHeightCm+canopyHeightCm+500+windPaddingCm+16,a.maxZ+pad}});
        }
        if(out.cells.empty())return {};
        // Only the owner who certifies immutable source provenance may
        // promote this candidate into a complete coverage receipt.
        return out;
    }
    bool matchesOwnership(const VegetationOwnershipCatalog& ownership)const{
        if(!ownership.current(ownershipRevision))return false;
        size_t index=0;
        for(const auto& group:ownership.groups()){
            if(group.owner!=VegetationOwner::Horizon)continue;
            if(index>=cells.size()||cells[index].id!=group.id)return false;
            const auto& c=cells[index++];const auto& a=group.area;
            if(c.loCm[0]>a.minX||c.loCm[2]>a.minZ||
               c.hiCm[0]<a.maxX||c.hiCm[2]<a.maxZ)return false;
        }
        return index==cells.size()&&index!=0;
    }
    bool containsResident(uint64_t id,const std::array<int64_t,3>& origin,
            const render::SunVsmWorldBounds& actual)const{
        if(!id||!actual.valid())return false;
        for(const auto& cell:cells)if(cell.id==id){
            render::SunVsmWorldBounds box;
            return horizonVsmRebase(cell,origin,box)&&
                actual.lo.x>=box.lo.x&&actual.lo.y>=box.lo.y&&actual.lo.z>=box.lo.z&&
                actual.hi.x<=box.hi.x&&actual.hi.y<=box.hi.y&&actual.hi.z<=box.hi.z;
        }
        return false;
    }
    bool plan(uint64_t revision,const std::array<int64_t,3>& origin,
            std::span<const uint64_t> represented,
            render::SunVsmEnvelopeBuilder& envelope,
            std::vector<render::SunVsmWorldBounds>& omitted)const{
        if(!complete||!disjointNearForest||!revision||sourceRevision!=revision||
           cells.empty()||cells.size()>256||represented.size()>cells.size()||
           !std::is_sorted(represented.begin(),represented.end())||
           std::adjacent_find(represented.begin(),represented.end())!=represented.end())
            return envelope.reject();
        std::vector<render::SunVsmWorldBounds> next;
        uint64_t previous=0;size_t matched=0;
        for(const auto& cell:cells){
            render::SunVsmWorldBounds box;
            if(cell.id<=previous||!horizonVsmRebase(cell,origin,box)||!envelope.append(box))
                return envelope.reject();
            previous=cell.id;
            if(std::binary_search(represented.begin(),represented.end(),cell.id))++matched;
            else next.push_back(box);
        }
        if(matched!=represented.size())return envelope.reject();
        omitted.swap(next);return true;
    }
};
} // namespace aiverse::terraweave
