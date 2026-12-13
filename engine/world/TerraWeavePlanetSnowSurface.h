#pragma once
// Derived, immutable planetary snow-top surface. Canonical terrain remains
// untouched. spatial::CubeSphere corner aliases get identical radial displacement;
// this is geometric smoothing, NOT a redistribution of authoritative snow.
#include "PhysisPlanetSnowBridge.h"
#include "PlanetSnowFineMeshSet.h"
#include <map>
#include <memory>
#include <set>

namespace aiverse::terraweave {
struct PlanetSnowSurfaceSnapshot {
    std::shared_ptr<const game::Surface> substrate,geometry;
    uint64_t climateTick=0;
    // Global source corner index -> positive offset in Surface's 1/16m units.
    std::map<size_t,int16_t> offsets16;
    std::set<int> snowBodies;
    // Opt-in physical replacement cells; null preserves the legacy path.
    std::shared_ptr<const PlanetSnowFineMeshSet> fine;
};
constexpr size_t kSnowSurfaceMaxCorners=8000000;

// Each touched canonical corner averages its incident cell-centre depths,
// including zero for unregistered cells. Interior/edge corners have four
// cells; cube vertices have three. A missing adjacent cell cannot produce
// an invented snow volume. The derived mesh is approximate, at 1/16m
// height precision, while PHYSIS retains its exact water/bulk volumes.
inline std::shared_ptr<const PlanetSnowSurfaceSnapshot> freezePlanetSnowSurface(
        const World& world,std::shared_ptr<const game::Surface> substrate,
        std::shared_ptr<const PlanetSnowSurfaceSnapshot> previous={}) {
    const auto* state=world.resourceConst<physis::PlanetSnowpackState>();
    if(!state||!substrate||substrate->corners.size()>kSnowSurfaceMaxCorners)return {};
    std::vector<physis::planet_snow_detail::Work> work;
    if(!physis::planet_snow_detail::collect(world,*substrate,*state,work,false))return {};
    std::map<int,int64_t> depth;
    std::set<std::pair<int,int>> corners; // (body, canonical local corner ID)
    for(const auto& w:work){
        const auto& c=w.cell.column;
        if(!c.bulk)continue;
        depth.emplace(w.global,physis::areaSnowDepth(c.bulk,c.areaCm2).raw);
        const auto& key=w.cell.key;
        const auto& cube=substrate->cubeOf(w.body);
        for(int y=0;y<2;++y)for(int x=0;x<2;++x)
            corners.emplace(w.body,cube.canonicalCorner(key.face,key.x+x,key.y+y));
    }
    auto next=std::make_shared<PlanetSnowSurfaceSnapshot>();
    next->substrate=substrate;next->climateTick=state->lastTick;
    for(const auto& [body,canonical]:corners){
        const auto& def=substrate->bodies[size_t(body)];
        const auto& cube=substrate->cubeOf(body);
        const int n=def.faceSize,side=n+1,per=side*side;
        if(canonical<0||canonical>=6*per)return {};
        const int face=canonical/per,cx=canonical%side,cy=(canonical%per)/side;
        int aliases[3];const int count=cube.cornerDuplicates(face,cx,cy,aliases);
        if(count<1||count>3||aliases[0]!=canonical)return {};
        std::set<int> incident;
        const size_t base=def.cornerBase;
        const auto original=substrate->corners[base+size_t(canonical)];
        for(int i=0;i<count;++i){
            const int a=aliases[i];
            if(a<0||a>=6*per||base+size_t(a)>=substrate->corners.size()||
               substrate->corners[base+size_t(a)]!=original)return {};
            const int f=a/per,x=a%side,y=(a%per)/side;
            for(int dy=-1;dy<=0;++dy)for(int dx=-1;dx<=0;++dx)
                if(cube.validCell(f,x+dx,y+dy))
                    incident.insert(substrate->gridCell(body,f,x+dx,y+dy));
        }
        if(incident.size()<3||incident.size()>4)return {};
        int64_t sum=0;
        for(int cell:incident)
            if(const auto it=depth.find(cell);it!=depth.end())sum+=it->second;
        const int64_t den=int64_t(incident.size())*(Fixed::kOne/16);
        const int64_t offset=(sum+den/2)/den;
        if(!offset)continue;
        const int64_t h=int64_t(original)+offset;
        if(offset>3200||h>std::numeric_limits<int16_t>::max()||
           def.radius+Fixed::fromRatio(h,16)<=Fixed{}||
           def.radius+Fixed::fromRatio(h,16)>Fixed::fromInt(1500))return {};
        next->snowBodies.insert(body);
        for(int i=0;i<count;++i)
            next->offsets16.emplace(base+size_t(aliases[i]),int16_t(offset));
    }
    if(next->offsets16.empty())next->geometry=substrate;
    else if(previous&&previous->substrate==substrate&&previous->geometry&&
            previous->offsets16==next->offsets16)next->geometry=previous->geometry;
    else{
        auto geometry=std::make_shared<game::Surface>(*substrate);
        for(const auto& [corner,offset]:next->offsets16)
            geometry->corners[corner]=int16_t(int32_t(substrate->corners[corner])+offset);
        next->geometry=std::move(geometry);
    }
    return next;
}
} // namespace aiverse::terraweave
