#pragma once
#include "StrataSpatialRouteTiming.h"
#include "StrataSpatialParity.h"

namespace aiverse::render::strata {

// Explicit diagnostic-only host adapter. At most one request per frame;
// all selected ranges remain diagnostic, including the legacy baseline.
// Workload key/epoch and independent native parity certification are
// supplied by the host. This is not a Renderer3D production draw route.
class StrataSpatialAdaptive {
public:
    explicit StrataSpatialAdaptive(SpatialSnapshotGpuLimits limits):spatial_(limits){}
    StrataSpatialAdaptive(const StrataSpatialAdaptive&)=delete;
    StrataSpatialAdaptive& operator=(const StrataSpatialAdaptive&)=delete;
    using Route=spatial::MortonCostRoute;
    bool dispatch(gfx::Device& d,const GpuMetadataScene& owner,
        const std::string& key,const Model& model,const ModelAsset& asset,
        const std::vector<GpuSceneInstance>& instances,const GpuPassConfig& pass,
        uint64_t scene,uint64_t sourceEpoch,const spatial::MortonTimingKey& timingKey,
        bool parityCertified,bool allowTrials,GpuSelectionSubmission& out) {
        out={};
        const auto frame=d.frameSerial(),fence=d.gpuSubmissionFence();
        if(pendingParity_||(device_&&device_!=&d)||!frame||frame<=lastFrame_||!fence||
            !d.canUpdateSharedBuffers()||instances.empty()||instances.size()>4096||
            !pass.frustumCull||pass.hysteresisFraction!=0.f||pass.gpuFallbackEnabled||
            pass.maxRasterIndexCount||!pass.maxOutputClusters||pass.maxOutputClusters>2048)
            return false;
        if(!d.gpuHealthy()){invalidate(d);return false;}
        const auto metadata=owner.findCasterMetadata(key,model,asset);
        if(!metadata.valid())return false;
        device_=&d;lastFrame_=frame;
        if(!(timingKey==key_)||scene!=scene_||sourceEpoch!=sourceEpoch_||
           metadata!=metadata_||model.geometryRevision!=revision_){
            timing_.reset(d);lastTrial_=lastBaseline_=0;
            key_=timingKey;scene_=scene;sourceEpoch_=sourceEpoch;
            metadata_=metadata;revision_=model.geometryRevision;
        }
        // Historical A/B evidence is an additional gate, not a substitute
        // for independent backend acceptance. Only an exact captured input
        // may authorize an ordinary adaptive diagnostic selection.
        parityCertified=parityCertified&&hasExactParity(d,owner,key,model,asset,
            instances,pass,scene,sourceEpoch);
        const bool measured=timingKey.count==instances.size()&&timing_.prepare(d,timingKey,frame);
        const auto baseline=timing_.estimate(Route::Legacy);
        const bool baselineDue=!lastBaseline_||frame-lastBaseline_>=8||baseline.samples<3;
        bool preferred=false;
        if(measured&&parityCertified)
            for(auto r:{Route::Rebuild,Route::FullRefit,Route::DirtyRefit,Route::Reuse})
                preferred=timing_.prefer(r,true,true)||preferred;
        const bool trial=measured&&parityCertified&&allowTrials&&!baselineDue&&
            (!lastTrial_||frame-lastTrial_>=8);
        if(measured&&parityCertified&&!baselineDue&&(preferred||trial)&&timing_.begin(d)){
            if(trial)lastTrial_=frame;
            const auto gate=[&](spatial::MortonSnapshotRoute predicted){
                Route route=Route::Legacy;
                return predicted==evidence_.route&&spatial::mortonCostRoute(predicted,route)&&
                    (trial||timing_.prefer(route,parityCertified,true));
            };
            const bool ok=spatial_.dispatch(d,owner,key,model,asset,instances,pass,
                scene,sourceEpoch,parityCertified,out,gate);
            timing_.finishSpatial(d,out,ok);
            if(ok)return true;
            evidence_={};timing_.reset(d);spatial_.invalidate();lastTrial_=lastBaseline_=0;
            // Do not label a mixed failed spatial + legacy attempt as a
            // clean baseline sample. Any submitted spatial work stays leased.
            out={};
            if(!d.gpuHealthy()){invalidate(d);return false;}
            return legacy(d,metadata,instances,pass,out);
        }
        // Baseline samples must not include failed spatial work. If the
        // timer refuses, still issue the ordinary diagnostic path.
        const bool timed=measured&&timing_.begin(d);
        const bool ok=legacy(d,metadata,instances,pass,out);
        if(timed)timing_.finish(d,Route::Legacy,ok);
        if(ok)lastBaseline_=frame;
        return ok;
    }
    // Explicit isolated A/B validation trial. Both selectors use the same
    // immutable staged source, roster and pass; no draw handles leave here.
    // It may run without prior backend parity precisely because it is a
    // diagnostic probe. No timing evidence from this mixed frame is recorded.
    bool beginParityProbe(gfx::Device& d,const GpuMetadataScene& owner,
        const std::string& key,const Model& model,const ModelAsset& asset,
        const std::vector<GpuSceneInstance>& instances,const GpuPassConfig& pass,
        uint64_t scene,uint64_t sourceEpoch) {
        const auto frame=d.frameSerial(),fence=d.gpuSubmissionFence();
        if(pendingParity_||(device_&&device_!=&d)||!frame||frame<=lastFrame_||
            !fence||!d.gpuHealthy()||!d.canUpdateSharedBuffers()||!scene||!sourceEpoch)
            return false;
        evidence_={}; // new trial supersedes prior evidence, including on refusal
        PreparedSpatialSnapshot packet;
        if(!prepareSpatialSnapshot(owner,key,model,asset,instances,pass,frame,packet)||
           pass.maxOutputClusters>2048)return false;
        GpuMetadataScene::IndexBinding binding;
        if(!owner.indexBinding(key,model,binding))return false;
        device_=&d;lastFrame_=frame;
        parityReport_={};parityReport_.status=SpatialParityStatus::Refused;
        parityReport_.frame=frame;parityReport_.fence=fence;parityReport_.scene=scene;
        parityReport_.sourceEpoch=sourceEpoch;parityReport_.sourceRevision=model.geometryRevision;
        parityReport_.sourceKey=key;parityReport_.pass=pass;
        parityReport_.instanceCount=uint32_t(instances.size());
        GpuSelectionSubmission baseline,filtered;
        if(!legacy(d,packet.metadata,instances,pass,baseline)||
           !spatial_.dispatch(d,owner,key,model,asset,instances,pass,scene,sourceEpoch,true,filtered)||
           !baseline.valid()||!filtered.valid()||!filtered.spatialPrefilterApplied||
           filtered.indirect.valid()){
            timing_.reset(d);spatial_.invalidate();lastTrial_=lastBaseline_=0;
            return false;
        }
        auto state=std::make_shared<SpatialParityReadbacks>();
        const bool a=legacy_.requestReadback(d,baseline,[state](GpuSelectionReadback r){
            state->legacy=std::move(r);state->legacyReady=true;
        });
        const bool b=spatial_.requestReadback(d,filtered,[state](GpuSelectionReadback r){
            state->filtered=std::move(r);state->filteredReady=true;
        });
        if(!a||!b){
            timing_.reset(d);spatial_.invalidate();lastTrial_=lastBaseline_=0;
            return false;
        }
        parityReport_.status=SpatialParityStatus::Pending;
        parityReport_.route=filtered.spatialMaintenance;
        parityPacket_=std::move(packet);parityPass_=pass;
        parityFirstIndex_=binding.firstIndex;parityMaterialRevision_=model.materialRevision;
        pendingParity_=std::move(state);
        return true;
    }

