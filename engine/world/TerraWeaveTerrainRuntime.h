// TerraWeave: owner-thread orchestration for excavation and NEREID-driven
// erosion. Live terrain geometry/collision is rebuilt with one shared surface
// topology. No duplicate water solver, implicit ECS scheduler or backend RHI.
#pragma once
#include "engine/render/TerraWeaveTerrainPatchRender.h"
#include "engine/world/TerraWeaveSparseTerrainAuthoring.h"
#include "engine/render/TerraWeaveGrassRender.h"
#include "engine/world/TerraWeaveNereidErosionBridge.h"
#include "engine/world/TerraWeaveNavMeshBridge.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

namespace aiverse::terraweave {

struct TerrainMutationResult {
    EarthworkChange earth{};
    PlantSupportUpdate vegetation{};
    std::vector<GrassCoverChange> grass{};
    uint64_t tick=0;
};

// This coordinator does not own the authoritative fixed-step ECS world.
// Call excavate()/erode() only after an authoritative game tick; call
// publishVisible() only on the graphics/SpatialWorld owner thread. Geometry
// publication is bounded separately from the gameplay tick and is revisioned.
class TerrainMutationCoordinator {
public:
    using ColliderIdForCell=std::function<uint32_t(world::Cell)>;
    using MaterialForCell=std::function<const render::Model*(world::Cell)>;

