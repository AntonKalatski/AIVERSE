#pragma once
#include "StrataSpatialBatchMask.h"
#include "StrataSpatialIndirectProbe.h"
#include "engine/spatial/MortonBatchWorkload.h"
#include "engine/spatial/MortonBatchTrialBudget.h"
#include <chrono>

namespace aiverse::render::strata {

// Explicit isolated benchmark, never returns a drawable packet. A sample
// covers the complete group, including mask preparation and EVERY ordinal.
// Readbacks and CPU oracle comparison are outside the timed interval.
// No calibration from software GPU, partial/mixed encode, invalid readback
// or a different source/policy. Dynamic workload classes share cost only;
// each completed trial is checked against its own immutable exact capture.
// CPU+GPU is a cost proxy, not frame FPS.
class StrataSpatialBatchCalibration {
public:
    using Route=spatial::MortonCostRoute;
    using Clock=std::chrono::steady_clock;
    explicit StrataSpatialBatchCalibration(SpatialSnapshotGpuLimits limits):batch_(limits){}
    StrataSpatialBatchCalibration(const StrataSpatialBatchCalibration&)=delete;
    StrataSpatialBatchCalibration& operator=(const StrataSpatialBatchCalibration&)=delete;

    // Explicit dynamic workload mode: timing classes may survive motion.
    // Correctness always uses the exact per-trial snapshot, never a class.
    void setDynamicWorkloads(gfx::Device& d,bool enabled){
        if((device_&&device_!=&d)||dynamic_==enabled)return;
        resetEvidence(d);batch_.invalidate();identity_={};dynamic_=enabled;
    }