    // Poll using a live source supplied by the scene owner. The CPU oracle
    // compares the original captured roster and pass, not today's camera.
    // A match is historical exact-submission evidence only.
    SpatialParityReport pollParityProbe(gfx::Device& d,const GpuMetadataScene& owner,
        const std::string& key,const Model& model,const ModelAsset& asset,
        uint64_t scene,uint64_t sourceEpoch) {
        if(device_!=&d)return {};
        if(!pendingParity_){
            if(parityReport_.sourceKey!=key||parityReport_.scene!=scene||
               parityReport_.sourceEpoch!=sourceEpoch||
               parityReport_.sourceRevision!=model.geometryRevision)return {};
            return parityReport_; // historical observation, never admission
        }
        const auto frame=d.frameSerial();
        GpuMetadataScene::IndexBinding binding;
        if(!d.gpuHealthy()||frame<parityReport_.frame||frame-parityReport_.frame>128||
           scene!=parityReport_.scene||sourceEpoch!=parityReport_.sourceEpoch||
           parityPacket_.owner!=&owner||parityPacket_.model!=&model||
           parityPacket_.asset!=&asset||parityPacket_.sourceKey!=key||
           model.geometryRevision!=parityReport_.sourceRevision||
           model.materialRevision!=parityMaterialRevision_||
           parityPacket_.metadata!=owner.findCasterMetadata(key,model,asset)||
           !owner.indexBinding(key,model,binding)||binding.firstIndex!=parityFirstIndex_){
            parityReport_.status=SpatialParityStatus::Expired;
            clearParityProbe();
            timing_.reset(d);spatial_.invalidate();lastTrial_=lastBaseline_=0;
            return parityReport_;
        }
        if(!spatial::mortonSnapshotFenceReady(parityReport_.fence,d.gpuCompletedFence())||
           !pendingParity_->legacyReady||!pendingParity_->filteredReady)return parityReport_;
        const auto& a=pendingParity_->legacy;
        const auto& b=pendingParity_->filtered;
        parityReport_.legacyRanges=a.counters.produced;parityReport_.spatialRanges=b.counters.produced;
        parityReport_.legacyExamined=a.counters.examined;parityReport_.spatialExamined=b.counters.examined;
        const bool equal=equalSpatialSelection(a,b)&&
            compareGpuSelection(asset,parityPacket_.instances,parityPass_,parityFirstIndex_,a)&&
            compareGpuSelection(asset,parityPacket_.instances,parityPass_,parityFirstIndex_,b);
        parityReport_.status=equal?SpatialParityStatus::Matched:SpatialParityStatus::Mismatch;
        if(equal){
            evidence_.owner=&owner;evidence_.model=&model;evidence_.asset=&asset;
            evidence_.metadata=parityPacket_.metadata;
            evidence_.key=key;evidence_.scene=scene;evidence_.sourceEpoch=sourceEpoch;
            evidence_.geometryRevision=model.geometryRevision;
            evidence_.materialRevision=model.materialRevision;
            evidence_.firstIndex=parityFirstIndex_;
            evidence_.frame=parityReport_.frame;evidence_.fence=parityReport_.fence;
            evidence_.route=parityReport_.route;evidence_.pass=parityPass_;
            evidence_.instances=std::move(parityPacket_.instances);
        }else evidence_={};
        clearParityProbe();
        if(!equal){timing_.reset(d);spatial_.invalidate();lastTrial_=lastBaseline_=0;}
        return parityReport_;
    }
    bool parityProbePending()const{return bool(pendingParity_);}
    // Exact diagnostic evidence; not a raster or production certificate.
    bool hasExactParity(const gfx::Device& d,const GpuMetadataScene& owner,
        const std::string& key,const Model& model,const ModelAsset& asset,
        const std::vector<GpuSceneInstance>& instances,const GpuPassConfig& pass,
        uint64_t scene,uint64_t sourceEpoch)const{
        const auto& e=evidence_;
        const auto frame=d.frameSerial();
        GpuMetadataScene::IndexBinding binding;
        return device_==&d&&d.gpuHealthy()&&!pendingParity_&&e.frame&&e.fence&&
            frame>=e.frame&&frame-e.frame<=128&&
            spatial::mortonSnapshotFenceReady(e.fence,d.gpuCompletedFence())&&
            e.owner==&owner&&e.model==&model&&e.asset==&asset&&e.key==key&&
            e.scene==scene&&e.sourceEpoch==sourceEpoch&&
            e.geometryRevision==model.geometryRevision&&e.materialRevision==model.materialRevision&&
            e.metadata.valid()&&e.metadata==owner.findCasterMetadata(key,model,asset)&&
            owner.indexBinding(key,model,binding)&&binding.firstIndex==e.firstIndex&&
            e.route!=spatial::MortonSnapshotRoute::Refused&&
            sameSpatialParityPass(e.pass,pass)&&sameSpatialParityInstances(e.instances,instances);
    }