    TerrainMutationCoordinator(EarthworksLayer& ground,
                               int32_t cellSizeMetres,uint32_t resolution,
                               RootSupportRegistry* roots=nullptr,
                               GrassCoverRegistry* grass=nullptr)
        : earth_(ground),roots_(roots),grass_(grass),
          water_(earth_),cellSizeMetres_(cellSizeMetres),
          resolution_(resolution) {
        if(cellSizeMetres_<16 || cellSizeMetres_>4096 ||
           resolution_<2 || resolution_>129)
            throw std::invalid_argument("TerraWeave runtime terrain tile geometry");
    }
    // Optional topology derivation (e.g. Caverns). The owning host binds
    // a frozen validated snapshot and a monotonic transient epoch at the
    // real reader-exclusion barrier. No callback may mutate terrain state.
    using SurfaceTransform=std::function<TerrainPatch(TerrainPatch)>;
    void setSurfaceTopology(uint64_t epoch,SurfaceTransform transform){
        if(heightOverlay_)throw std::logic_error("TerraWeave height overlay and cut topology require a composed owner");
        if(!epoch||epoch<=surfaceEpoch_||!transform)
            throw std::invalid_argument("TerraWeave surface epoch must increase");
        auto next=pending_;
        for(const auto& [cell,resident]:residents_){(void)resident;next.insert_or_assign(cell,earth_.revision());}
        surfaceTransform_=std::move(transform);surfaceEpoch_=epoch;pending_.swap(next);
        surfaceGroupCells_.clear();surfaceGroupExclusive_={};surfaceGroupSoilRevision_=0;
    }
    // A certified group must remain pinned, with the same soil snapshot,
    // until all its resident replacements and downstream owners are ready.
    void setSurfaceGroupTopology(uint64_t epoch,uint64_t soilRevision,
            std::set<world::Cell> cells,SurfaceTransform transform,
            std::function<bool()> exclusive){
        if(cells.empty()||cells.size()>64||soilRevision!=earth_.revision()||!exclusive||!exclusive())
            throw std::invalid_argument("TerraWeave surface group requires frozen soil and exclusive readers");
        setSurfaceTopology(epoch,std::move(transform));
        surfaceGroupCells_.swap(cells);surfaceGroupSoilRevision_=soilRevision;
        surfaceGroupExclusive_=std::move(exclusive);
    }
    // Optional continuous height-only surface owner (e.g. snow). It is
    // exclusive with a cut topology. Dirty rectangles cover all changed
    // offset samples, including interpolation halos. nullopt = all tiles.
    // Once enabled, the binding must survive until coordinator shutdown;
    // a zero sampler removes the layer without resetting the epoch.
    using HeightOverlay=EarthworksNavSource::HeightOffset;
    bool heightOverlayActive()const noexcept{return bool(heightOverlay_);}
    void setHeightOverlay(uint64_t epoch,HeightOverlay offset,
            const std::optional<std::vector<RectCm>>& dirty,
            std::function<bool()> exclusive,bool snowAppearance=false,
            std::shared_ptr<const SnowRefinementPlan> refinement={}){
        if(refinement&&(!snowAppearance||!refinement->valid()||refinement->base!=resolution_||
           refinement->tileMetres!=cellSizeMetres_))
            throw std::invalid_argument("TerraWeave invalid physical snow refinement plan");
        // Once enabled, the reservation and nested grid are immutable
        // for this coordinator lifetime; only the marked tile set changes.
        if(heightOverlay_&&(bool(snowRefinement_)!=bool(refinement)||
           (refinement&&(refinement->fine!=snowRefinement_->fine||
                         refinement->reservedIds!=snowRefinement_->reservedIds))))
            throw std::invalid_argument("TerraWeave snow refinement policy changed in place");
        if(surfaceTransform_||!surfaceGroupCells_.empty()||!offset||
           !epoch||epoch<=surfaceEpoch_||!exclusive||!exclusive())
            throw std::invalid_argument("TerraWeave height overlay requires exclusive full-height ownership");
        auto next=pending_;
        const int64_t span=int64_t(cellSizeMetres_)*100;
        for(const auto& [cell,resident]:residents_){
            (void)resident;
            const int64_t x=int64_t(cell.x)*span,z=int64_t(cell.z)*span;
            // Initial activation also replaces any old adaptive visuals.
            const bool topologyChanged=refinement&&(!snowRefinement_||
                refinement->tile(cell.x,cell.z)!=snowRefinement_->tile(cell.x,cell.z));
            const bool hit=!heightOverlay_||topologyChanged||snowAppearance!=heightOverlaySnow_||!dirty||
                std::any_of(dirty->begin(),dirty->end(),[&](const RectCm& r){
                    return x<=r.maxX&&x+span>=r.minX&&z<=r.maxZ&&z+span>=r.minZ;
                });
            if(hit)next.insert_or_assign(cell,earth_.revision());
        }
        if(snowAppearance||heightOverlaySnow_)
            grassRhi_.setSnowDepth(snowAppearance?offset:HeightOverlay{},
                snowAppearance!=heightOverlaySnow_?std::optional<std::vector<RectCm>>{}:dirty);
        heightOverlay_=std::move(offset);heightOverlayExclusive_=std::move(exclusive);
        heightOverlaySnow_=snowAppearance;snowRefinement_=std::move(refinement);
        surfaceEpoch_=epoch;pending_.swap(next);
    }
    uint32_t terrainResolution()const noexcept{return resolution_;}
    uint32_t snowColliderReservation()const noexcept{return snowRefinement_?snowRefinement_->reservedIds:0;}
    SnowRefinedTile snowTileSpec(world::Cell tile)const noexcept{
        return snowRefinement_?snowRefinement_->tile(tile.x,tile.z):SnowRefinedTile{resolution_,0};
    }
    // Set before the first resident publication. The existing model upload
    // retains CPU geometry (not all decoded textures) only when opted in.
    void setLumaCasterGeometryRetention(bool enabled){
        if(!residents_.empty()&&enabled!=retainLumaCasterGeometry_)
            throw std::logic_error("TerraWeave Luma retention requires empty residency");
        retainLumaCasterGeometry_=enabled;
    }
    bool lumaCasterGeometryRetained()const noexcept{return retainLumaCasterGeometry_;}
    bool surfaceGroupReady()const noexcept{
        if(heightOverlay_)return pending_.empty();
        if(surfaceGroupCells_.empty())return true;
        if(surfaceGroupSoilRevision_!=earth_.revision()||!pending_.empty()||residents_.size()!=surfaceGroupCells_.size())return false;
        for(const auto& cell:surfaceGroupCells_){
            const auto it=residents_.find(cell);
            if(it==residents_.end()||!it->second.resident()||it->second.surfaceEpoch()!=surfaceEpoch_||it->second.revision()!=surfaceGroupSoilRevision_)return false;
        }
        return true;
    }
    uint64_t surfaceEpoch()const noexcept{return surfaceEpoch_;}
    uint64_t lumaPresentationRevision()const noexcept{return lumaPresentationRevision_;}
    // Same owner publication clock; no separate VSM terrain revision.
    uint64_t sunVsmPresentationRevision()const noexcept{return lumaPresentationRevision_;}
    // Captures actual resident/visual identity, not merely soil revision:
    // adaptive visual-only publication can change triangles at the same soil.
    bool lumaFallbackRosterCurrent(std::span<const world::Cell> cells,
            uint64_t soil,uint64_t epoch,uint64_t presentation)const noexcept{
        if(!retainLumaCasterGeometry_||soil!=earth_.revision()||epoch!=surfaceEpoch_||
           presentation!=lumaPresentationRevision_||!surfaceGroupReady()||
           !pending_.empty()||!deferred_.empty()||cells.size()!=residents_.size())return false;
        size_t i=0;
        for(const auto& [cell,patch]:residents_)
            if(cells[i++]!=cell||!patch.resident()||patch.cell()!=cell||
               patch.surfaceEpoch()!=epoch)return false;
        return true;
    }
    // Optional observer of committed tiles, e.g. dynamic GI geometry
    // (world::GiTerraWeaveResidentBridge). `published` runs after a tile's
    // model and collision were swapped in (patch = what was published);
    // `retired` after a tile left residency. Called on the Device thread,
    // must not throw.
    struct PatchListener {
        std::function<void(const TerrainPatchResident&,const TerrainPatch&)> published;
        std::function<void(world::Cell)> retired;
    };
    // setPatchListener replaces every listener; addPatchListener keeps the
    // others (GI geometry and Box3D collision can both observe the tiles).
    void setPatchListener(PatchListener listener){
        listeners_.clear();listeners_.push_back(std::move(listener));
    }
    void addPatchListener(PatchListener listener){listeners_.push_back(std::move(listener));}
    NereidEarthworksBridge& waterBridge(){return water_;}
    const NereidEarthworksBridge& waterBridge()const{return water_;}
    size_t pendingTiles()const{return pending_.size();}
    size_t residentTiles()const{return residents_.size();}
    uint64_t soilRevision()const{return earth_.revision();}
    const EarthworksLayer& clipmapHeightSource()const noexcept{return earth_;}
    const TerrainPatchResident* clipmapResident(world::Cell cell)const noexcept {
        const auto it=residents_.find(cell);
        return it==residents_.end()?nullptr:&it->second;
    }
    bool clipmapSurfaceGroupEligible()const noexcept {
        return !surfaceEpoch_||(!surfaceGroupCells_.empty()&&surfaceGroupReady());
    }
    int32_t terrainCellSizeMetres()const{return cellSizeMetres_;}
    std::vector<world::Cell> residentCells()const{
        std::vector<world::Cell> cells;
        cells.reserve(residents_.size());
        for(const auto& [key,patch]:residents_){
            (void)patch;cells.push_back(key);
        }
        return cells;
    }
    // Copy only after an authoritative terrain tick/barrier. The caller must
    // ensure Earthworks' original BaseSampler closure owns immutable inputs;
    // copying std::function cannot freeze captured mutable external data.
    std::shared_ptr<const EarthworksLayer> presentationSnapshot()const{
        return std::make_shared<const EarthworksLayer>(earth_);
    }
    std::vector<TerrainPatchDirtyRegion> pendingTerrainNotifications()const{
        std::vector<TerrainPatchDirtyRegion> result=retiredDirty_;
        for(const auto& [cell,resident]:residents_){
            (void)cell;
            const auto& pending=resident.pendingDirty();
            result.insert(result.end(),pending.begin(),pending.end());
        }
        std::sort(result.begin(),result.end(),
            [](const auto& a,const auto& b){
                if(a.cell<b.cell)return true;
                if(b.cell<a.cell)return false;
                return a.sourceRevision<b.sourceRevision;
            });
        return result;
    }
    GrassPatchRenderer& grassRenderer(){return grassRhi_;}
    const GrassPatchRenderer& grassRenderer()const{return grassRhi_;}

    // Optional saved root/grass registries remain caller-owned, so native
    // games decide what to persist and how to replicate each plant/area.
    TerrainMutationResult excavate(EarthworkBrush brush,uint64_t tick){
        TerrainMutationResult out;
        out.tick=tick;
        out.earth=earth_.sculpt(brush);
        if(out.earth.vertices.empty())return out;
        if(grass_)out.grass=grass_->applyEarthwork(
            out.earth,earth_.spacingCm());
        if(roots_)out.vegetation=roots_->applyGroundChange(
            soilSnapshot(),out.earth,tick);
        schedule(out.earth);
        grassRhi_.notifyTerrainEdited(out.earth);
        return out;
    }

    BankTick erode(const std::vector<NereidBankProbe>& probes,
                   uint64_t completedTick,uint32_t dtMs,
                   lib::nereid::ShoreErosionSettings settings={}){
        auto out=water_.step(probes,completedTick,dtMs,
                             roots_,settings,grass_);
        schedule(out.earth);
        grassRhi_.notifyTerrainEdited(out.earth);
        return out;
    }