    // Call once per frame outside render/compute encoders. Alternates the
    // complete ordinary and guarded spatial group on accepted trials.
    // The host chooses an isolated calibration frame (not live render).
    bool step(gfx::Device& d,const GpuMetadataScene& owner,const std::string& key,
        const Model& model,const ModelAsset& asset,const std::vector<GpuSceneInstance>& instances,
        const GpuPassConfig& pass,uint64_t scene,uint64_t sourceEpoch){
        const auto frame=d.frameSerial(),fence=d.gpuSubmissionFence();
        if((device_&&device_!=&d)||!frame||frame<=lastFrame_||!fence||
           d.info().backend!=gfx::Backend::Vulkan||
           d.info().executionKind!=gfx::GpuExecutionKind::Physical||
           !d.gpuHealthy()||!d.canUpdateSharedBuffers()||!scene||!sourceEpoch||
           instances.size()<2||instances.size()>16||pass.maxOutputClusters>2048||
           !asset.sourceSeamsCertified||asset.primitives.size()!=1||
           !asset.primitives[0].geometry.seamCertified)return false;
        PreparedSpatialSnapshot snapshot;
        if(!prepareSpatialSnapshot(owner,key,model,asset,instances,pass,frame,snapshot))return false;
        spatial::MortonBatchWorkload workload;
        if(!classify(snapshot,pass,workload))return false;
        if(!matches(owner,key,model,asset,instances,pass,scene,sourceEpoch)){
            resetEvidence(d);batch_.invalidate();
            identity_=snapshot;pass_=pass;scene_=scene;sourceEpoch_=sourceEpoch;
            materialRevision_=model.materialRevision;
        }
        device_=&d;
        poll(d,asset);
        if(pending_||!d.gpuHealthy())return false;
        auto* entry=bank_.prepare(workload,frame,true);
        if(!entry)return false;
        activeWorkload_=workload;
        const auto slot=frame%legacyFences_.size();
        if(!spatial::mortonSnapshotFenceReady(legacyFences_[slot],d.gpuCompletedFence()))return false;
        auto& router=d.gpuScopeTimingRouter();
        const auto start=Clock::now();
        const uint64_t tag=router.begin(d);
        if(!tag)return false;
        lastFrame_=frame;
        const bool spatialTrial=entry->nextSpatial;
        // RAII ends and cancels any abandoned scope on exception.
        struct Scope {
            StrataSpatialBatchCalibration& self;gfx::Device& d;
            uint64_t tag;bool open=true,retain=false;
            ~Scope(){
                if(open)d.endGpuScope();
                if(!retain){
                    d.gpuScopeTimingRouter().cancel(tag);
                    self.resetEvidence(d);self.batch_.invalidate();
                }
            }
            void end(){if(open){d.endGpuScope();open=false;}}
        } scope{*this,d,tag};
        GpuMetadataScene::IndexBinding binding;
        if(!owner.indexBinding(key,model,binding))return false;
        const auto metadata=identity_.metadata;
        if(spatialTrial&&!batch_.prepare(d,owner,key,model,asset,instances,pass,scene,sourceEpoch,true))
            return false;
        Route route=Route::Legacy;
        if(spatialTrial&&!spatial::mortonCostRoute(batch_.maintenanceRoute(),route))return false;
        if(!spatialTrial)legacyFences_[slot]=fence;
        std::vector<GpuSelectionSubmission> submissions(instances.size());
        std::vector<GpuPassConfig> guarded(instances.size());
        for(uint32_t i=0;i<instances.size();++i){
            bool ok=false;
            if(spatialTrial){
                ok=batch_.dispatchGuardedProbeOrdinal(d,owner,key,model,asset,i,
                    instances[i],pass,guarded[i],submissions[i]);
            }else{
                VulkanIndirectContract contract;
                ok=prepareVulkanIndirectContract(d,model,asset,binding,pass,false,contract,guarded[i])&&
                    !guarded[i].maxRasterIndexCount&&
                    legacy_.dispatch(d,metadata,{instances[i]},guarded[i],frame,submissions[i])&&
                    validateVulkanIndirectSubmission(d,model,contract,submissions[i]);
            }
            if(!ok||!submissions[i].valid()||
               submissions[i].spatialPrefilterApplied!=spatialTrial||
               (spatialTrial&&(submissions[i].indirect.valid()||
                submissions[i].spatialMaintenance!=batch_.maintenanceRoute())))return false;
        }
        scope.end();
        const double cpu=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        if(!d.gpuHealthy()||d.gpuSubmissionFence()!=fence||d.frameSerial()!=frame)return false;
        auto reads=std::make_shared<Reads>();
        reads->items.resize(instances.size());
        // Outside the timed interval. Each readback retains only bounded
        // shared state, not the scene, model, selector or this adapter.
        for(uint32_t i=0;i<submissions.size();++i){
            auto selected=[reads,i](GpuSelectionReadback r){
                reads->items[i].selection=std::move(r);reads->items[i].selected=true;
            };
            auto bytes=[reads,i](std::vector<uint8_t> v){
                reads->items[i].commands=std::move(v);reads->items[i].bytesReady=true;
            };
            const bool a=spatialTrial?batch_.requestReadback(d,submissions[i],selected):
                legacy_.requestReadback(d,submissions[i],selected);
            const bool b=spatialTrial?batch_.requestGuardedProbeBytes(d,submissions[i],bytes):
                d.readBufferAsync(submissions[i].indirect,
                    size_t(submissions[i].capacity)*sizeof(gfx::DrawIndexedIndirectCommand),bytes);
            if(!a||!b)return false;
        }
        pending_=std::move(reads);guarded_=std::move(guarded);
        trialSnapshot_=std::move(snapshot);trialPass_=pass;pendingWorkload_=workload;
        pendingTag_=tag;pendingFence_=fence;pendingFrame_=frame;pendingCpu_=cpu;
        pendingRoute_=route;firstIndex_=binding.firstIndex;
        scope.retain=true;entry->nextSpatial=!spatialTrial;return true;
    }

