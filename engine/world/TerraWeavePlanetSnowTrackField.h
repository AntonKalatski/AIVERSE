#pragma once
// Immutable physical contact relief. PHYSIS remains the sole owner of
// water and compacted bulk; canonical Surface and ECS state are read only.
#include "PhysisPlanetSnowContacts.h"
#include "TerraWeavePlanetSnowTrackLattice.h"
#include "TerraWeaveSnowRefinement.h"
#include <limits>
#include <memory>

namespace aiverse::terraweave {
static_assert(planetTrackOne==Fixed::kOne);
inline PlanetTrackBasis planetSnowTrackBasis(){
    PlanetTrackBasis result{};
    const auto axis=[](spatial::IVec3 a){return PlanetTrackAxis{a.x,a.y,a.z};};
    for(size_t i=0;i<result.size();++i){
        const auto& f=spatial::kSphereFaces[i];result[i]={axis(f.n),axis(f.u),axis(f.v)};
    }
    return result;
}
struct PlanetSnowTrackBody {
    int faceSize=0;
    uint32_t subdivisions=0;
    PlanetTrackValues depressions,meanCorrections;
    PlanetTrackMarks marks;
    bool operator==(const PlanetSnowTrackBody&)const=default;
    uint8_t fineEdges(PlanetTrackKey key)const noexcept{
        const auto it=marks.find(key);if(it==marks.end())return 0;
        const auto& e=it->second;
        return uint8_t((e[0]?snowEdgeWest:0)|(e[1]?snowEdgeEast:0)|
                       (e[2]?snowEdgeSouth:0)|(e[3]?snowEdgeNorth:0));
    }
};
struct PlanetSnowTrackField {
    std::shared_ptr<const game::Surface> substrate;
    uint64_t climateTick=0;
    PlanetTrackChart chart{planetSnowTrackBasis()};
    std::map<std::string,PlanetSnowTrackBody> bodies;
    bool sameGeometry(const PlanetSnowTrackField& other)const{
        return substrate==other.substrate&&bodies==other.bodies;
    }
    // Raw metres (Q16), sampled from exact chart coordinates. A positive
    // residual adds the approximate area-weighted mean already absorbed
    // by bulk compaction; the fine depression subtracts local relief.
    int64_t residualRaw(const std::string& body,int face,Fixed a,Fixed b)const{
        const auto it=bodies.find(body);if(it==bodies.end())return 0;
        const auto& t=it->second;
        return int64_t(chart.sample(t.meanCorrections,t.faceSize,1,face,a.raw,b.raw))-
               chart.sample(t.depressions,t.faceSize,t.subdivisions,face,a.raw,b.raw);
    }
    Fixed snowDepth(const std::string& body,int face,Fixed a,Fixed b,Fixed coarseDepth)const{
        // Bound positive mean correction by available coarse depth:
        // no snow on a bare surface, and no discontinuity at zero depth.
        const auto base=std::clamp<int64_t>(coarseDepth.raw,0,planetTrackMaxRaw);
        const auto residual=std::clamp<int64_t>(residualRaw(body,face,a,b),-base,base);
        return Fixed::fromRaw(std::min<int64_t>(base+residual,planetTrackMaxRaw));
    }
};
// Freeze only after both climate and contact systems committed the same
// tick. All tracks refer to live validated columns in the existing body
// registry. No per-face duplicate tracks, dense fine cube, or new schema.
// Plan across all bodies before publishing the immutable candidate.
inline std::shared_ptr<const PlanetSnowTrackField> freezePlanetSnowTrackField(
        const World& world,std::shared_ptr<const game::Surface> substrate,size_t maxMarked=4096){
    const auto* snow=world.resourceConst<physis::PlanetSnowpackState>();
    const auto* contacts=world.resourceConst<physis::SnowContactState>();
    if(!substrate||!snow||!contacts||!maxMarked||maxMarked>4096||
       !physis::validSnowContactState(*contacts)||contacts->topology!=physis::SnowContactTopology::Planet||
       contacts->lastTick!=snow->lastTick||contacts->config.tickRate!=snow->config.tickRate)return {};
    std::vector<physis::planet_snow_detail::Work> work;
    if(!physis::planet_snow_detail::collect(world,*substrate,*snow,work,false))return {};
    auto out=std::make_shared<PlanetSnowTrackField>();
    if(!out->chart.valid())return {};
    out->substrate=std::move(substrate);out->climateTick=snow->lastTick;
    const auto n=contacts->config.subdivisions;
    std::map<uint64_t,const physis::planet_snow_detail::Work*> columns;
    std::map<uint64_t,uint64_t> weighted;
    for(const auto& w:work)if(!columns.emplace(w.entity.packed(),&w).second)return {};
    for(const auto& track:contacts->tracks){
        const auto it=columns.find(track.site.column.packed());
        if(it==columns.end()||it->second->entity!=track.site.column)return {};
        const auto& c=it->second->cell;
        const auto bin=physis::snowContactBinArea(c.column.areaCm2,n,track.site.u,track.site.v);
        const auto depth=track.indent.depthRaw;
        if(!bin||depth>planetTrackMaxRaw)return {};
        if(!depth)continue; // fractional rate carries are not geometry
        if(!c.column.bulk||!planetTrackSide(c.faceSize,n))return {};
        auto& body=out->bodies[c.key.bodyId];
        body.faceSize=c.faceSize;body.subdivisions=n;
        const PlanetTrackKey key{c.key.face,c.key.x*int(n)+track.site.u,c.key.y*int(n)+track.site.v};
        if(!body.depressions.emplace(key,depth).second)return {};
        const auto value=uint64_t(depth)*bin;
        auto& sum=weighted[it->first];
        if(value>std::numeric_limits<uint64_t>::max()-sum)return {};
        sum+=value;
    }
    for(const auto& [entity,sum]:weighted){
        const auto& c=columns.at(entity)->cell;
        const auto area=c.column.areaCm2;
        if(sum>uint64_t(planetTrackMaxRaw)*area)return {};
        const auto mean=uint32_t((sum+area/2)/area);
        if(mean&&!out->bodies.at(c.key.bodyId).meanCorrections.emplace(
                PlanetTrackKey{c.key.face,c.key.x,c.key.y},mean).second)return {};
    }
    size_t marked=0;
    for(auto& [id,body]:out->bodies){
        (void)id;
        if(marked>=maxMarked)return {};
        auto plan=out->chart.plan(body.faceSize,body.subdivisions,body.depressions,
                                  body.meanCorrections,maxMarked-marked);
        if(!plan)return {};
        marked+=plan->size();body.marks=std::move(*plan);
    }
    return out;
}
} // namespace aiverse::terraweave