    // Supports non-water authoritative edits (replay, roadworks, removal of
    // buildings) and keeps the same scene publication policy.
    // Rebind a canonical ECS resource after rollback/load. Existing GPU
    // models and collision remain pinned until the rebuilt replacement
    // succeeds; every resident tile receives the current soil revision.
    void invalidateAllResident(){
        sunVsmHeightCache_.clear();
        sunVsmCachedMutation_=0;
        auto next=pending_;
        for(const auto& [cell,patch]:residents_){
            (void)patch;
            next.insert_or_assign(cell,earth_.revision());
        }
        pending_.swap(next);
        grassRhi_.invalidateAll();
    }

    void notifyExternalEarthwork(const EarthworkChange& change){
        if(!change.vertices.empty() && change.revision>earth_.revision())
            throw std::invalid_argument("TerraWeave external soil revision in future");
        schedule(change);
        grassRhi_.notifyTerrainEdited(change);
    }

    // A live, immutable-height callback must only be consumed on the owner
    // thread. Never capture this into async foliage/Horizon workers; first
    // copy committed tile heights or an immutable snapshot of Earthworks.
    SoilHeightSampler soilSnapshot()const {
        return [this](int64_t x,int64_t z)->std::optional<int32_t>{
            const int64_t spacing=earth_.spacingCm();
            if(x<=-kWorldLimitCm+spacing || x>=kWorldLimitCm-spacing ||
               z<=-kWorldLimitCm+spacing || z>=kWorldLimitCm-spacing)
                return std::nullopt;
            return earth_.sampleHeightCm(x,z);
        };
    }