    enum class AutoResult : uint8_t { Refused, Waiting, Polled, Scheduled, BudgetDenied, DeviceBudgetDenied };
    // Called at a frame boundary before ordinary draw selection. One pending
    // trial, no synchronous wait, no drawable result. A logical budget is
    // admission only: actual CPU/GPU milliseconds are not hard bounded.
    AutoResult automaticTick(gfx::Device& d,const GpuMetadataScene& owner,const std::string& key,
        const Model& model,const ModelAsset& asset,const std::vector<GpuSceneInstance>& instances,
        const GpuPassConfig& pass,uint64_t scene,uint64_t sourceEpoch,
        const spatial::MortonBatchTrialLimits& limits={}){
        const auto frame=d.frameSerial();
        if((device_&&device_!=&d)||!frame||frame<=lastAutoFrame_||
           !d.gpuHealthy()||!d.canUpdateSharedBuffers()||!d.gpuSubmissionFence()||
           d.info().backend!=gfx::Backend::Vulkan||
           d.info().executionKind!=gfx::GpuExecutionKind::Physical||
           !scene||!sourceEpoch||!limits.valid()||asset.primitives.size()!=1)
            return AutoResult::Refused;
        lastAutoFrame_=frame;
        if(pending_){
            if(matches(owner,key,model,asset,instances,pass,scene,sourceEpoch)){
                poll(d,asset);
                return pending_?AutoResult::Waiting:AutoResult::Polled;
            }
            // Never drop a live outstanding trial just to issue another.
            if(!spatial::mortonSnapshotFenceReady(pendingFence_,d.gpuCompletedFence()))
                return AutoResult::Waiting;
            resetEvidence(d);batch_.invalidate();
            return AutoResult::Polled;
        }
        // A failed attempt consumes a reservation too; do not retry an
        // unsupported timer/encoder or allocate repeatedly in the same frame.
        const auto& geometry=asset.primitives[0].geometry;
        // Allow for the verified-negative root precheck as well as the
        // subsequent traversal. Source staging certifies disjoint trees.
        const uint64_t nodes=geometry.nodes.size(),roots=geometry.roots.size();
        // Local limits may be stricter than the fixed shared device cap.
        // Commit local cadence only if the device accepted the reservation.
        auto proposed=autoBudget_;
        if(instances.size()>16||nodes>UINT64_MAX-roots||
           !proposed.reserve(frame,uint32_t(instances.size()),nodes+roots,
            pass.maxOutputClusters,limits))
            return AutoResult::BudgetDenied;
        const uint64_t count=instances.size();
        if(nodes+roots>gfx::GpuBackgroundWorkBudget::kMaxLogicalWork/count)
            return AutoResult::BudgetDenied;
        const uint64_t readback=count*(sizeof(GpuSelectionCounters)+
            uint64_t(pass.maxOutputClusters)*(sizeof(GpuSelectedCluster)+
                sizeof(gfx::DrawIndexedIndirectCommand)));
        if(d.gpuBackgroundWorkBudget().reserve(frame,d.gpuSubmissionFence(),
            d.gpuCompletedFence(),count*(nodes+roots),readback)!=
                gfx::GpuBackgroundWorkBudget::Result::Accepted)
            return AutoResult::DeviceBudgetDenied;
        autoBudget_=proposed;
        return step(d,owner,key,model,asset,instances,pass,scene,sourceEpoch)?
            AutoResult::Scheduled:AutoResult::Refused;
    }

