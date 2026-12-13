#pragma once
// Stage39: immutable, bounded spatial acceleration for authored CaveVolumeSnapshot.
// The index changes WHERE we look, never HOW the integer SDF is evaluated.
// Integer max/min reduction and carve-then-fill precedence are preserved exactly.
// Large influence volumes go into a bounded overflow list, not millions of cells.
// No global caches, GPU, ECS, mutable reader state, or game-specific dependencies.
#include "engine/world/TerraWeaveCavernsVolumeSnapshot.h"
#include "engine/spatial/BudgetedPointBvh.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace aiverse::terraweave::caverns {
struct CaveSdfIndexConfig {
    int32_t cellCm=4096;
    uint32_t maxCellsPerInfluence=256;
    size_t maxCellPostings=262144;
};
struct CaveSdfIndexStats {
    size_t stampCells=0,entranceCells=0;
    size_t stampPostings=0,entrancePostings=0;
    size_t overflowStamps=0,overflowEntrances=0;
};
struct CaveSdfPointCandidates {size_t stamps=0,entrances=0;};
class CaveSnapshotSpatialIndex {
    using Index=spatial::BudgetedPointBvh<3,uint32_t>;
public:
    explicit CaveSnapshotSpatialIndex(
        std::shared_ptr<const CaveVolumeSnapshot> source,
        CaveSdfIndexConfig config={})
        :source_(std::move(source)),config_(config) {
        if(!source_||!source_->sourceRevision||!source_->generatorVersion||
           source_->stamps.size()>16384||source_->entrances.size()>4096||
           config_.cellCm<100||config_.cellCm>1000000||
           !config_.maxCellsPerInfluence||config_.maxCellsPerInfluence>65536||
           !config_.maxCellPostings||config_.maxCellPostings>4000000)
            throw std::invalid_argument("Caverns spatial SDF index settings");
        validate(source_->settings);
        // Snapshot supplied by the authoritative owner is canonical/immutable.
        // The index records its revision and never dereferences mutable data.
        std::vector<Index::Entry> stamps,entrances;
        stamps.reserve(source_->stamps.size());entrances.reserve(source_->entrances.size());
        for(uint32_t i=0;i<source_->entrances.size();++i) {
            const auto& e=source_->entrances[i];
            validatePoint({e.xCm,e.caveYcm,e.zCm});
            validatePoint({e.xCm,e.surfaceYcm,e.zCm});
            if(e.radiusCm<=0||e.radiusCm>1000000||
               e.surfaceYcm<e.caveYcm)
                throw std::invalid_argument("Caverns indexed entrance bounds");
            const int64_t r=int64_t(e.radiusCm);
            // entranceFieldCm does NOT clamp its negative radial influence
            // at +/-radius. It can raise the base field as far as radial
            // reaches -100000. r+100000 is a safe conservative XZ radius:
            // (r+100000)^2 >= r^2 + 2*r*100000.
            const int64_t influence=r+100000;
            append(entrances,
                i,{e.xCm-influence,e.caveYcm-r,e.zCm-influence},
                  {e.xCm+influence,e.surfaceYcm+r,e.zCm+influence});
        }
        for(uint32_t i=0;i<source_->stamps.size();++i) {
            const auto& stamp=source_->stamps[i];
            validatePoint(stamp.center);
            if(stamp.radiusCm<1||stamp.radiusCm>1000000||
               (stamp.mode!=CaveStampMode::Carve &&
                stamp.mode!=CaveStampMode::Fill))
                throw std::invalid_argument("Caverns indexed stamp bounds");
            const int64_t r=stamp.radiusCm;
            // Beyond this closed AABB, caveSphereField returns -100000.
            // Carve max(-100000) and Fill min(+100000) are exact no-ops.
            append(stamps,
                i,{stamp.center.x-r,stamp.center.y-r,stamp.center.z-r},
                  {stamp.center.x+r,stamp.center.y+r,stamp.center.z+r});
        }
        const Index::Config cfg{config_.cellCm,config_.maxCellsPerInfluence,
                                config_.maxCellPostings,8};
        stampIndex_.build(stamps,cfg);
        entranceIndex_.build(entrances,cfg);
        const auto& a=stampIndex_.stats();
        const auto& b=entranceIndex_.stats();
        stats_={a.cells,b.cells,a.postings,b.postings,a.overflow,b.overflow};
    }
    const CaveVolumeSnapshot& snapshot()const noexcept{return *source_;}
    std::shared_ptr<const CaveVolumeSnapshot> frozenSnapshot()const noexcept {
        return source_;
    }
    uint64_t revision()const noexcept{return source_->sourceRevision;}
    const CaveSdfIndexStats& stats()const noexcept{return stats_;}

    // Read-only workload instrumentation, useful for editor brush telemetry.
    // Counts influence candidates which can affect this exact query point;
    // it does not change SDF, allocate memory, or store mutable counters.
    CaveSdfPointCandidates candidates(PointCm p)const {
        CaveSdfPointCandidates count;
        stampIndex_.visitPoint({p.x,p.y,p.z},[&](uint32_t){++count.stamps;});
        entranceIndex_.visitPoint({p.x,p.y,p.z},[&](uint32_t){++count.entrances;});
        return count;
    }

    // Produces exactly caveSnapshotFieldCm(snapshot(),p) for every legal
    // point, including negative coordinates, touching sphere boundaries,
    // interleaved Carve/Fill IDs and entrance radial tails.
    int64_t field(PointCm p)const {
        int64_t cave=caveFieldCmUnchecked(source_->settings,p);
        entranceIndex_.visitPoint({p.x,p.y,p.z},[&](uint32_t i) {
            cave=std::max(cave,entranceFieldCm(source_->entrances[i],p));
        });
        // Compute all Carve contributions first, then all Fill contributions.
        // Never use ID order to interleave these two passes.
        stampIndex_.visitPoint({p.x,p.y,p.z},[&](uint32_t i) {
            const auto& stamp=source_->stamps[i];
            if(stamp.mode==CaveStampMode::Carve)
                cave=std::max(cave,caveSphereField(stamp,p));
        });
        stampIndex_.visitPoint({p.x,p.y,p.z},[&](uint32_t i) {
            const auto& stamp=source_->stamps[i];
            if(stamp.mode==CaveStampMode::Fill)
                cave=std::min(cave,-caveSphereField(stamp,p));
        });
        return cave;
    }
private:
    static void append(std::vector<Index::Entry>& entries,uint32_t id,PointCm min,PointCm max){
        // Keep the original legal-world clamp and influence bounds.
        min.x=std::max(min.x,-kLimitCm);min.y=std::max(min.y,-kLimitCm);
        min.z=std::max(min.z,-kLimitCm);
        max.x=std::min(max.x,kLimitCm);max.y=std::min(max.y,kLimitCm);
        max.z=std::min(max.z,kLimitCm);
        if(min.x>max.x||min.y>max.y||min.z>max.z)return;
        entries.push_back({id,{{min.x,min.y,min.z},{max.x,max.y,max.z}}});
    }
    std::shared_ptr<const CaveVolumeSnapshot> source_;
    CaveSdfIndexConfig config_;
    CaveSdfIndexStats stats_{};
    Index stampIndex_,entranceIndex_;
};
inline CaveMesh generateCaveIndexedSnapshotMesh(
    const CaveSnapshotSpatialIndex& index,ChunkKey3 key,
    uint32_t resolution,int32_t spacingCm){
    return generateCaveMeshSampled(index.snapshot().settings,key,
        resolution,spacingCm,[&index](PointCm p){return index.field(p);});
}
} // namespace aiverse::terraweave::caverns