    // "visible" is the host's required/pinned terrain set, not only frustum
    // visible cells: authoritative collision must remain resident wherever
    // gameplay could query it. The host reserves collider ID ranges.
    // At most maxUploads (1..8) RHI+collision replacements per call.
    // Even after many soil ticks, only the latest Earthworks revision is baked
    // once for each affected visible tile.
    size_t publishVisible(gfx::Device& device,world::SpatialWorld& spatial,
                          std::span<const world::Cell> visible,
                          size_t maxUploads,
                          const ColliderIdForCell& ids,
                          const MaterialForCell& materials={},
                          float uvScale=0.05f,
                          std::span<const SparseTerrainView> adaptive={}) {
        const uint64_t trisPerTile=
            uint64_t(resolution_-1u)*(resolution_-1u)*2u;
        if(!ids || maxUploads<1 || maxUploads>8 ||
           visible.size()>512u ||
           uint64_t(visible.size())*trisPerTile>4000000u)
            throw std::invalid_argument("TerraWeave terrain residency budget");
        std::set<world::Cell> needed;
        for(const auto& tile:visible){
            if(tile.y!=0)
                throw std::invalid_argument("TerraWeave tiles are X/Z columns");
            needed.insert(tile);
        }
        if(!surfaceGroupCells_.empty()&&(needed!=surfaceGroupCells_||earth_.revision()!=surfaceGroupSoilRevision_))
            throw std::logic_error("TerraWeave surface group pins/soil changed: reconcile a new certified group");
        if(!surfaceGroupCells_.empty()&&!surfaceGroupReady()&&(!surfaceGroupExclusive_||!surfaceGroupExclusive_()))
            throw std::logic_error("TerraWeave surface group publication requires exclusive readers");
        // A budgeted update may span several frames; no renderer, physics
        // or nav reader may observe a partially published snow seam.
        if(heightOverlay_&&(!heightOverlayExclusive_||!heightOverlayExclusive_()))
            throw std::logic_error("TerraWeave height overlay publication requires exclusive readers");
        // Preflight the complete physical pin set and retained leases
        // BEFORE modifying a model or collider. Reserve the *maximum*
        // possible triangle count, not the current coarse count.
        std::map<world::Cell,uint32_t> reservedStarts;
        if(snowRefinement_){
            const auto reserve=snowRefinement_->reservedIds;
            const auto& leases=colliders_.ranges();
            std::map<uint32_t,uint64_t> intervals;
            uint64_t requiredTriangles=0;
            const auto check=[&](world::Cell tile,uint32_t start){
                const uint64_t end=uint64_t(start)+reserve;
                if(!start||end>uint64_t(UINT32_MAX)+1||
                   !snowRefinement_->legalTile(tile.x,tile.z)||
                   !intervals.emplace(start,end).second)
                    throw std::invalid_argument("TerraWeave invalid snow collider reservation");
                const auto old=leases.find(tile);
                uint64_t freeStart=start;
                if(old!=leases.end()){
                    if(old->second.firstId!=start||old->second.count>reserve)
                        throw std::logic_error("TerraWeave changed snow collider reservation");
                    freeStart+=old->second.count;
                }
                if(freeStart<end){
                    const auto foreign=spatial.colliders().lower_bound(uint32_t(freeStart));
                    if(foreign!=spatial.colliders().end()&&foreign->first<end)
                        throw std::invalid_argument("TerraWeave snow reservation overlaps foreign collider");
                }
            };
            for(const auto& tile:needed){
                const auto spec=snowTileSpec(tile);
                const uint64_t count=spec.resolution==resolution_?trisPerTile:
                    snowNestedTriangleCount(resolution_,spec.resolution,spec.fineEdges);
                const auto old=leases.find(tile);
                const uint64_t retained=old==leases.end()?0:old->second.count;
                const auto highWater=std::max(count,retained);
                if(!count||highWater>reserve||requiredTriangles+highWater>4000000u)
                    throw std::invalid_argument("TerraWeave refined snow triangle budget");
                requiredTriangles+=highWater;
                const auto start=ids(tile);
                check(tile,start);reservedStarts.emplace(tile,start);
            }
            // Load-first/unload-last: even unneeded resident blocks are
            // unavailable until their owner retires them.
            for(const auto& [tile,lease]:leases)if(!needed.contains(tile)){
                check(tile,lease.firstId);
                if(requiredTriangles+lease.count>4000000u)
                    throw std::invalid_argument("TerraWeave retained snow triangle budget");
                requiredTriangles+=lease.count;
            }
            uint64_t end=0;
            for(const auto& [start,limit]:intervals){
                if(start<end)throw std::invalid_argument("TerraWeave overlapping snow collider reservations");
                end=limit;
            }
            for(const auto& tile:needed){
                const auto resident=residents_.find(tile);const auto spec=snowTileSpec(tile);
                if(resident!=residents_.end()&&
                   (resident->second.visualResolution()!=spec.resolution||
                    resident->second.snowFineEdges()!=spec.fineEdges))
                    pending_.insert_or_assign(tile,earth_.revision());
            }
        }
        std::map<world::Cell,SparseTerrainView> visualPlan;
        if(!surfaceTransform_&&!heightOverlay_)for(const auto& tile:adaptive) {
            if(!needed.contains(tile.cell) ||
               tile.resolution<2 || tile.resolution>129 ||
               !visualPlan.emplace(tile.cell,tile).second)
                throw std::invalid_argument("TerraWeave invalid adaptive terrain plan");
        }
        if(!surfaceTransform_&&!heightOverlay_&&!adaptive.empty() && visualPlan.size()!=needed.size())
            throw std::invalid_argument("TerraWeave incomplete adaptive terrain plan");
        // A camera move can require re-meshing with no soil mutation.
        // Do not publish the same stale LOD when neighbor edge ratios changed.
        for(const auto& [tile,desired]:visualPlan){
            const auto resident=residents_.find(tile);
            if(resident!=residents_.end() &&
               (resident->second.visualResolution()!=desired.resolution ||
                resident->second.neighborResolution()!=desired.neighborResolution))
                pending_.insert_or_assign(tile,earth_.revision());
        }
        // Preserve old simulation-pinned collision until ALL newly needed
        // tiles have been published. This is load-first/unload-last, unlike
        // removing old colliders before discovering GPU allocation failure.
        // A camera/streaming jump can abandon work before publication.
        // Remove now-unneeded requests so old pending tiles cannot block
        // the WorldScene snapshot barrier forever.
        // A still-RESIDENT tile keeps its stale mesh/collision, so its
        // abandoned rebuild is parked in deferred_ and re-queued as soon as
        // the tile is needed again (otherwise earthworks done while it was
        // briefly unneeded would never reach its visuals or SpatialWorld).
        for(auto it=pending_.begin();it!=pending_.end();)
            if(!needed.contains(it->first)){
                if(residents_.contains(it->first)){
                    auto& parked=deferred_[it->first];
                    parked=std::max(parked,it->second);
                }
                it=pending_.erase(it);
            }else ++it;
        for(const auto& tile:needed){
            if(pending_.contains(tile)){deferred_.erase(tile);continue;}
            if(!residents_.contains(tile)){
                pending_.insert_or_assign(tile,earth_.revision());
                deferred_.erase(tile);
            }else if(const auto parked=deferred_.find(tile);
                     parked!=deferred_.end()){
                pending_.insert_or_assign(tile,parked->second);
                deferred_.erase(parked);
            }
        }

        size_t published=0;
        for(const auto& tile:needed){
            if(published>=maxUploads)break;
            const auto it=pending_.find(tile);
            if(it==pending_.end())continue;
            // Ordinary physics uses the original fixed resolution; an
            // explicit physical snow plan may refine both mesh and collision.
            // Pure camera-distance LOD updates upload ONLY a visual model.
            // All residents share the same authoritative Earthworks source.
            auto [slot,created]=residents_.try_emplace(tile);
            std::optional<TerrainPatch> notified; // the patch listeners are told about
            try {
                const render::Model* material=
                    materials?materials(tile):nullptr;
                const auto spec=visualPlan.find(tile);
                std::optional<TerrainPatch> visual;
                if(spec!=visualPlan.end())
                    visual.emplace(bakeSparseTerrainVisual(
                        earth_,spec->second,cellSizeMetres_));
                const bool visualOnly=visual &&
                    slot->second.resident() &&
                    slot->second.revision()==earth_.revision();
                if(visualOnly){
                    if(!slot->second.replaceVisual(
                            device,*visual,spec->second.neighborResolution,
                            material,uvScale,retainLumaCasterGeometry_))
                        break; // keep prior GPU model safely resident
                    notified=std::move(visual);
                }else{
                    const auto snowSpec=snowTileSpec(tile);
                    auto baked=bakeEarthworksTerrainPatch(earth_,tile,cellSizeMetres_,snowSpec.resolution);
                    if(heightOverlay_)
                        baked=composeTerrainHeightOverlay(std::move(baked),surfaceEpoch_,heightOverlay_,
                            heightOverlaySnow_,snowSpec.resolution!=resolution_?resolution_:0,snowSpec.fineEdges);
                    bool regularSourcePreserved=!heightOverlay_&&!snowSpec.fineEdges;
                    if(surfaceTransform_){
                        const auto soilRevision=baked.sourceRevision;
                        // Only the certified group may mix clipmap with cave
                        // geometry. Verify uncut transformed samples against
                        // the original authoritative patch, not an epoch alone.
                        const auto sourceHeights=surfaceGroupCells_.empty()?
                            std::vector<int32_t>{}:baked.heightsCm;
                        baked=surfaceTransform_(std::move(baked));
                        regularSourcePreserved=regularSourcePreserved&&!surfaceGroupCells_.empty()&&!baked.clippedSurface&&
                            baked.heightsCm==sourceHeights;
                        if(baked.cell!=tile||baked.sourceRevision!=soilRevision||baked.surfaceEpoch!=surfaceEpoch_||
                           baked.presentationOnly||baked.resolution!=resolution_||baked.cellSizeMetres!=cellSizeMetres_||!validTerrainPatchTopology(baked))
                            throw std::logic_error("TerraWeave invalid surface transform result");
                    }
                    const TerrainPatch& patch=notified.emplace(std::move(baked));
                    if(!slot->second.publish(
                            device,spatial,colliders_,patch,snowRefinement_?reservedStarts.at(tile):ids(tile),
                            material,uvScale,visual?&*visual:nullptr,
                            visual?spec->second.neighborResolution:
                                   std::array<uint32_t,4>{},regularSourcePreserved,retainLumaCasterGeometry_)){
                        if(created)residents_.erase(slot);
                        break; // GPU budget exhausted; retry a later frame
                    }
                }
            }catch(...){
                if(created)residents_.erase(slot);
                throw;
            }
            pending_.erase(it);
            ++published;
            ++lumaPresentationRevision_;
            if(notified)
                for(const auto& l:listeners_)if(l.published)l.published(slot->second,*notified);
        }
        bool complete=true;
        for(const auto& tile:needed)
            if(!residents_.contains(tile)){complete=false;break;}
        if(complete)
            for(auto it=residents_.begin();it!=residents_.end();){
                if(!needed.contains(it->first)){
                    retire(it->second.shutdown(device,spatial,colliders_));
                    deferred_.erase(it->first);
                    const world::Cell gone=it->first;
                    it=residents_.erase(it);
                    ++lumaPresentationRevision_;
                    for(const auto& l:listeners_)if(l.retired)l.retired(gone);
                }else ++it;
            }
        return published;
    }