    // Only a calibrated exact group (or an explicitly enabled comparable
    // cost class) and measured maintenance route can admit production.
    // Caller must still provide independent selection/raster gates.
    bool prefer(gfx::Device& d,const GpuMetadataScene& owner,const std::string& key,
        const Model& model,const ModelAsset& asset,const std::vector<GpuSceneInstance>& instances,
        const GpuPassConfig& pass,uint64_t scene,uint64_t sourceEpoch,
        spatial::MortonSnapshotRoute predicted){
        Route route=Route::Legacy;
        if(device_!=&d||!d.gpuHealthy()||d.frameSerial()<lastFrame_||
           d.info().executionKind!=gfx::GpuExecutionKind::Physical||
           !matches(owner,key,model,asset,instances,pass,scene,sourceEpoch)||
           !spatial::mortonCostRoute(predicted,route))return false;
        if(!dynamic_){
            auto* entry=bank_.prepare(activeWorkload_,d.frameSerial(),false);
            return entry&&entry->policy.prefer(route,true,true);
        }
        PreparedSpatialSnapshot snapshot;
        spatial::MortonBatchWorkload workload;
        if(!prepareSpatialSnapshot(owner,key,model,asset,instances,pass,d.frameSerial(),snapshot)||
           !classify(snapshot,pass,workload))return false;
        auto* entry=bank_.prepare(workload,d.frameSerial(),false);
        return entry&&entry->policy.prefer(route,true,true);
    }
    // Poll-only completion lets a host stop scheduling trials while still
    // consuming the last accepted sample. Identity must remain live.
    bool pollCompleted(gfx::Device& d,const GpuMetadataScene& owner,const std::string& key,
        const Model& model,const ModelAsset& asset,const std::vector<GpuSceneInstance>& instances,
        const GpuPassConfig& pass,uint64_t scene,uint64_t sourceEpoch){
        if(device_!=&d||!d.gpuHealthy()||
           !matches(owner,key,model,asset,instances,pass,scene,sourceEpoch))return false;
        poll(d,asset);return !pending_;
    }
    spatial::MortonRouteEstimate estimate(Route route){
        auto* e=bank_.find(activeWorkload_);return e?e->policy.estimate(route):spatial::MortonRouteEstimate{};
    }
    // Current-workload evidence lookup, without scheduling or inserting a class.
    // A changed source/policy/roster or unmeasured class returns empty.
    spatial::MortonRouteEstimate estimateFor(gfx::Device& d,const GpuMetadataScene& owner,
        const std::string& key,const Model& model,const ModelAsset& asset,
        const std::vector<GpuSceneInstance>& instances,const GpuPassConfig& pass,
        uint64_t scene,uint64_t sourceEpoch,Route route){
        if(device_!=&d||!d.gpuHealthy()||d.frameSerial()<lastFrame_||
           !matches(owner,key,model,asset,instances,pass,scene,sourceEpoch))return {};
        spatial::MortonBatchWorkload workload=activeWorkload_;
        if(dynamic_){
            PreparedSpatialSnapshot snapshot;
            if(!prepareSpatialSnapshot(owner,key,model,asset,instances,pass,d.frameSerial(),snapshot)||
               !classify(snapshot,pass,workload))return {};
        }
        auto* e=bank_.prepare(workload,d.frameSerial(),false);
        return e?e->policy.estimate(route):spatial::MortonRouteEstimate{};
    }
    bool pending()const{return bool(pending_);}
    bool shutdown(gfx::Device& d){
        if(device_&&device_!=&d)return false;
        for(auto f:legacyFences_)
            if(!spatial::mortonSnapshotFenceReady(f,d.gpuCompletedFence()))return false;
        if(!batch_.shutdown(d))return false;
        resetEvidence(d);legacy_.shutdown(d);legacyFences_={};
        identity_={};pass_={};device_=nullptr;lastFrame_=scene_=sourceEpoch_=materialRevision_=0;
        autoBudget_.reset();lastAutoFrame_=0;
        return true;
    }
private:
    struct Item{GpuSelectionReadback selection;std::vector<uint8_t> commands;bool selected=false,bytesReady=false;};
    struct Reads{std::vector<Item> items;};
    bool matches(const GpuMetadataScene& owner,const std::string& key,const Model& model,
        const ModelAsset& asset,const std::vector<GpuSceneInstance>& instances,
        const GpuPassConfig& pass,uint64_t scene,uint64_t sourceEpoch)const{
        auto comparablePass=pass;
        if(dynamic_)comparablePass.viewProjection=pass_.viewProjection;
        if(dynamic_){
            if(identity_.instances.size()!=instances.size())return false;
            for(size_t i=0;i<instances.size();++i){
                const auto& a=identity_.instances[i];const auto& b=instances[i];
                if(a.instanceToken!=b.instanceToken||a.primitiveIndex!=b.primitiveIndex||
                   a.enabled!=b.enabled||a.reserved!=b.reserved)return false;
            }
        }
        return identity_.owner==&owner&&identity_.model==&model&&identity_.asset==&asset&&
            identity_.sourceKey==key&&identity_.sourceRevision==model.geometryRevision&&
            materialRevision_==model.materialRevision&&scene_==scene&&sourceEpoch_==sourceEpoch&&
            identity_.metadata.valid()&&identity_.metadata==owner.findCasterMetadata(key,model,asset)&&
            sameSpatialParityPass(pass_,comparablePass)&&
            (dynamic_||sameSpatialParityInstances(identity_.instances,instances));
    }
    bool classify(const PreparedSpatialSnapshot& snapshot,const GpuPassConfig& pass,
        spatial::MortonBatchWorkload& workload)const{
        if(!dynamic_){
            workload={};workload.count=uint32_t(snapshot.instances.size());
            workload.footprint[0]=workload.count;return workload.valid();
        }
        return spatial::classifyMortonBatchWorkload(snapshot.bounds,snapshot.query,
            snapshot.viewProjection,uint32_t(pass.width),uint32_t(pass.height),workload);
    }
    void poll(gfx::Device& d,const ModelAsset& asset){
        if(!pending_)return;
        const auto frame=d.frameSerial();
        if(frame<pendingFrame_||frame-pendingFrame_>128){resetEvidence(d);batch_.invalidate();return;}
        if(!spatial::mortonSnapshotFenceReady(pendingFence_,d.gpuCompletedFence()))return;
        for(const auto& item:pending_->items)if(!item.selected||!item.bytesReady)return;
        auto& router=d.gpuScopeTimingRouter();router.poll(d);
        const auto sample=router.take(pendingTag_);
        if(!sample)return;
        bool valid=sample->valid;
        for(size_t i=0;valid&&i<pending_->items.size();++i){
            const auto& item=pending_->items[i];
            valid=compareGpuSelection(asset,{trialSnapshot_.instances[i]},trialPass_,firstIndex_,item.selection)&&
                validateSpatialIndirectBytes(item.commands,item.selection,guarded_[i]);
        }
        auto* entry=bank_.prepare(pendingWorkload_,frame,false);
        if(valid)valid=entry&&entry->policy.record(bank_.timingKey(pendingWorkload_),
            pendingRoute_,pendingFrame_,pendingCpu_,sample->milliseconds,
            spatial::SpatialMeasurement::PhysicalGpuCompleted);
        if(!valid){resetEvidence(d);batch_.invalidate();return;}
        pending_.reset();guarded_.clear();trialSnapshot_={};trialPass_={};
        pendingWorkload_={};pendingTag_=pendingFence_=pendingFrame_=0;
    }
    void resetEvidence(gfx::Device& d){
        if(pendingTag_)d.gpuScopeTimingRouter().cancel(pendingTag_);
        pending_.reset();guarded_.clear();pendingTag_=pendingFence_=pendingFrame_=0;
        trialSnapshot_={};trialPass_={};pendingWorkload_={};activeWorkload_={};bank_.reset();
    }
    gfx::Device* device_=nullptr;
    uint64_t lastFrame_=0,scene_=0,sourceEpoch_=0,materialRevision_=0;
    PreparedSpatialSnapshot identity_{};
    GpuPassConfig pass_{};
    bool dynamic_=false;
    spatial::MortonBatchTrialBudget autoBudget_;
    uint64_t lastAutoFrame_=0;
    spatial::MortonBatchCostBank bank_;
    spatial::MortonBatchWorkload activeWorkload_{},pendingWorkload_{};
    PreparedSpatialSnapshot trialSnapshot_{};
    GpuPassConfig trialPass_{};
    std::shared_ptr<Reads> pending_;
    std::vector<GpuPassConfig> guarded_;
    uint64_t pendingTag_=0,pendingFence_=0,pendingFrame_=0;
    double pendingCpu_=0;
    uint32_t firstIndex_=0;
    Route pendingRoute_=Route::Legacy;
    std::array<uint64_t,3> legacyFences_{};
    StrataSpatialBatchMask batch_;
    GpuClusterCulling legacy_;
};

} // namespace aiverse::render::strata