    bool requestReadback(gfx::Device& d,const GpuSelectionSubmission& s,
                         GpuSelectionReadbackFn callback){
        if(device_!=&d){if(callback)callback({});return false;}
        return s.spatialPrefilterApplied?spatial_.requestReadback(d,s,std::move(callback)):
            legacy_.requestReadback(d,s,std::move(callback));
    }
    spatial::MortonRouteEstimate estimate(Route r)const{return timing_.estimate(r);}
    void invalidate(gfx::Device& d){
        if(device_&&device_!=&d)return;
        timing_.reset(d);spatial_.invalidate();key_={};
        clearParityProbe();parityReport_={};evidence_={};
        lastTrial_=lastBaseline_=0;
    }
    bool shutdown(gfx::Device& d){
        if(device_&&device_!=&d)return false;
        for(auto fence:legacyFences_)
            if(!spatial::mortonSnapshotFenceReady(fence,d.gpuCompletedFence()))return false;
        if(!spatial_.shutdown(d))return false;
        timing_.reset(d);legacy_.shutdown(d);
        clearParityProbe();parityReport_={};evidence_={};
        legacyFences_={};device_=nullptr;lastFrame_=lastTrial_=lastBaseline_=0;
        key_={};scene_=sourceEpoch_=revision_=0;metadata_={};
        return true;
    }
private:
    struct ExactEvidence {
        const GpuMetadataScene* owner=nullptr;
        const Model* model=nullptr;
        const ModelAsset* asset=nullptr;
        gfx::BufferHandle metadata{};
        std::string key;
        uint64_t scene=0,sourceEpoch=0,geometryRevision=0,materialRevision=0,frame=0,fence=0;
        uint32_t firstIndex=0;
        spatial::MortonSnapshotRoute route=spatial::MortonSnapshotRoute::Refused;
        GpuPassConfig pass{};
        std::vector<GpuSceneInstance> instances;
    };
    ExactEvidence evidence_{};
    uint64_t parityMaterialRevision_=0;
    void clearParityProbe(){pendingParity_.reset();parityPacket_={};parityPass_={};parityFirstIndex_=0;parityMaterialRevision_=0;}
    std::shared_ptr<SpatialParityReadbacks> pendingParity_;
    PreparedSpatialSnapshot parityPacket_{};
    GpuPassConfig parityPass_{};
    SpatialParityReport parityReport_{};
    uint32_t parityFirstIndex_=0;
    bool legacy(gfx::Device& d,gfx::BufferHandle metadata,
        const std::vector<GpuSceneInstance>& instances,const GpuPassConfig& pass,
        GpuSelectionSubmission& out){
        const auto frame=d.frameSerial();
        auto& fence=legacyFences_[frame%legacyFences_.size()];
        if(!spatial::mortonSnapshotFenceReady(fence,d.gpuCompletedFence()))return false;
        fence=d.gpuSubmissionFence();
        if(!legacy_.dispatch(d,metadata,instances,pass,frame,out)){out={};return false;}
        // This adapter never hands an indirect draw candidate to the host.
        out.indirect={};
        return true;
    }
    gfx::Device* device_=nullptr;
    uint64_t lastFrame_=0,lastTrial_=0,lastBaseline_=0,scene_=0,sourceEpoch_=0,revision_=0;
    gfx::BufferHandle metadata_{};
    spatial::MortonTimingKey key_{};
    std::array<uint64_t,3> legacyFences_{};
    SpatialSnapshotGpu spatial_;
    GpuClusterCulling legacy_;
    StrataSpatialRouteTiming timing_;
};

} // namespace aiverse::render::strata