    // Cosmetic grass follows the same staged terrain heights. Patches are
    // proximity-sorted and bounded to the quality's GPU residency budget;
    // each is one batched Model, never an ECS entity/draw per blade.
    // Call on gfx::Device's owner thread after ECS/soil publication.
    size_t publishGrass(gfx::Device& device,RectCm area){
        if(!grass_)return 0;
        if(area.minX>=area.maxX || area.minZ>=area.maxZ ||
           area.minX<-kWorldLimitCm || area.minZ<-kWorldLimitCm ||
           area.maxX>kWorldLimitCm || area.maxZ>kWorldLimitCm)
            throw std::invalid_argument("TerraWeave grass visibility bounds");
        auto patches=grass_->snapshot();
        patches.erase(std::remove_if(patches.begin(),patches.end(),
            [area](const GrassPatch& p){
                return p.bounds.minX>=area.maxX ||
                       p.bounds.maxX<=area.minX ||
                       p.bounds.minZ>=area.maxZ ||
                       p.bounds.maxZ<=area.minZ;
            }),patches.end());
        const int64_t cx=area.minX+(area.maxX-area.minX)/2;
        const int64_t cz=area.minZ+(area.maxZ-area.minZ)/2;
        const auto distance=[&](const GrassPatch& patch)->uint64_t{
            const int64_t x=patch.bounds.minX+
                (patch.bounds.maxX-patch.bounds.minX)/2;
            const int64_t z=patch.bounds.minZ+
                (patch.bounds.maxZ-patch.bounds.minZ)/2;
            const int64_t dx=x-cx,dz=z-cz;
            return uint64_t(dx*dx)+uint64_t(dz*dz);
        };
        std::sort(patches.begin(),patches.end(),
            [&](const GrassPatch& a,const GrassPatch& b){
                const uint64_t da=distance(a),db=distance(b);
                return da==db?a.key<b.key:da<db;
            });
        if(patches.size()>grassRhi_.quality().maxGpuPatches)
            patches.resize(grassRhi_.quality().maxGpuPatches);
        return grassRhi_.update(device,patches,
            [this](int64_t x,int64_t z){
                return earth_.sampleHeightCm(x,z);
            });
    }

