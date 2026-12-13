#pragma once
// Immutable derived snow heights for TerraWeave's planar terrain owner.
// No soil mutation, no new snow mass, no render-time simulation.
// Fixed/int math, global cell-centred bilinear interpolation; outside
// PHYSIS coverage is zero. Exact shared-coordinate samples across tiles.
#include "../physis/Physis.h"
#include "TerraWeave.h"
#include "TerraWeaveSnowLattice.h"
#include "TerraWeaveSnowTrackLattice.h"
#include "../physis/PhysisPlanarSnowContacts.h"
#include <algorithm>
#include <memory>
#include <optional>
#include <vector>

namespace aiverse::terraweave {
// Keep standalone interpolation limits tied to both canonical owners.
static_assert(SnowHeightLattice::worldLimitCm==kWorldLimitCm);
static_assert(SnowHeightLattice::maxCells==physis::snowpackMaxCells);
struct SnowHeightField : SnowHeightLattice {
    uint64_t climateTick=0;
    SnowTrackLattice tracks;
    bool sameGeometry(const SnowHeightField& b)const noexcept{
        return SnowHeightLattice::sameGeometry(b)&&tracks==b.tracks;
    }
    int32_t offsetCm(int64_t xCm,int64_t zCm)const noexcept{
        return tracks.offsetCm(SnowHeightLattice::offsetCm(xCm,zCm),xCm,zCm,cellMetres);
    }
};
// Capture at the completed PHYSIS barrier. Missing/dead cells have zero
// snow; malformed live cells reject the ENTIRE capture. Dormant cells
// retain their committed depth. Empty non-snow worlds are not a valid input.
inline std::shared_ptr<const SnowHeightField> freezeSnowHeightField(const World& world){
    const auto* climate=world.resourceConst<physis::State>();
    const auto* snow=world.resourceConst<physis::SnowpackState>();
    if(!climate||!snow||!physis::validSnowpackConfig(snow->config)||snow->lastTick!=climate->tick||
       climate->settings.width<=0||climate->settings.height<=0||
       climate->settings.cellSizeMeters<=0||climate->cells.size()>physis::snowpackMaxCells||
       int64_t(climate->settings.originX)+climate->settings.width>std::numeric_limits<int32_t>::max()||
       int64_t(climate->settings.originZ)+climate->settings.height>std::numeric_limits<int32_t>::max()||
       uint64_t(climate->settings.width)*uint64_t(climate->settings.height)!=climate->cells.size())
        return {};
    auto out=std::make_shared<SnowHeightField>();
    const auto& s=climate->settings;
    out->originX=s.originX;out->originZ=s.originZ;out->width=s.width;
    out->height=s.height;out->cellMetres=s.cellSizeMeters;out->climateTick=climate->tick;
    out->depthsCm.resize(climate->cells.size());
    for(size_t i=0;i<climate->cells.size();++i){
        const auto e=climate->cells[i];
        if(!world.alive(e))continue;
        const auto* c=world.tryGetConst<physis::Cell>(e);
        physis::SnowSurfaceSample value;
        if(!c||c->x!=s.originX+int32_t(i%size_t(s.width))||
           c->z!=s.originZ+int32_t(i/size_t(s.width))||
           !physis::snowSurfaceAt(world,e,value)||value.depth>Real::fromInt(200))
            return {};
        out->depthsCm[i]=uint16_t((q16(value.depth)*100+kQ16One/2)/kQ16One);
    }
    // Optional sparse pressure-contact shape. The coarse PHYSIS depth has
    // already incorporated physical bulk compaction. The fine residual is
    // sampled from the same immutable field for render and collision.
    if(const auto* contact=world.resourceConst<physis::SnowContactState>()){
        if(!physis::validSnowContactState(*contact)||
           contact->topology!=physis::SnowContactTopology::Plane||
           contact->lastTick!=climate->tick||contact->config.tickRate!=snow->config.tickRate)return {};
        const auto n=contact->config.subdivisions;
        const auto area=physis::planarSnowContactArea(*climate);
        if(!area)return {};
        out->tracks.subdivisions=n;
        std::map<SnowTrackLattice::Key,uint64_t> means;
        for(const auto& track:contact->tracks){
            const auto* c=world.tryGetConst<physis::Cell>(track.site.column);
            physis::SnowContactColumnInput input;
            if(!c||!physis::readPlanarSnowContactColumn(world,track.site.column,climate->tick,input))return {};
            const auto bin=physis::snowContactBinArea(area,n,track.site.u,track.site.v);
            if(!bin)return {};
            const auto cm=uint16_t((uint64_t(track.indent.depthRaw)*100+kQ16One/2)/kQ16One);
            if(!cm)continue;
            const SnowTrackLattice::Key fine{int64_t(c->x)*n+track.site.u,int64_t(c->z)*n+track.site.v};
            if(!out->tracks.depressions.emplace(fine,cm).second)return {};
            means[{c->x,c->z}]+=uint64_t(cm)*bin;
        }
        for(const auto& [key,weighted]:means){
            const auto mean=uint16_t((weighted+area/2)/area);
            if(mean)out->tracks.meanCorrections.emplace(key,mean);
        }
    }
    return out;
}

// A changed sample can affect interpolation one cell either side of its
// centre. Merge into row runs, including zero->snow and snow->zero. Bounds
// are inclusive for tile-edge comparisons. A changed grid needs full
// invalidation, represented by nullopt, NOT an empty dirty list.
inline std::optional<std::vector<RectCm>> snowHeightDirty(const SnowHeightField& old,
                                                         const SnowHeightField& next){
    auto dirty=snowLatticeDirty<RectCm>(old,next);
    if(!dirty||!appendSnowTrackDirty(old.tracks,next.tracks,next.cellMetres,*dirty))return {};
    return dirty;
}
} // namespace aiverse::terraweave