    // Both the graphics pass and the collision publisher see the same mesh
    // revision. The original baked terrain draw must be suppressed by host
    // when a live patch is drawn, or z-fighting will occur.
    void drawGrass(render::Renderer3D& renderer,TerrainPatchRenderOriginCm origin={})const{
        if(renderer.wantsSunVsmCasterSources()&&(grass_||grassRhi_.residentPatches()!=0))
            renderer.rejectSunVsmCasterSource();
        if(surfaceGroupReady())grassRhi_.draw(renderer,{origin.x,origin.y,origin.z});
    }
    // Expected must be the full authored finite domain, NOT a list inferred
    // from residentCells(). The host supplies a stable world envelope and
    // certifies all other owners and resource lifetime/alpha epochs.
    bool appendSunVsmResidentBounds(render::SunVsmEnvelopeBuilder& envelope,
            std::span<const world::Cell> expected,TerrainPatchRenderOriginCm origin={})const{
        if(expected.empty()||expected.size()>65536||expected.size()!=residents_.size()||
           !pending_.empty()||!deferred_.empty()||surfaceEpoch_||!surfaceGroupReady()||
           grass_||grassRhi_.residentPatches()!=0||!std::is_sorted(expected.begin(),expected.end())||
           std::adjacent_find(expected.begin(),expected.end())!=expected.end())return envelope.reject();
        size_t i=0;
        for(const auto& [cell,patch]:residents_){
            if(cell!=expected[i++]||cell.y!=0||patch.cell()!=cell||
               !patch.appendSunVsmBounds(envelope,origin))return envelope.reject();
        }
        return true;
    }
    // Same committed ordinary terrain submission; certify only the exact
    // preflight publication. Failure refuses VSM, not the normal draw.
    void drawSunVsmFinite(render::Renderer3D& renderer,std::span<const world::Cell> expected,
            uint64_t publication,TerrainPatchRenderOriginCm origin={})const{
        if(renderer.wantsSunVsmCasterSources()){
            render::SunVsmEnvelopeBuilder proof;
            if(!publication||publication!=lumaPresentationRevision_||
               !appendSunVsmResidentBounds(proof,expected,origin))renderer.rejectSunVsmCasterSource();
        }
        submitResidentTerrain(renderer,origin,true);
    }
    // Authoritative finite manifest in presentation/world coordinates, not
    // inferred from residency. Bounds must cover all possible shadow geometry
    // of the cell at the supplied soil revision, including unloaded edits.
    struct SunVsmStreamCell {
        world::Cell cell;
        render::SunVsmWorldBounds bounds;
    };
    // Build from authoritative sparse occupancy and all Earthworks lattice
    // corners influencing each tile. Bilinear samples and stitched edges
    // cannot exceed these extrema. Bound work; never approximate unknown
    // heights using the camera LOD or a sparse probe.
    size_t sunVsmManifestHeightSamples()const noexcept{return sunVsmManifestHeightSamples_;}
    bool buildSunVsmStreamManifest(const SparseTerrainAuthoring& authored,
            std::vector<SunVsmStreamCell>& out,uint64_t& soil,
            TerrainPatchRenderOriginCm origin={})const{
        out.clear();soil=0;
        constexpr int64_t safeOrigin=1000000000000000LL;
        if(&authored.heightSource()!=&earth_||authored.chunkSizeMetres()!=cellSizeMetres_||
           !authored.chunkCount()||surfaceEpoch_||
           origin.x < -safeOrigin||origin.x>safeOrigin||
           origin.y < -safeOrigin||origin.y>safeOrigin||
           origin.z < -safeOrigin||origin.z>safeOrigin)return false;
        const auto revision=earth_.revision();
        const int64_t span=int64_t(cellSizeMetres_)*100,step=earth_.spacingCm();
        size_t remaining=1000000;
        std::vector<SunVsmStreamCell> staged;
        // Transient owner journal detects external edits and same-revision
        // restores without copying the authoritative sparse height map.
        const auto cursor=earth_.mutationCursor();
        if(!earth_.visitMutationRegionsSince(sunVsmCachedMutation_,[&](const RectCm& dirty){
            for(auto it=sunVsmHeightCache_.begin();it!=sunVsmHeightCache_.end();){
                const int64_t x=int64_t(it->first.x)*span,z=int64_t(it->first.z)*span;
                const int64_t x0=detail::floorDiv(x,step)*step;
                const int64_t x1=(detail::floorDiv(x+span,step)+1)*step;
                const int64_t z0=detail::floorDiv(z,step)*step;
                const int64_t z1=(detail::floorDiv(z+span,step)+1)*step;
                if(x0<=dirty.maxX&&x1>=dirty.minX&&z0<=dirty.maxZ&&z1>=dirty.minZ)
                    it=sunVsmHeightCache_.erase(it);
                else ++it;
            }
        }))sunVsmHeightCache_.clear();
        sunVsmCachedMutation_=cursor;
        // Occupancy may change without a soil revision.
        for(auto it=sunVsmHeightCache_.begin();it!=sunVsmHeightCache_.end();)
            if(!authored.contains(it->first))it=sunVsmHeightCache_.erase(it);else ++it;
        sunVsmManifestHeightSamples_=0;
        try{
            staged.reserve(authored.chunkCount());
            for(const auto cell:authored.chunks()){
                const int64_t x=int64_t(cell.x)*span,z=int64_t(cell.z)*span;
                const int64_t x0=detail::floorDiv(x,step),x1=detail::floorDiv(x+span,step)+1;
                const int64_t z0=detail::floorDiv(z,step),z1=detail::floorDiv(z+span,step)+1;
                const uint64_t count=uint64_t(x1-x0+1)*uint64_t(z1-z0+1);
                int32_t lo,hi;
                if(const auto cached=sunVsmHeightCache_.find(cell);cached!=sunVsmHeightCache_.end()){
                    lo=cached->second.first;hi=cached->second.second;
                }else{
                    if(count>remaining)return false;
                    remaining-=size_t(count);
                    lo=std::numeric_limits<int32_t>::max();hi=std::numeric_limits<int32_t>::min();
                    for(int64_t iz=z0;iz<=z1;++iz)for(int64_t ix=x0;ix<=x1;++ix){
                        const auto h=earth_.heightAt({ix,iz});
                        lo=std::min(lo,h);hi=std::max(hi,h);
                    }
                    sunVsmManifestHeightSamples_+=size_t(count);
                    sunVsmHeightCache_.emplace(cell,std::make_pair(lo,hi));
                }
                // Slack covers float mesh transforms, integer interpolation
                // rounding and the existing envelope builder's margin.
                constexpr float pad=.05f;
                const render::SunVsmWorldBounds bounds{
                    {float(x-origin.x)*.01f-pad,float(int64_t(lo)-origin.y)*.01f-pad,
                     float(z-origin.z)*.01f-pad},
                    {float(x+span-origin.x)*.01f+pad,float(int64_t(hi)-origin.y)*.01f+pad,
                     float(z+span-origin.z)*.01f+pad}};
                if(!bounds.valid())return false;
                staged.push_back({cell,bounds});
            }
        }catch(const std::exception&){return false;}
        if(revision!=earth_.revision()||cursor!=earth_.mutationCursor())return false;
        out.swap(staged);soil=revision;return true;
    }
    bool appendSunVsmStreamedBounds(render::SunVsmEnvelopeBuilder& envelope,
            std::span<const SunVsmStreamCell> manifest,uint64_t soil,
            TerrainPatchRenderOriginCm origin={})const{
        if(manifest.empty()||manifest.size()>65536||soil!=earth_.revision()||
           !pending_.empty()||!deferred_.empty()||surfaceEpoch_||!surfaceGroupReady()||
           grass_||grassRhi_.residentPatches()!=0)return envelope.reject();
        auto resident=residents_.begin();
        size_t missing=0;
        for(size_t i=0;i<manifest.size();++i){
            const auto& entry=manifest[i];
            if(entry.cell.y!=0||!entry.bounds.valid()||
               (i&&!(manifest[i-1].cell<entry.cell)))return envelope.reject();
            if(resident!=residents_.end()&&resident->first<entry.cell)return envelope.reject();
            if(resident!=residents_.end()&&resident->first==entry.cell){
                render::SunVsmEnvelopeBuilder actual;
                render::SunVsmWorldBounds box;
                if(resident->second.cell()!=entry.cell||
                   !resident->second.appendSunVsmBounds(actual,origin)||!actual.finish(box)||
                   box.lo.x<entry.bounds.lo.x||box.lo.y<entry.bounds.lo.y||box.lo.z<entry.bounds.lo.z||
                   box.hi.x>entry.bounds.hi.x||box.hi.y>entry.bounds.hi.y||box.hi.z>entry.bounds.hi.z)
                    return envelope.reject();
                ++resident;
            }else if(++missing>256)return envelope.reject();
            if(!envelope.append(entry.bounds))return envelope.reject();
        }
        return resident==residents_.end()||envelope.reject();
    }
    // Same owner barrier, manifest, origin and revisions as preflight.
    // Unknown or stale coverage refuses VSM without suppressing ordinary draws.
    void drawSunVsmStreamed(render::Renderer3D& renderer,
            std::span<const SunVsmStreamCell> manifest,uint64_t soil,uint64_t publication,
            TerrainPatchRenderOriginCm origin={})const{
        if(renderer.wantsSunVsmCasterSources()){
            render::SunVsmEnvelopeBuilder proof;
            if(!publication||publication!=lumaPresentationRevision_||
               !appendSunVsmStreamedBounds(proof,manifest,soil,origin)){
                renderer.rejectSunVsmCasterSource();
            }else{
                for(const auto& entry:manifest){
                    if(residents_.find(entry.cell)==residents_.end()&&
                       !renderer.excludeSunVsmCasterSource(entry.bounds.lo,entry.bounds.hi)){
                        renderer.rejectSunVsmCasterSource();
                        break;
                    }
                }
            }
        }
        submitResidentTerrain(renderer,origin,true);
    }
    // Owner-generated certificate. Private payload prevents callers from
    // changing the manifest independently of its source identity.
    class SunVsmStreamCertificate {
        friend class TerrainMutationCoordinator;
        std::vector<SunVsmStreamCell> cells_;
        const TerrainMutationCoordinator* owner_=nullptr;
        const SparseTerrainAuthoring* authored_=nullptr;
        TerrainPatchRenderOriginCm origin_{};
        uint64_t soil_=0,mutation_=0,publication_=0;
    public:
        size_t cellCount()const noexcept{return cells_.size();}
    };
    bool sunVsmStreamCertificateCurrent(const SparseTerrainAuthoring& authored,
            const SunVsmStreamCertificate& cert,TerrainPatchRenderOriginCm origin={})const{
        if(cert.owner_!=this||cert.authored_!=&authored||&authored.heightSource()!=&earth_||
           authored.chunkSizeMetres()!=cellSizeMetres_||!cert.mutation_||
           cert.mutation_!=earth_.mutationCursor()||cert.soil_!=earth_.revision()||
           cert.publication_!=lumaPresentationRevision_||
           cert.origin_.x!=origin.x||cert.origin_.y!=origin.y||cert.origin_.z!=origin.z||
           cert.cells_.empty()||cert.cells_.size()!=authored.chunkCount())return false;
        // Exact occupancy check also catches same-count replacement/restore.
        for(const auto& entry:cert.cells_)if(!authored.contains(entry.cell))return false;
        return true;
    }
    bool prepareSunVsmStreamCertificate(const SparseTerrainAuthoring& authored,
            render::SunVsmEnvelopeBuilder& envelope,SunVsmStreamCertificate& cert,
            TerrainPatchRenderOriginCm origin={})const{
        cert=SunVsmStreamCertificate{};
        SunVsmStreamCertificate next;
        next.owner_=this;next.authored_=&authored;next.origin_=origin;
        next.mutation_=earth_.mutationCursor();next.publication_=lumaPresentationRevision_;
        if(!buildSunVsmStreamManifest(authored,next.cells_,next.soil_,origin)||
           !sunVsmStreamCertificateCurrent(authored,next,origin)||
           !appendSunVsmStreamedBounds(envelope,next.cells_,next.soil_,origin))
            return envelope.reject();
        cert=std::move(next);return true;
    }
    void drawSunVsmStreamed(render::Renderer3D& renderer,const SparseTerrainAuthoring& authored,
            const SunVsmStreamCertificate& cert,TerrainPatchRenderOriginCm origin={})const{
        if(renderer.wantsSunVsmCasterSources()&&!sunVsmStreamCertificateCurrent(authored,cert,origin)){
            renderer.rejectSunVsmCasterSource();
            submitResidentTerrain(renderer,origin,true);
            return;
        }
        drawSunVsmStreamed(renderer,cert.cells_,cert.soil_,cert.publication_,origin);
    }
    // includeGrass=false only for the mixed host which already submitted it.
    void draw(render::Renderer3D& renderer,
              TerrainPatchRenderOriginCm origin={},bool includeGrass=true) const {
        // Generic/streamed calls do not prove complete sun-ray coverage.
        if(renderer.wantsSunVsmCasterSources())renderer.rejectSunVsmCasterSource();
        submitResidentTerrain(renderer,origin,includeGrass);
    }

    // Read-only validation for the opt-in geometry clipmap diagnostic host.
    // Collision, physics pinning, patch listeners and grass are unchanged.
    // Never hide a pending/stale, cave-cut, coarse/flat or missing tile.
    bool canSuppressClipmapPresentation(std::span<const world::Cell> cells,
                                        uint64_t revision,
                                        bool allowCertifiedSurfaceGroup=false)const {
        if(cells.empty()||revision!=earth_.revision()||
           (surfaceEpoch_&&(!allowCertifiedSurfaceGroup||!clipmapSurfaceGroupEligible()))||
           !surfaceGroupReady()||!pending_.empty()||!deferred_.empty()||
           !std::is_sorted(cells.begin(),cells.end())||
           std::adjacent_find(cells.begin(),cells.end())!=cells.end())
            return false;
        for(const auto& cell:cells) {
            const auto it=residents_.find(cell);
            if(it==residents_.end()||cell.y!=0||!it->second.resident()||
               it->second.surfaceEpoch()!=surfaceEpoch_||!it->second.surfaceHoles().empty()||
               it->second.visualResolution()<=2||it->second.revision()!=revision||
               it->second.clipmapCertificate().kind!=render::GeometryClipmapSurfaceKind::Heightfield)
                return false;
        }
        return true;
    }

    // Only the hybrid diagnostic bridge may call this after obtaining a
    // complete per-view clipmap certificate and registering its draw.
    // Deliberately throws on a stale certificate rather than creating a
    // second terrain draw. Call at the same owner-thread scene barrier.
    void drawClipmapFallback(render::Renderer3D& renderer,
              TerrainPatchRenderOriginCm origin,
              std::span<const world::Cell> suppressed,uint64_t revision,
              bool allowCertifiedSurfaceGroup=false,bool includeGrass=true)const {
        if(renderer.wantsSunVsmCasterSources())renderer.rejectSunVsmCasterSource();
        if(!visitClipmapFallback(suppressed,revision,allowCertifiedSurfaceGroup,
                [&](const TerrainPatchResident& patch){patch.submit(renderer,origin);return true;}))
            throw std::logic_error("TerraWeave stale clipmap presentation selection");
        if(includeGrass)drawGrass(renderer,origin);
    }

    // Same exact suppression predicate and visual patch owner as the
    // ordinary fallback draw. No suppressed tile is expanded or charged.
    // Grass remains a disjoint host-certified provider.
    bool appendMaskedLumaFallbackCasters(const render::Renderer3D& renderer,
            TerrainPatchRenderOriginCm origin,std::span<const world::Cell> suppressed,
            uint64_t revision,bool allowCertifiedSurfaceGroup,
            std::vector<render::GeometryClipmapLumaSceneCaster>& out,size_t limit)const{
        if(!retainLumaCasterGeometry_||renderer.modelLodEnabled()||out.size()>limit||
           limit>render::GiGpuBvh::kMaxPagedTriangles)return false;
        try{
            std::vector<render::GeometryClipmapLumaSceneCaster> staged;
            if(!visitClipmapFallback(suppressed,revision,allowCertifiedSurfaceGroup,
                    [&](const TerrainPatchResident& patch){
                        return patch.appendMaskedLumaFallbackCasters(renderer,origin,staged,limit-out.size());
                    }))return false;
            out.insert(out.end(),staged.begin(),staged.end());return true;
        }catch(const std::exception&){return false;}
    }

    // Refresh the EXISTING nav::Mesh only where newly published collision
    // tiles differ. The caller owns the walkability/water/obstacle snapshot
    // used by EarthworksNavSource. We intentionally DO NOT consume dirty
    // records here: Horizon/foliage and external navmesh listeners must see
    // the same revision via takeTerrainDirty() after all refreshes succeed.
    bool refreshNavMesh(nav::Mesh& mesh,
                        const EarthworksNavSource& source,
                        std::string* error=nullptr) const {
        if(!surfaceGroupReady()){
            if(error)*error="TerraWeave surface group is not fully published";
            return false;
        }
        std::vector<RectCm> dirty;
        for(const auto& change:retiredDirty_)dirty.push_back(change.bounds);
        for(const auto& [cell,resident]:residents_){
            (void)cell;
            for(const auto& change:resident.pendingDirty())
                dirty.push_back(change.bounds);
        }
        if(dirty.empty())return true;
        if(heightOverlay_){
            // Same frozen continuous offset field at nav column centres.
            // As with baseline Earthworks navigation, this samples height,
            // not exact triangle contacts; physical collision is separate.
            return refreshEarthworksNav(mesh,source.withHeightOffset(heightOverlay_),dirty,error);
        }
        if(!surfaceEpoch_)return refreshEarthworksNav(mesh,source,dirty,error);
        if(!pending_.empty()){
            if(error)*error="TerraWeave surface topology is not fully published";
            return false;
        }
        const auto cfg=source.config();
        // Only published tile footprints participate. A solid or rejected
        // shaft must not create an invented surface nav exclusion.
        auto cutAware=source.withAdditionalBlocked([this,cfg](int32_t x,int32_t z){
            const int64_t ax=cfg.originXcm+int64_t(x)*cfg.cellCm;
            const int64_t az=cfg.originZcm+int64_t(z)*cfg.cellCm;
            const int64_t bx=ax+cfg.cellCm,bz=az+cfg.cellCm;
            const int64_t span=int64_t(cellSizeMetres_)*100;
            const auto floor=[](int64_t n,int64_t d){return n/d-(n%d<0?1:0);};
            for(int64_t tz=floor(az,span);tz<=floor(bz-1,span);++tz)
                for(int64_t tx=floor(ax,span);tx<=floor(bx-1,span);++tx){
                    const auto it=residents_.find({int32_t(tx),0,int32_t(tz)});
                    if(it==residents_.end())continue;
                    for(const auto& h:it->second.surfaceHoles())
                        if(ax<h.maxX&&h.minX<bx&&az<h.maxZ&&h.minZ<bz)return true;
                }
            return false;
        });
        return refreshEarthworksNav(mesh,cutAware,dirty,error);
    }

    std::vector<TerrainPatchDirtyRegion> takeTerrainDirty(){
        std::vector<TerrainPatchDirtyRegion> out;
        out.swap(retiredDirty_);
        for(auto& [cell,resident]:residents_){
            (void)cell;
            auto changed=resident.takeDirty();
            out.insert(out.end(),changed.begin(),changed.end());
        }
        std::sort(out.begin(),out.end(),
            [](const auto& a,const auto& b){
                if(a.cell<b.cell)return true;
                if(b.cell<a.cell)return false;
                return a.sourceRevision<b.sourceRevision;
            });
        return out;
    }

    void shutdown(gfx::Device& device,world::SpatialWorld& spatial){
        for(auto& [cell,resident]:residents_){
            retire(resident.shutdown(device,spatial,colliders_));
            for(const auto& l:listeners_)if(l.retired)l.retired(cell);
        }
        if(!residents_.empty())++lumaPresentationRevision_;
        residents_.clear();
        deferred_.clear();
        grassRhi_.shutdown(device);
        // Preserve pending dirties/earthwater simulation data for reload.
    }

private:
    void submitResidentTerrain(render::Renderer3D& renderer,TerrainPatchRenderOriginCm origin,bool includeGrass)const{
        if(!surfaceGroupReady())return;
        for(const auto& [cell,patch]:residents_){(void)cell;patch.submit(renderer,origin);}
        if(includeGrass)drawGrass(renderer,origin);
    }
    template<class Visit>
    bool visitClipmapFallback(std::span<const world::Cell> suppressed,uint64_t revision,
            bool allowCertifiedSurfaceGroup,Visit&& visit)const{
        if(!canSuppressClipmapPresentation(suppressed,revision,allowCertifiedSurfaceGroup))return false;
        for(const auto& [cell,patch]:residents_)
            if(!std::binary_search(suppressed.begin(),suppressed.end(),cell)&&!visit(patch))return false;
        return true;
    }
    std::vector<PatchListener> listeners_;

    // Undelivered dirty records of an unloaded tile stay visible to
    // listeners until takeTerrainDirty(); coalesced per tile rectangle.
    void retire(std::vector<TerrainPatchDirtyRegion> regions){
        for(const auto& region:regions){
            auto same=std::find_if(retiredDirty_.begin(),retiredDirty_.end(),
                [&](const TerrainPatchDirtyRegion& d){
                    return d.cell==region.cell &&
                           d.bounds.minX==region.bounds.minX &&
                           d.bounds.minZ==region.bounds.minZ &&
                           d.bounds.maxX==region.bounds.maxX &&
                           d.bounds.maxZ==region.bounds.maxZ;
                });
            if(same==retiredDirty_.end())retiredDirty_.push_back(region);
            else if(region.surfaceEpoch>same->surfaceEpoch){
                // A new derived epoch may be a rollback to older soil.
                // Keep the actual pair instead of mixing two timelines.
                same->sourceRevision=region.sourceRevision;
                same->surfaceEpoch=region.surfaceEpoch;
            }else if(region.surfaceEpoch==same->surfaceEpoch)
                same->sourceRevision=std::max(same->sourceRevision,region.sourceRevision);
        }
    }
    void schedule(const EarthworkChange& change){
        if(change.vertices.empty())return;
        // Edits to nonresident cells stay authoritative in Earthworks;
        // they are baked on-demand when the tile becomes simulation-pinned.
        // Only currently resident tiles need a queued rebuild. This avoids
        // scanning thousands of unloaded world cells during a large river
        // flood or a sparse set of far-apart NEREID bank probes.
        const int64_t pad=earth_.spacingCm();
        const int64_t x0=std::max<int64_t>(
            -kWorldLimitCm,change.dirty.minX-pad);
        const int64_t x1=std::min<int64_t>(
            kWorldLimitCm,change.dirty.maxX+pad);
        const int64_t z0=std::max<int64_t>(
            -kWorldLimitCm,change.dirty.minZ-pad);
        const int64_t z1=std::min<int64_t>(
            kWorldLimitCm,change.dirty.maxZ+pad);
        const int64_t span=int64_t(cellSizeMetres_)*100;
        auto next=pending_;
        for(const auto& [tile,resident]:residents_) {
            (void)resident;
            const int64_t tx=int64_t(tile.x)*span;
            const int64_t tz=int64_t(tile.z)*span;
            if(tx<x1 && tx+span>x0 &&
               tz<z1 && tz+span>z0)
                next.insert_or_assign(tile,change.revision);
        }
        pending_.swap(next);
    }

    mutable std::map<world::Cell,std::pair<int32_t,int32_t>> sunVsmHeightCache_;
    mutable uint64_t sunVsmCachedMutation_=0;
    mutable size_t sunVsmManifestHeightSamples_=0;
    EarthworksLayer& earth_;
    RootSupportRegistry* roots_=nullptr;
    GrassCoverRegistry* grass_=nullptr;
    NereidEarthworksBridge water_;
    int32_t cellSizeMetres_=256;
    uint32_t resolution_=33;
    bool retainLumaCasterGeometry_=false;
    SurfaceTransform surfaceTransform_;
    HeightOverlay heightOverlay_;
    bool heightOverlaySnow_=false;
    std::shared_ptr<const SnowRefinementPlan> snowRefinement_;
    std::function<bool()> heightOverlayExclusive_;
    std::set<world::Cell> surfaceGroupCells_;
    std::function<bool()> surfaceGroupExclusive_;
    uint64_t surfaceGroupSoilRevision_=0;
    uint64_t surfaceEpoch_=0;
    uint64_t lumaPresentationRevision_=1;
    TerrainCollisionPublisher colliders_;
    GrassPatchRenderer grassRhi_{};
    std::map<world::Cell,TerrainPatchResident> residents_;
    std::map<world::Cell,uint64_t> pending_;
    // Resident tiles whose queued rebuild was abandoned while not needed.
    std::map<world::Cell,uint64_t> deferred_;
    std::vector<TerrainPatchDirtyRegion> retiredDirty_;
};

} // namespace aiverse::terraweave
