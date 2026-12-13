#include <cstring>
#include "engine/core/HashPrimitives.h"
#include "SpectraGpuPoolWorld.h"
#include "SpectraParticleProgram.h"
#include "SpectraGpuProgram.h"
#include <algorithm>
#include <atomic>
#include <limits>
#include <cmath>
#include <set>
#include <utility>

namespace aiverse::spectra {
namespace {
std::atomic<uint64_t> nextSourceWorldEpoch{1};
bool valid(float v) {return program::number(v);}
bool valid(fx::float3 v) {return valid(v.x)&&valid(v.y)&&valid(v.z);}
bool valid(fx::float4 v) {return valid(v.x)&&valid(v.y)&&valid(v.z)&&valid(v.w);}
bool validParams(const std::array<float,8>& params) {
    for(float value:params)if(!valid(value))return false;
    return true;
}
// Multiply-free hysteresis threshold: no overflow even for SIZE_MAX.
size_t releaseBelow(size_t threshold,uint32_t percentage) {
    return (threshold/100u)*percentage+
           ((threshold%100u)*percentage)/100u;
}
} // namespace

bool GpuPoolWorld::init(gfx::Device* device, PoolWorldBudgets budgets) {
    shutdown();
    // Safety ceilings, not preallocated storage. Admission also checks bytes.
    budgets.maxGpuGroups=std::min<uint32_t>(budgets.maxGpuGroups,4096);
    budgets.maxGroupCapacity=std::clamp<uint32_t>(budgets.maxGroupCapacity,1,kGpuEmitterMaxSlots);
    budgets.maxBurstsPerFrame=std::min<uint32_t>(budgets.maxBurstsPerFrame,262144);
    budgets.maxSources=std::clamp<uint32_t>(budgets.maxSources,1,1048576);
    if(budgets.loadShedding.enabled) {
        budgets.loadShedding.recoverBelowPercent=
            std::clamp<uint32_t>(
                budgets.loadShedding.recoverBelowPercent,1u,100u);
        budgets.loadShedding.maxContinuousBurstsPerFrame=std::min(
            budgets.loadShedding.maxContinuousBurstsPerFrame,
            budgets.maxBurstsPerFrame);
        budgets.loadShedding.reserveManualBursts=std::min(
            budgets.loadShedding.reserveManualBursts,budgets.maxBurstsPerFrame);
    }
    budgets_=budgets;
    stats_.sourceCapacity=budgets_.maxSources;
    device_=device;
    if(!cpu_.init(device_,budgets_.quality)) {
        reason_="SpectraFX pooled CPU world init failed: "+cpu_.error();
        device_=nullptr;
        return false;
    }
    checkpointBudget_=budgets_.sharedCheckpointBudget
        ?budgets_.sharedCheckpointBudget
        :std::make_shared<CheckpointReadbackBudget>(budgets_.checkpointReadback);
    allocationBudget_=device_?device_->acquireGpuAllocationBudget(budgets_.sharedAllocationBudget,budgets_.maxGpuAllocationBytes):
        (budgets_.sharedAllocationBudget?budgets_.sharedAllocationBudget:std::make_shared<GpuAllocationBudget>(budgets_.maxGpuAllocationBytes));
    if(!allocationBudget_){
        reason_="SpectraFX allocation budget conflicts with canonical Device ledger";cpu_.shutdown();device_=nullptr;return false;
    }
    if(device_)sharedSdfCache_=std::make_shared<SharedSdfGpuCache>(*device_,true);
    sourceWorldEpoch_=nextSourceWorldEpoch.fetch_add(1,std::memory_order_relaxed);
    initialized_=true;
    reason_.clear();
    return true;
}

void GpuPoolWorld::shutdown() {
    // Destroy GPU resources before the caller's graphics Device.
    gpuGroups_.clear();
    resetAccepted_.clear();
    resetReport_={};
    bindings_.clear();
    dataRegistry_=nullptr;dataStats_={};
    cpuDefinitionIds_.clear();
    definitions_.clear();
    sources_.clear();freeSourceSlots_.clear();
    sourceWorldEpoch_=0;nextBindingRevision_=1;nextSourceToken_=1;
    checkpointBudget_.reset();
    sharedSdfCache_.reset();
    allocationBudget_.reset();
    cpu_.shutdown();
    device_=nullptr;
    initialized_=frameOpen_=stepped_=drawn_=groupsDirty_=false;
    nextGroupStart_=nextContinuousSource_=0;
    particlePressureLatched_=readbackPressureLatched_=false;
    stats_={};
    reason_.clear();
}

std::string GpuPoolWorld::groupKey(const fx::EffectDef& effect,
                                  const GraphRuntimeOptions& options,
                                  uint32_t capacity) {
    const std::string serialized=fx::effectToJson(effect,false).dump(-1);
    // A short identity avoids large JSON/CPU key storage. Exact sample
    // equality is checked before accepting any matching group key.
    uint64_t sdfHash=kFnv64Offset;
    if(effect.emitters.size()==1){
        const auto& sdf=effect.emitters[0].collision.staticSdf;
        const auto mix=[&](float value){uint32_t word;std::memcpy(&word,&value,sizeof(word));sdfHash=fnvMix64(sdfHash,word);};
        sdfHash=fnvMix64(sdfHash,sdf.dimension);
        mix(sdf.origin.x);mix(sdf.origin.y);mix(sdf.origin.z);mix(sdf.spacing);
        for(float value:sdf.samples)mix(value);
    }
    // Length prefix prevents ambiguous keys if authored shader graphs contain
    // textual substrings that resemble the policy suffix.
    return std::to_string(serialized.size())+":"+serialized+"|sdf="+std::to_string(sdfHash)+
        "|capacity="+std::to_string(capacity)+
        "|quality="+std::to_string(unsigned(options.quality))+
        "|vm="+std::to_string(unsigned(options.gpuProgram))+
        "|collisionEvents="+std::to_string(unsigned(options.reportCollisionEvents))+
        "|collisionChildren="+std::to_string(unsigned(options.routePoolCollisionChildren))+
        "|material="+std::to_string(unsigned(options.gpuMaterial))+
        "|indirect="+std::to_string(unsigned(options.gpuIndirect))+
        "|procedural="+std::to_string(unsigned(options.proceduralBillboards))+
        "|gpuAllocation="+std::to_string(unsigned(options.gpuOwnedAllocation))+
        "|checkpointCadence="+std::to_string(options.checkpointEveryFrames)+
        "|adaptive="+std::to_string(unsigned(options.adaptiveCheckpoint.enabled))+
        "|adaptiveMax="+std::to_string(options.adaptiveCheckpoint.maxIntervalFrames)+
        "|adaptiveRecover="+std::to_string(options.adaptiveCheckpoint.recoverAfterCompletions);
}

void GpuPoolWorld::recountBindings() {
    // Any definition change may orphan a GPU group; rescan at the next frame.
    groupsDirty_=true;
    stats_.gpuGroups=uint32_t(std::count_if(gpuGroups_.begin(),gpuGroups_.end(),
        [](const Group& group){return group.live();}));
    std::set<int> distinctCpu;
    for(const auto& [name,binding]:bindings_) {
        (void)name;
        if(!binding.gpu && binding.cpuId>=0)distinctCpu.insert(binding.cpuId);
    }
    stats_.cpuDefinitions=uint32_t(distinctCpu.size());
    // A CPU fallback definition no name binds any more (redefined with
    // different content) is freed from the shared ParticleSystem; plays read
    // the binding each time, so nothing else still holds the old id.
    for(const int id:cpuDefinitionIds_)
        if(!distinctCpu.count(id))cpu_.releaseEffect(id);
    cpuDefinitionIds_=std::move(distinctCpu);
}

bool GpuPoolWorld::defineGraph(const std::string& name,const Json& graph,
                              const Json& overrides,
                              const GraphRuntimeOptions& options) {
    if(!initialized_ || frameOpen_ || presentationBlocked()) {
        reason_="define pooled SpectraFX graph requires a healthy, unblocked presentation world";
        return false;
    }
    InstanceParameterTable named;
    DataInterfaceBindings dataBindings;
    std::vector<std::string> errors;
    if(graph.getInt("version")==2 &&
       (!loadInstanceParameterTable(graph["instanceParameters"],named,errors) ||
        !loadDataInterfaceBindings(graph["dataInterfaces"],named,dataBindings,errors))) {
        reason_=errors.empty()?"invalid GPU pool instanceParameters":errors.front();
        return false;
    }
    fx::EffectDef definition;
    if(!fx::compileSpectraGraph(graph,overrides,definition,errors,options.sdfReader)) {
        reason_=errors.empty()?"SpectraFX graph compilation failed":errors.front();
        return false;
    }
    if(!defineCompiled(name,definition,options,named,dataBindings))return false;
    // Keep bounded authoring provenance for live graph replacement. The
    // compiled definition remains the recovery authority.
    if(graph.dump(-1).size()<=16384&&overrides.dump(-1).size()<=4096){
        definitions_.at(name).authoredGraph=graph;definitions_.at(name).graphOverrides=overrides;
    }
    return true;
}

bool GpuPoolWorld::defineEffect(const std::string& name,
                               const fx::EffectDef& effect,
                               const GraphRuntimeOptions& options) {
    if(!initialized_ || frameOpen_ || presentationBlocked()) {
        reason_="define pooled SpectraFX effect requires a healthy, unblocked presentation world";
        return false;
    }
    return defineCompiled(name,effect,options,{});
}

bool GpuPoolWorld::defineCompiled(const std::string& name,
                                 const fx::EffectDef& effect,
                                 const GraphRuntimeOptions& options,
                                 const InstanceParameterTable& named,
                                 const DataInterfaceBindings& dataBindings) {
    if(name.empty()||name.size()>128) {
        reason_="SpectraFX pool effect name must be 1..128 bytes";
        return false;
    }
    GraphRuntimeOptions actual=options;
    // Never exceed the global per-group memory/quality budget even when a
    // caller requests a larger emitter allocation or higher quality tier.
    actual.capacity=std::min(options.capacity,budgets_.maxGroupCapacity);
    actual.quality=std::min(options.quality,budgets_.quality);
    // A pooled Device must use ONE limiter for all its GPU groups, including
    // groups with different checkpoint cadences.
    actual.checkpointBudget=checkpointBudget_;
    actual.allocationBudget=allocationBudget_;
    actual.sharedSdfCache=sharedSdfCache_;
    std::string collisionChild;
    const GraphGpuEligibility eligible=inspectPoolGraphGpuEligibility(effect,actual,&collisionChild);
    const bool wantsGpu=options.preference!=ComputePreference::CpuOnly;
    const bool gpuAvailable=device_&&supportsSpectraCompute(*device_,actual.gpuOwnedAllocation)&&
        actual.quality>=fx::FxQuality::Medium;
    Binding next;
    for(const auto& [paramName,definition]:named) {
        (void)paramName;
        next.defaults[definition.slot]=definition.initial;
    }
    next.named=named;
    next.dataBindings=dataBindings;
    // Preserve only authored/compiled CPU-side data so a new pool can
    // re-declare the effect after the host rebuilds gfx::Device.
    PoolRecoveryEffect remembered;
    remembered.name=name;
    remembered.effect=effect;
    remembered.options=options;
    remembered.options.checkpointBudget.reset();
    remembered.options.allocationBudget.reset();
    remembered.options.sdfReader={};
    remembered.options.sharedSdfCache.reset();
    remembered.named=named;
    remembered.defaults=next.defaults;
    remembered.dataBindings=dataBindings;
    next.usesRuntimeParams=effect.emitters.size()==1 &&
        (!effect.emitters[0].particleProgram.isNull() ||
         !effect.emitters[0].shaderGraph.isNull());

    if(wantsGpu && eligible.eligible && gpuAvailable) {
        const std::string key=groupKey(effect,actual,actual.capacity);
        for(size_t i=0;i<gpuGroups_.size();++i)
            if(gpuGroups_[i].live() && gpuGroups_[i].key==key &&
               gpuGroups_[i].particles->sameStaticSdf(eligible.gpu.staticSdf)) {
                next.gpu=true;next.gpuIndex=i;
                next.revision=nextBindingRevision_++;
                bindings_[name]=std::move(next);
                definitions_[name]=remembered;
                recountBindings();
                reason_.clear();
                return true; // share GPU storage, shader and draw for this effect
            }
        // Retired groups (orphaned by redefinition) do not count toward the
        // unique-group budget; a fully released slot is reused in place so
        // existing binding/source group indices stay stable.
        size_t liveGroups=0,freeSlot=gpuGroups_.size();
        for(size_t i=0;i<gpuGroups_.size();++i) {
            if(gpuGroups_[i].live())++liveGroups;
            else if(!gpuGroups_[i].particles && freeSlot==gpuGroups_.size())freeSlot=i;
        }
        // ComputeParticles reserves actual physical envelope before creating
        // resources. One shared owner covers active and retired allocations.
        if(liveGroups<budgets_.maxGpuGroups) {
            auto particles=std::make_unique<ComputeParticles>();
            ComputeEmitterDesc desc=eligible.gpu;
            desc.backend=ComputePreference::RequireGpu;
            desc.hostGraphSourceTokens=true; // pool source metadata, compact or expanded
            if(particles->init(device_,desc) && particles->gpuActive()) {
                next.gpu=true;next.gpuIndex=freeSlot;
                if(freeSlot==gpuGroups_.size())
                    gpuGroups_.push_back({key,std::move(particles)});
                else gpuGroups_[freeSlot]=Group{key,std::move(particles)};
                auto& created=gpuGroups_[freeSlot];
                created.collisionChild=std::move(collisionChild);
                if(!created.collisionChild.empty())created.collisionInbox=std::make_shared<GpuCollisionBatch>();
                next.revision=nextBindingRevision_++;
                bindings_[name]=std::move(next);
                definitions_[name]=remembered;
                recountBindings();
                reason_.clear();
                return true;
            }
            reason_="GPU pool group initialization failed: "+particles->reason();
        } else reason_="SpectraFX max unique GPU resource groups reached";
    } else if(wantsGpu) {
        reason_=!eligible.eligible?eligible.reason:
            "GPU compute or required quality unavailable for pooled GPU emitter";
    }

    if(options.preference==ComputePreference::RequireGpu) {
        if(reason_.empty())reason_="GPU resource group required but unsupported";
        return false; // no fallback and no false group assignment
    }

    const int id=cpu_.defineEffect(effect); // retains entire original EffectDef
    if(id<0) {
        reason_+="; shared CPU fallback rejected full effect: "+cpu_.error();
        return false;
    }
    next.cpuId=id;
    next.revision=nextBindingRevision_++;
    bindings_[name]=std::move(next);
    definitions_[name]=remembered;
    recountBindings();
    reason_.clear();
    return true;
}

bool GpuPoolWorld::setLoadShedding(PoolLoadSheddingPolicy policy) {
    if(!initialized_ || frameOpen_ ||
       (policy.enabled &&
       (policy.maxContinuousBurstsPerFrame>budgets_.maxBurstsPerFrame ||
        policy.reserveManualBursts>budgets_.maxBurstsPerFrame ||
        policy.recoverBelowPercent<1 ||
        policy.recoverBelowPercent>100))) {
        reason_="SpectraFX load policy must fit global burst budget and change between frames";
        return false;
    }
    budgets_.loadShedding=policy;
    particlePressureLatched_=readbackPressureLatched_=false;
    stats_.particlePressureLatched=false;
    stats_.readbackPressureLatched=false;
    reason_.clear();
    return true;
}

bool GpuPoolWorld::setNamedParameter(const std::string& effectName,
                                     const std::string& parameterName,float value) {
    auto it=bindings_.find(effectName);
    if(it==bindings_.end()) {
        reason_="unknown SpectraFX pool effect '"+effectName+"'";
        return false;
    }
    const auto param=it->second.named.find(parameterName);
    if(param==it->second.named.end()||
       !checkInstanceParameterValue(param->second,value)) {
        reason_="invalid or out-of-range pooled instance parameter '"+parameterName+"'";
        return false;
    }
    it->second.defaults[param->second.slot]=value;
    if(auto stored=definitions_.find(effectName);stored!=definitions_.end())
        stored->second.defaults[param->second.slot]=value;
    reason_.clear();
    return true;
}

const GpuPoolWorld::Source* GpuPoolWorld::getSource(PoolSourceId id) const {
    if(!initialized_ || !id.valid() || id.worldEpoch!=sourceWorldEpoch_ ||
       id.slot>=sources_.size())return nullptr;
    const Source& source=sources_[id.slot];
    return source.active && source.generation==id.generation?&source:nullptr;
}
GpuPoolWorld::Source* GpuPoolWorld::getSource(PoolSourceId id) {
    return const_cast<Source*>(
        static_cast<const GpuPoolWorld*>(this)->getSource(id));
}
PoolSourceId GpuPoolWorld::createSource(const std::string& effectName) {
    auto binding=bindings_.find(effectName);
    if(!initialized_ || presentationBlocked() || binding==bindings_.end()) {
        reason_="SpectraFX createSource: unready/blocked pool or unknown effect";
        return {};
    }
    if(nextSourceToken_==0) {
        reason_="SpectraFX source token counter exhausted";return {};
    }
    uint32_t slot=0;
    while(!freeSourceSlots_.empty()) {
        slot=freeSourceSlots_.back();freeSourceSlots_.pop_back();
        if(sources_[slot].exhausted ||
           sources_[slot].generation==std::numeric_limits<uint32_t>::max()) {
            sources_[slot].exhausted=true;
            continue;
        }
        Source& source=sources_[slot];
        const uint32_t generation=source.generation+1;
        source=Source{};
        source.generation=generation;
        source.active=true;
        source.effectName=effectName;
        source.bindingRevision=binding->second.revision;
        source.values=binding->second.defaults;
        source.token=nextSourceToken_++;
        source.gpu=binding->second.gpu;
        source.gpuIndex=binding->second.gpuIndex;
    if(source.gpu)source.appearance.activate();
        ++stats_.activeSources;
        reason_.clear();
        return {sourceWorldEpoch_,slot,source.generation};
    }
    if(sources_.size()>=budgets_.maxSources) {
        reason_="SpectraFX maximum active/reusable source slots exceeded";
        return {};
    }
    slot=uint32_t(sources_.size());
    sources_.push_back({});
    Source& source=sources_.back();
    source.generation=1;
    source.active=true;
    source.effectName=effectName;
    source.bindingRevision=binding->second.revision;
    source.values=binding->second.defaults;
    source.token=nextSourceToken_++;
    source.gpu=binding->second.gpu;
    source.gpuIndex=binding->second.gpuIndex;
    if(source.gpu)source.appearance.activate();
    ++stats_.activeSources;
    reason_.clear();
    return {sourceWorldEpoch_,slot,source.generation};
}
bool GpuPoolWorld::sourceBindingCurrent(PoolSourceId id) const {
    const Source* source=getSource(id);
    if(!source)return false;
    const auto binding=bindings_.find(source->effectName);
    return binding!=bindings_.end() &&
           source->bindingRevision==binding->second.revision;
}
bool GpuPoolWorld::sourceActive(PoolSourceId id) const {
    const Source* source=getSource(id);
    if(!source || source->paused)return false;
    const auto binding=bindings_.find(source->effectName);
    return binding!=bindings_.end() &&
           source->bindingRevision==binding->second.revision;
}
bool GpuPoolWorld::pauseSource(PoolSourceId id) {
    Source* source=getSource(id);
    if(!source)return false;
    source->paused=true;source->accumulatedRate=0;
    source->accumulatedDistance=0;source->lastStepPosition=source->position;
    return true;
}
bool GpuPoolWorld::resumeSource(PoolSourceId id) {
    Source* source=getSource(id);
    if(!source)return false;
    const auto binding=bindings_.find(source->effectName);
    if(binding==bindings_.end() ||
       binding->second.revision!=source->bindingRevision)return false;
    source->paused=false;return true;
}
bool GpuPoolWorld::retireSource(PoolSourceId id) {
    Source* source=getSource(id);
    if(!source)return false;
    source->active=false;source->paused=false;
    source->effectName.clear();source->bindingRevision=0;
    source->values={};source->token=0;source->cpuHandles.clear();
    source->appearance.reset();source->emitted=source->appearancePending=false;
    source->emissionConfigured=false;source->emissionOverride.reset();
    source->migrationGroup.reset();source->priorProgramGroups.clear();source->migrationStarted=false;
    source->continuous={};source->transformAttached=false;
    if(!source->exhausted)freeSourceSlots_.push_back(id.slot);
    if(stats_.activeSources>0)--stats_.activeSources;
    if(source->gpu)groupsDirty_=true;
    return true;
}
bool GpuPoolWorld::killSourceParticles(PoolSourceId id) {
    Source* source=getSource(id);
    if(!source)return false;
    if(source->gpu) {
        if(!canStopSource(id,true)||
           !gpuGroups_[source->gpuIndex].particles->killSourceParticles(source->token)||
           (source->migrationGroup&&!gpuGroups_[*source->migrationGroup].particles->killSourceParticles(source->token))||
           !std::all_of(source->priorProgramGroups.begin(),source->priorProgramGroups.end(),
               [&](size_t i){return gpuGroups_[i].particles->killSourceParticles(source->token);})) {
            reason_="SpectraFX selective GPU kill must be before the scene render pass";
            return false;
        }
    } else {
        for(const fx::FxHandle h:source->cpuHandles)cpu_.kill(h);
        source->cpuHandles.clear();
    }
    ++stats_.selectiveKillRequests;
    reason_.clear();
    return true;
}
bool GpuPoolWorld::canStopSource(PoolSourceId id,bool killLiving) const {
    const Source* source=getSource(id);
    if(!source)return false;
    if(!killLiving || !source->gpu)return true;
    const auto validGroup=[this](size_t i){
        return i<gpuGroups_.size()&&gpuGroups_[i].live()&&gpuGroups_[i].particles->gpuActive();
    };
    return device_&&device_->gpuHealthy()&&device_->canUpdateSharedBuffers()&&
           validGroup(source->gpuIndex)&&(!source->migrationGroup||validGroup(*source->migrationGroup))&&
           std::all_of(source->priorProgramGroups.begin(),source->priorProgramGroups.end(),validGroup);
}
bool GpuPoolWorld::stopSource(PoolSourceId id,bool killLiving) {
    Source* source=getSource(id);
    if(!source)return false;
    if(killLiving && !killSourceParticles(id))return false;
    source->paused=true;
    source->accumulatedRate=0;source->accumulatedDistance=0;
    source->lastStepPosition=source->position;
    return true;
}
bool GpuPoolWorld::setSourceTransform(PoolSourceId id,fx::float3 position,
                                      fx::float3 direction,fx::float4 tint) {
    Source* source=getSource(id);
    if(!source || !valid(position) || !valid(direction) || !valid(tint))return false;
    if(!source->transformAttached)source->lastStepPosition=position;
    source->position=position;source->direction=direction;source->tint=tint;
    source->transformAttached=true;
    return true;
}
bool GpuPoolWorld::detachSourceTransform(PoolSourceId id) {
    Source* source=getSource(id);
    if(!source)return false;
    source->transformAttached=false;
    source->accumulatedRate=source->accumulatedDistance=0;
    return true;
}
bool GpuPoolWorld::configureContinuous(PoolSourceId id,
                                       PoolContinuousEmission emission) {
    Source* source=getSource(id);
    if(!source || !valid(emission.burstsPerSecond) ||
       !valid(emission.metresPerBurst) || !valid(emission.lifetimeSeconds) ||
       emission.burstsPerSecond<0 || emission.burstsPerSecond>120 ||
       emission.metresPerBurst<0 || emission.metresPerBurst>1.0e5f ||
       emission.lifetimeSeconds<0 || emission.lifetimeSeconds>86400 ||
       emission.maxBurstsPerFrame<1 || emission.maxBurstsPerFrame>64)return false;
    if(source->emissionVersion==UINT64_MAX)return false;
    ++source->emissionVersion;source->emissionOverride.reset();source->emissionConfigured=true;
    source->continuous=emission;
    source->accumulatedRate=source->accumulatedDistance=source->elapsed=0;
    source->lastStepPosition=source->position;
    return true;
}
bool GpuPoolWorld::setSourceNamedParameter(
    PoolSourceId id,const std::string& name,float value) {
    Source* source=getSource(id);
    if(!source)return false;
    const auto binding=bindings_.find(source->effectName);
    if(binding==bindings_.end() ||
       binding->second.revision!=source->bindingRevision)return false;
    const auto* current=currentProgramDefinition(*source);
    const auto& named=current?current->named:binding->second.named;
    const auto param=named.find(name);
    if(param==named.end()||!checkInstanceParameterValue(param->second,value))return false;
    source->values[param->second.slot]=value;
    return true; // future emissions only; existing GPU particles not changed
}
bool GpuPoolWorld::emitSource(PoolSourceId id,fx::float3 position,
                              fx::float3 direction,fx::float4 tint) {
    if(!sourceActive(id)) {
        reason_="SpectraFX emission rejected: retired, paused or stale source";
        return false;
    }
    Source& source=sources_[id.slot];
    // The source can be reallocated only by explicit retire; no reference is
    // invalidated by burstImpl, which does not mutate the sources vector.
    const auto values=source.values;
    fx::FxHandle cpuHandle{};
    const bool emitted=burstImpl(source.effectName,position,direction,tint,
                                  &values,source.token,&cpuHandle,
                                  source.emissionOverride?&*source.emissionOverride:nullptr,source.migrationGroup);
    if(emitted&&source.gpu){source.emitted=true;if(source.migrationGroup)source.migrationStarted=true;}
    if(emitted && !source.gpu && cpuHandle.valid()) {
        // Drop handles whose instances finished (no particles left) so a
        // long-lived source does not grow to the cap and pay O(n) erases.
        if(source.cpuHandles.size()>=source.cpuHandlePruneAt) {
            auto& handles=source.cpuHandles;
            handles.erase(std::remove_if(handles.begin(),handles.end(),
                [&](fx::FxHandle h){return !cpu_.alive(h);}),handles.end());
            source.cpuHandlePruneAt=std::max<size_t>(64,handles.size()*2);
        }
        if(source.cpuHandles.size()>=65536) {
            cpu_.kill(source.cpuHandles.front()); // do not lose kill ownership
            source.cpuHandles.erase(source.cpuHandles.begin());
        }
        source.cpuHandles.push_back(cpuHandle);
    }
    return emitted;
}

bool GpuPoolWorld::burst(const std::string& effectName,fx::float3 position,
                         fx::float3 direction,fx::float4 tint,
                         const std::array<float,8>* sourceParams) {
    return burstImpl(effectName,position,direction,tint,sourceParams,0,nullptr);
}
bool GpuPoolWorld::burstImpl(const std::string& effectName,fx::float3 position,
                            fx::float3 direction,fx::float4 tint,
                            const std::array<float,8>* sourceParams,
                            uint64_t sourceToken,fx::FxHandle* cpuHandle,const fx::LiveGraphEmission* birthOverride,
                            std::optional<size_t> birthGroup) {
    const auto it=bindings_.find(effectName);
    if(!initialized_||presentationBlocked()||!frameOpen_||stepped_||
       it==bindings_.end()||
       stats_.frameBursts>=budgets_.maxBurstsPerFrame||
       !valid(position)||!valid(direction)||!valid(tint)) {
        ++stats_.rejectedBursts;
        reason_="invalid SpectraFX pool burst, missing frame/effect or frame budget reached";
        return false;
    }
    const Binding& binding=it->second;
    const PoolRecoveryEffect* successor=nullptr;
    if(birthGroup){
        if(!binding.gpu||!sourceToken||*birthGroup>=gpuGroups_.size()||
           !gpuGroups_[*birthGroup].live()||!gpuGroups_[*birthGroup].privateProgram||
           !gpuGroups_[*birthGroup].privateDefinition)return false;
        successor=&*gpuGroups_[*birthGroup].privateDefinition;
    }
    const auto& named=successor?successor->named:binding.named;
    const auto& dataBindings=successor?successor->dataBindings:binding.dataBindings;
    const bool usesRuntimeParams=successor?
        (!successor->effect.emitters[0].particleProgram.isNull()||!successor->effect.emitters[0].shaderGraph.isNull()):binding.usesRuntimeParams;
    const auto& baseParams=sourceParams?*sourceParams:binding.defaults;
    auto params=baseParams;
    if(!validParams(params)) {
        ++stats_.rejectedBursts;
        reason_="nonfinite or unbounded SpectraFX pool instance parameters";
        return false;
    }
    for(const auto& [paramName,definition]:named) {
        if(!checkInstanceParameterValue(definition,params[definition.slot])) {
            ++stats_.rejectedBursts;
            reason_="out-of-range SpectraFX pooled runtime parameter '"+paramName+"'";
            return false;
        }
    }
    dataStats_={};
    if(!dataBindings.empty()) {
        // Resolve the entire birth before touching any GPU parameter or CPU
        // particle storage. The source/default snapshot is never overwritten.
        if(!sampleDataInterfaces(dataBindings,named,dataRegistry_,
                                 position,baseParams,params,reason_,&dataStats_)) {
            ++stats_.rejectedBursts;
            return false;
        }
    }
    bool ok=false;
    if(birthOverride&&(!binding.gpu||!sourceToken||!birthOverride->valid()))return false;
    if(binding.gpu) {
        const size_t index=birthGroup.value_or(binding.gpuIndex);
        if(index>=gpuGroups_.size()||!gpuGroups_[index].live()||
           (birthGroup&&(!sourceToken||!gpuGroups_[index].privateProgram)))return false;
        ComputeParticles& particles=*gpuGroups_[index].particles;
        ok=true;
        if(usesRuntimeParams) {
            // Only affect future births: GPU custom attribute and parameter
            // snapshots already residing in this group remain unchanged.
            for(uint32_t i=0;i<8;++i)
                if(!particles.setProgramParameter(i,params[i],false)) {
                    ok=false;
                    reason_="failed to set pooled GPU per-source parameter";
                    break;
                }
        }
        if(ok)ok=particles.burstAt(position,direction,tint,sourceToken,birthOverride);
        if(!ok && reason_.empty())reason_=particles.reason();
    } else {
        const fx::FxHandle handle=cpu_.playWithProgramParameters(
            binding.cpuId,position,direction,1.f,tint,params);
        ok=handle.valid();
        if(ok && cpuHandle)*cpuHandle=handle;
        if(!ok)reason_="shared CPU pooled one-shot was rejected";
    }
    if(ok) {
        ++stats_.submittedBursts;
        ++stats_.frameBursts;
        reason_.clear();
    } else ++stats_.rejectedBursts;
    return ok;
}

bool GpuPoolWorld::beginPresentationFrame(const fx::SpectraFxView& view) {
    if(!initialized_||presentationBlocked()||frameOpen_||
       !view.valid()) {
        reason_="SpectraFX pool begin frame requires a healthy, unblocked world and viewport";
        return false;
    }
    // Frame boundary: earlier frames' commands are committed and nothing of
    // this frame references a retired group yet.
    // A normal frame is the commit boundary for a published program
    // route. Paused drawPrepared() never crosses it. Once normal scheduling
    // resumes, do not permit the pre-birth rollback API to discard a group.
    for(auto& source:sources_)if(source.active&&source.migrationGroup)source.migrationStarted=true;
    retireUnusedGroups();
    if(allocationBudget_&&device_)allocationBudget_->collect(device_->gpuCompletedFence());
    frameOpen_=true;stepped_=drawn_=false;
    stats_.frameBursts=stats_.gpuDrawCalls=stats_.cpuDrawCalls=0;
    cpu_.setView(view);
    for(auto& group:gpuGroups_) {
        group.stepOk=false;
        if(group.live())group.particles->setView(view);
    }
    reason_.clear();
    return true;
}

void GpuPoolWorld::retireUnusedGroups() {
    if(groupsDirty_||std::any_of(gpuGroups_.begin(),gpuGroups_.end(),[](const Group& g){return g.live()&&g.privateProgram;})) {
        groupsDirty_=false;
        std::vector<uint8_t> used(gpuGroups_.size(),0u);
        for(const auto& [name,binding]:bindings_) {
            (void)name;
            if(binding.gpu && binding.gpuIndex<used.size())used[binding.gpuIndex]=1u;
        }
        // Stale-revision sources keep their old group (and its living
        // particles, selective kill) until they are retired.
        std::vector<uint8_t> draining(gpuGroups_.size(),0u);
        for(auto& source:sources_)
            if(source.active&&source.gpu&&source.gpuIndex<used.size()){
                used[source.gpuIndex]=1u;
                if(source.migrationGroup&&*source.migrationGroup<used.size())used[*source.migrationGroup]=1u;
                auto& prior=source.priorProgramGroups;
                // Do not discard the immediate previous route while a
                // pre-normal-frame rollback may still restore it.
                if(source.migrationStarted)
                    prior.erase(std::remove_if(prior.begin(),prior.end(),[&](size_t i){
                        return i<gpuGroups_.size()&&gpuGroups_[i].live()&&
                               gpuGroups_[i].privateProgram&&gpuGroups_[i].particles->programAllocationDrained();
                    }),prior.end());
                for(const size_t i:prior)if(i<used.size()){used[i]=1u;draining[i]=1u;}
            }
        // Detached private groups also drain; bound asynchronous proof
        // traffic independently of the number of retained generations.
        unsigned proofRequests=0;
        for(size_t i=0;i<gpuGroups_.size();++i){
            auto& g=gpuGroups_[i];
            if(!g.live()||!g.privateProgram||(!draining[i]&&used[i])||g.particles->programAllocationDrained())continue;
            if(g.drainProofFrames<30)++g.drainProofFrames;
            if(g.drainProofFrames>=30&&proofRequests<4&&g.particles->requestProgramDrainProof()){
                g.drainProofFrames=0;++proofRequests;
            }
        }
        for(size_t i=0;i<gpuGroups_.size();++i)
            if(gpuGroups_[i].live() && !used[i]&&
               (!gpuGroups_[i].privateProgram||gpuGroups_[i].particles->programAllocationDrained())) {
                gpuGroups_[i].retired=true;
                gpuGroups_[i].stepOk=false;
                gpuGroups_[i].collisionInbox.reset();
            }
        stats_.gpuGroups=uint32_t(std::count_if(gpuGroups_.begin(),gpuGroups_.end(),
            [](const Group& group){return group.live();}));
    }
    if(!device_)return;
    for(auto& group:gpuGroups_) {
        if(!group.retired || !group.particles)continue;
        // Never destroy on elapsed frames: only a completed ordered GPU
        // marker (Gfx.h retirement contract) proves the old frames finished.
        // Unsupported devices (token 0) keep the idle group allocated.
        if(group.retireToken==0) {
            group.retireToken=device_->beginResourceRetirement();
            continue;
        }
        if(device_->resourceRetirementStatus(group.retireToken)!=
           gfx::ResourceRetirementStatus::Complete)continue;
        device_->endResourceRetirement(group.retireToken);
        group.retireToken=0;
        group.particles.reset();
        group.key.clear();group.programSource={};group.privateDefinition.reset();
    }
}

void GpuPoolWorld::tickContinuous(float dt) {
    // Called once from step, before stepped_ is set. This scheduler is
    // rendering-only; it never integrates an authoritative gameplay state.
    const auto& policy=budgets_.loadShedding;
    const uint32_t remainingGlobal=budgets_.maxBurstsPerFrame>
        stats_.frameBursts ? budgets_.maxBurstsPerFrame-stats_.frameBursts:0;
    uint32_t budget=remainingGlobal;
    stats_.pressureActive=false;
    if(policy.enabled) {
        if(policy.maxContinuousBurstsPerFrame>0)
            budget=std::min(budget,policy.maxContinuousBurstsPerFrame);
        budget=std::min(budget,
            remainingGlobal>policy.reserveManualBursts ?
            remainingGlobal-policy.reserveManualBursts : 0u);
        const uint64_t occupancy=uint64_t(stats_.cpuParticles)+
                                 uint64_t(stats_.gpuParticlesEstimated);
        if(policy.estimatedParticleSoftLimit==0) {
            particlePressureLatched_=false;
        } else if(!particlePressureLatched_) {
            particlePressureLatched_=
                occupancy>=policy.estimatedParticleSoftLimit;
        } else if(occupancy<=releaseBelow(
                     policy.estimatedParticleSoftLimit,
                     policy.recoverBelowPercent)) {
            particlePressureLatched_=false;
        }
        const size_t readbackInFlight=checkpointBudget_?
            checkpointBudget_->stats().bytesInFlight:0;
        if(policy.maxReadbackBytesInFlight==0) {
            readbackPressureLatched_=false;
        } else if(!readbackPressureLatched_) {
            readbackPressureLatched_=
                readbackInFlight>=policy.maxReadbackBytesInFlight;
        } else if(readbackInFlight<=releaseBelow(
                     policy.maxReadbackBytesInFlight,
                     policy.recoverBelowPercent)) {
            readbackPressureLatched_=false;
        }
        if(particlePressureLatched_ || readbackPressureLatched_)budget=0;
        stats_.pressureActive=particlePressureLatched_ ||
            readbackPressureLatched_ || budget<remainingGlobal;
    } else {
        particlePressureLatched_=readbackPressureLatched_=false;
    }
    stats_.particlePressureLatched=particlePressureLatched_;
    stats_.readbackPressureLatched=readbackPressureLatched_;
    if(particlePressureLatched_ || readbackPressureLatched_)
        ++stats_.pressureHeldFrames;
    stats_.continuousFrameBudget=budget;
    uint32_t emittedTotal=0;
    const size_t count=sources_.size();
    const size_t first=count?nextContinuousSource_%count:0;
    if(count)nextContinuousSource_=(first+1)%count;
    // Rotating order prevents a busy lower-index source from always using
    // the entire shared continuous budget before later sources run.
    for(size_t scan=0;scan<count;++scan) {
        const uint32_t slot=uint32_t((first+scan)%count);
        Source& source=sources_[slot];
        if(!source.active)continue;
        if(source.paused || !source.transformAttached) {
            source.lastStepPosition=source.position;
            continue;
        }
        auto cfg=source.continuous;
        if(source.emissionOverride)cfg.burstsPerSecond=source.emissionOverride->burstsPerSecond;
        if(cfg.burstsPerSecond<=0.f && cfg.metresPerBurst<=0.f) {
            source.lastStepPosition=source.position;
            continue;
        }
        float frameDt=dt;
        if(cfg.lifetimeSeconds>0.f) {
            frameDt=std::min(dt,std::max(0.f,cfg.lifetimeSeconds-source.elapsed));
            source.elapsed=std::min(cfg.lifetimeSeconds,source.elapsed+dt);
        }
        if(frameDt<=0.f) {
            if(cfg.lifetimeSeconds>0.f &&
               source.elapsed>=cfg.lifetimeSeconds)source.paused=true;
            source.lastStepPosition=source.position;
            continue;
        }
        const PoolSourceId handle{sourceWorldEpoch_,slot,source.generation};
        if(!sourceActive(handle)) {
            source.paused=true; // a redefined binding cannot start new births
            source.lastStepPosition=source.position;
            continue;
        }
        const fx::float3 start=source.lastStepPosition;
        const fx::float3 end=source.position;
        const fx::float3 displacement=(end-start)*
            (dt>0.f?frameDt/dt:0.f);
        const float distance=render::length(displacement);
        if(!valid(distance)) {
            source.lastStepPosition=source.position;
            continue;
        }
        const double rateTotal=double(source.accumulatedRate)+
                               double(frameDt)*cfg.burstsPerSecond;
        const uint32_t rateCount=uint32_t(std::min(
            std::floor(rateTotal),double(std::numeric_limits<uint32_t>::max())));
        source.accumulatedRate=float(rateTotal-std::floor(rateTotal));
        uint32_t distanceCount=0;
        const float oldDistance=source.accumulatedDistance;
        if(cfg.metresPerBurst>0.f) {
            const double total=double(oldDistance)+double(distance);
            const double num=std::floor(total/double(cfg.metresPerBurst));
            distanceCount=uint32_t(std::min(
                num,double(std::numeric_limits<uint32_t>::max())));
            source.accumulatedDistance=float(std::fmod(total,
                double(cfg.metresPerBurst)));
        } else source.accumulatedDistance=0.f;
        // Discard excess rather than accumulating an unbounded catch-up queue.
        const uint64_t wanted=uint64_t(rateCount)+distanceCount;
        const uint32_t globalRemaining=budgets_.maxBurstsPerFrame>
            stats_.frameBursts ? budgets_.maxBurstsPerFrame-stats_.frameBursts:0;
        const uint32_t baseLimit=std::min(cfg.maxBurstsPerFrame,globalRemaining);
        const uint32_t adjustedLimit=std::min(
            baseLimit,budget>emittedTotal?budget-emittedTotal:0u);
        const uint32_t baseEligible=uint32_t(
            std::min<uint64_t>(wanted,baseLimit));
        const uint32_t eligible=uint32_t(
            std::min<uint64_t>(wanted,adjustedLimit));
        if(policy.enabled && baseEligible>eligible)
            stats_.pressureSkipped+=baseEligible-eligible;
        stats_.continuousSkipped+=wanted-eligible;
        for(uint32_t i=0;i<eligible;++i) {
            fx::float3 pos=end;
            if(i>=rateCount && cfg.metresPerBurst>0.f && distance>1e-6f) {
                const uint32_t j=i-rateCount;
                const float along=cfg.metresPerBurst-oldDistance+
                    float(j)*cfg.metresPerBurst;
                pos=start+displacement*std::clamp(along/distance,0.f,1.f);
            }
            if(emitSource(handle,pos,source.direction,source.tint)) {
                ++stats_.continuousBursts;
                ++emittedTotal;
            } else {
                // No retries this frame; an exhausted group must not delay
                // simulation or another source's emission.
                stats_.continuousSkipped+=eligible-i;
                break;
            }
        }
        source.lastStepPosition=source.position;
        if(cfg.lifetimeSeconds>0.f &&
           source.elapsed>=cfg.lifetimeSeconds)source.paused=true;
    }
}

bool GpuPoolWorld::step(float dt) {
    if(!initialized_||presentationBlocked()||!frameOpen_||
       stepped_||!valid(dt)||dt<0.f||dt>1.f) {
        reason_="SpectraFX pool step must run once before render with dt in [0,1]";
        return false;
    }
    tickContinuous(dt);
    stepped_=true;
    cpu_.update(dt);
    bool allOk=true;
    size_t childRequests=0;
    // Checkpoint cadence is per GPU group. Rotating the simulation submission
    // order gives later groups a chance when the shared readback budget fills.
    const size_t groupCount=gpuGroups_.size();
    const size_t first=groupCount?nextGroupStart_%groupCount:0;
    if(groupCount)nextGroupStart_=(first+1)%groupCount;
    for(size_t j=0;j<groupCount;++j) {
        auto& group=gpuGroups_[(first+j)%groupCount];
        if(!group.live()) {group.stepOk=false;continue;}
        group.stepOk=group.particles->step(dt);
        if(!group.stepOk) {
            allOk=false;
            reason_="GPU pool group step: "+group.particles->reason();
        } else if(dt>0&&childRequests<8&&!group.collisionChild.empty()) {
            if(!group.collisionInbox)group.collisionInbox=std::make_shared<GpuCollisionBatch>();
            const std::weak_ptr<GpuCollisionBatch> inbox=group.collisionInbox;
            if(group.particles->requestGpuCollisionEvents([inbox](bool ok,GpuCollisionBatch batch){
                if(auto target=inbox.lock();ok&&target)*target=std::move(batch);
            })) {++childRequests;++stats_.collisionChildRequests;}
        }
    }
    stats_.gpuParticlesEstimated=0;
    stats_.gpuBytes=0;
    for(const auto& group:gpuGroups_) {
        if(!group.live())continue;
        const auto& stats=group.particles->stats();
        stats_.gpuParticlesEstimated+=stats.alive;
        stats_.gpuBytes+=stats.gpuBytes;
    }
    stats_.sharedSdfBytes=sharedSdfCache_?sharedSdfCache_->liveBytes():0;
    stats_.sharedSdfEntries=sharedSdfCache_?sharedSdfCache_->liveEntries():0;
    stats_.sharedSdfPayloadBytes=sharedSdfCache_?sharedSdfCache_->livePayloadBytes():0;
    stats_.sdfAtlasBytes=sharedSdfCache_?sharedSdfCache_->atlasBytes():0;
    stats_.sdfAtlasPages=sharedSdfCache_?sharedSdfCache_->atlasPages():0;
    stats_.gpuBytes+=stats_.sharedSdfBytes;
    stats_.cpuParticles=uint32_t(cpu_.stats().particles);
    return allOk;
}

void GpuPoolWorld::draw(const fx::FxFog& fog,render::Renderer3D* renderer) {
    if(!initialized_||presentationBlocked()||
       !frameOpen_||!stepped_||drawn_)return;
    drawn_=true;
    cpu_.draw(fog,renderer);
    stats_.cpuDrawCalls=uint32_t(cpu_.stats().drawCalls);
    drawPublishedGroups(fog);
}

std::optional<LiveProgramGroupSet> GpuPoolWorld::appearanceGroups(const Source& source)noexcept{
    if(!source.active||!source.gpu)return {};
    LiveProgramGroupSet groups;
    if(!groups.add(source.gpuIndex))return {};
    for(const size_t i:source.priorProgramGroups)if(!groups.add(i))return {};
    if(source.migrationGroup&&!groups.add(*source.migrationGroup))return {};
    return groups;
}
bool GpuPoolWorld::sourceOwnsGroup(const Source& source,size_t index)noexcept{
    return source.active&&source.gpu&&
           (source.gpuIndex==index||source.migrationGroup==index||
            std::find(source.priorProgramGroups.begin(),source.priorProgramGroups.end(),index)!=source.priorProgramGroups.end());
}
std::optional<fx::LiveFxTarget> GpuPoolWorld::liveTarget(const Source& source) const {
    if(!initialized_||presentationBlocked()||!source.active||!source.emitted||!source.gpu||
       !source.token||!source.appearance.publication()||
       (source.migrationGroup&&!source.migrationStarted))return {};
    const auto binding=bindings_.find(source.effectName);
    if(binding==bindings_.end()||binding->second.revision!=source.bindingRevision)return {};
    const auto groups=appearanceGroups(source);
    bool hasDraw=false;
    if(!groups||!groups->all([&](size_t i){
        if(i>=gpuGroups_.size())return false;
        const auto& group=gpuGroups_[i];
        if(!group.live()||!group.stepOk||!group.particles->liveGraphAppearancePublished())return false;
        hasDraw|=group.particles->liveGraphAppearanceEligible();
        return true;
    })||!hasDraw)return {};
    // The logical source emitted, but its exact current live count is not
    // known without GPU readback. Never mislabel the group count as its own.
    return fx::LiveFxTarget{-1,source.appearance.publication(),source.appearance.version(),
                            source.appearance.value(),0,source.effectName,0,true};
}
std::vector<fx::LiveFxTarget> GpuPoolWorld::liveAppearanceTargets(size_t limit) const {
    std::vector<fx::LiveFxTarget> result;
    for(const auto& source:sources_)if(auto t=liveTarget(source))result.push_back(std::move(*t));
    std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.publication<b.publication;});
    if(result.size()>limit)result.resize(limit);
    return result;
}
std::optional<fx::LiveFxTarget> GpuPoolWorld::liveAppearanceTarget(uint64_t publication) const {
    if(!publication)return {};
    for(const auto& source:sources_)if(source.appearance.publication()==publication)return liveTarget(source);
    return {};
}
bool GpuPoolWorld::publishLiveAppearance(uint64_t publication,uint64_t version,const fx::LiveFxAppearance& value) {
    if(!publication||!value.valid()||value.size!=1.f||frameOpen_)return false;
    for(auto& source:sources_)if(source.appearance.publication()==publication){
        if(!liveTarget(source))return false;
        const auto groups=appearanceGroups(source);
        // Preflight every group before publishing the single source revision.
        // A shared original group can have many independent tinted sources.
        if(!groups||!groups->all([&](size_t i){
            if(i>=gpuGroups_.size())return false;
            if(value==fx::LiveFxAppearance{})return true;
            size_t used=0;
            for(const auto& other:sources_)if(&other!=&source&&sourceOwnsGroup(other,i)&&
                other.appearance.value()!=fx::LiveFxAppearance{}){
                const auto binding=bindings_.find(other.effectName);
                if(binding!=bindings_.end()&&binding->second.revision==other.bindingRevision)++used;
            }
            return used<kGraphLiveAppearanceLimit;
        }))return false;
        if(!source.appearance.publish(publication,version,value))return false;
        source.appearancePending=true;return true;
    }
    return false;
}
std::optional<fx::LiveGraphEmissionTarget> GpuPoolWorld::emissionTarget(const Source& source)const {
    if(!initialized_||presentationBlocked()||!source.active||source.paused||
       !source.gpu||!source.transformAttached||!source.emissionConfigured||
       !source.appearance.publication()||source.gpuIndex>=gpuGroups_.size())return {};
    const auto binding=bindings_.find(source.effectName);
    if(binding==bindings_.end()||binding->second.revision!=source.bindingRevision)return {};
    const auto index=source.migrationGroup.value_or(source.gpuIndex);
    if(index>=gpuGroups_.size())return {};
    const auto& group=gpuGroups_[index];
    if(!group.live()||!group.stepOk||!group.particles->gpuActive())return {};
    const auto value=source.emissionOverride.value_or(group.particles->authoredBirth(source.continuous.burstsPerSecond));
    if(!value.valid())return {};
    return fx::LiveGraphEmissionTarget{source.appearance.publication(),source.emissionVersion,value,source.effectName};
}
std::vector<fx::LiveGraphEmissionTarget> GpuPoolWorld::liveEmissionTargets(size_t limit)const {
    std::vector<fx::LiveGraphEmissionTarget> result;
    for(const auto& source:sources_)if(auto t=emissionTarget(source))result.push_back(std::move(*t));
    std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.publication<b.publication;});
    if(result.size()>limit)result.resize(limit);
    return result;
}
std::optional<fx::LiveGraphEmissionTarget> GpuPoolWorld::liveEmissionTarget(uint64_t publication)const {
    if(!publication)return {};
    for(const auto& source:sources_)if(source.appearance.publication()==publication)return emissionTarget(source);
    return {};
}
bool GpuPoolWorld::publishLiveEmission(uint64_t publication,uint64_t version,const fx::LiveGraphEmission& value) {
    if(frameOpen_||!publication||!value.valid()||version==UINT64_MAX)return false;
    for(auto& source:sources_)if(source.appearance.publication()==publication){
        const auto old=emissionTarget(source);
        if(!old||old->version!=version)return false;
        // Neutral restoration removes the override rather than freezing
        // a copy of the authored defaults. No scheduler carry/pose/elapsed
        // or already queued particle/parameter state is modified.
        const auto authored=gpuGroups_[source.migrationGroup.value_or(source.gpuIndex)].particles->authoredBirth(source.continuous.burstsPerSecond);
        if(value==authored)source.emissionOverride.reset();
        else source.emissionOverride=value;
        ++source.emissionVersion;return true;
    }
    return false;
}
const PoolRecoveryEffect* GpuPoolWorld::currentProgramDefinition(const Source& source)const{
    if(source.migrationGroup){
        const auto i=*source.migrationGroup;
        if(i>=gpuGroups_.size()||!gpuGroups_[i].live()||!gpuGroups_[i].privateProgram||
           !gpuGroups_[i].privateDefinition)return nullptr;
        return &*gpuGroups_[i].privateDefinition;
    }
    const auto def=definitions_.find(source.effectName);
    return def==definitions_.end()?nullptr:&def->second;
}
bool GpuPoolWorld::migrationEligible(const Source& source)const{
    if(!emissionTarget(source)||source.appearancePending||
       (source.migrationGroup&&!source.migrationStarted)||
       source.programVersion>UINT64_MAX-2||source.emissionVersion>UINT64_MAX-2||
       !canAddLiveProgramGeneration(source.priorProgramGroups.size(),source.migrationGroup.has_value()))return false;
    const auto* current=currentProgramDefinition(source);
    if(!current||current->effect.emitters.size()!=1)return false;
    const auto& options=current->options;const auto& emitter=current->effect.emitters[0];
    return options.gpuProgram&&!options.gpuBirthRandom&&!options.reportCollisionEvents&&
           !options.volumeMaterial.enabled&&!emitter.collision.enabled&&emitter.subEmitters.empty();
}
std::optional<LivePoolProgramTarget> GpuPoolWorld::programTarget(const Source& source)const{
    if(!migrationEligible(source))return {};
    const auto* current=currentProgramDefinition(source);
    const auto& program=current->effect.emitters[0].particleProgram;
    if(!program.isObject()||program.dump(-1).size()>8192)return {};
    return LivePoolProgramTarget{source.appearance.publication(),source.programVersion,program,source.effectName};
}
std::vector<LivePoolProgramTarget> GpuPoolWorld::liveProgramTargets(size_t limit)const{
    std::vector<LivePoolProgramTarget> result;
    for(const auto& source:sources_)if(auto t=programTarget(source))result.push_back(std::move(*t));
    std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.publication<b.publication;});
    if(result.size()>limit)result.resize(limit);
    return result;
}
std::optional<LivePoolProgramTarget> GpuPoolWorld::liveProgramTarget(uint64_t publication)const{
    if(!publication)return {};
    for(const auto& source:sources_)if(source.appearance.publication()==publication)return programTarget(source);
    return {};
}
std::optional<LivePoolGraphTarget> GpuPoolWorld::graphTarget(const Source& source)const{
    if(!migrationEligible(source))return {};
    const auto* current=currentProgramDefinition(source);
    const auto& original=definitions_.at(source.effectName);
    const bool base=!current->authoredGraph.isObject();
    const auto& recipe=base?original:*current;
    if(!recipe.authoredGraph.isObject()||recipe.authoredGraph.dump(-1).size()>16384||
       recipe.graphOverrides.dump(-1).size()>4096)return {};
    return LivePoolGraphTarget{source.appearance.publication(),source.programVersion,
        recipe.authoredGraph,recipe.graphOverrides,current->effect.emitters[0].particleProgram,base,source.effectName};
}
std::vector<LivePoolGraphTarget> GpuPoolWorld::liveGraphTargets(size_t limit)const{
    std::vector<LivePoolGraphTarget> result;
    for(const auto& source:sources_)if(auto t=graphTarget(source))result.push_back(std::move(*t));
    std::sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.publication<b.publication;});
    if(result.size()>limit)result.resize(limit);
    return result;
}
std::optional<LivePoolGraphTarget> GpuPoolWorld::liveGraphTarget(uint64_t publication)const{
    if(!publication)return {};
    for(const auto& source:sources_)if(source.appearance.publication()==publication)return graphTarget(source);
    return {};
}
bool GpuPoolWorld::publishSuccessor(Source& source,uint64_t version,PoolRecoveryEffect next,
                                     const std::array<float,8>& values){
    auto options=next.options;
    options.preference=ComputePreference::RequireGpu;
    options.capacity=std::min(options.capacity,budgets_.maxGroupCapacity);
    options.quality=std::min(options.quality,budgets_.quality);
    options.checkpointBudget=checkpointBudget_;
    options.allocationBudget=allocationBudget_;
    options.sharedSdfCache=sharedSdfCache_;
    const auto eligible=inspectPoolGraphGpuEligibility(next.effect,options);
    if(!eligible.eligible){reason_=eligible.reason;return false;}
    size_t used=0,slot=gpuGroups_.size();
    for(size_t i=0;i<gpuGroups_.size();++i){
        if(gpuGroups_[i].live())++used;
        else if(!gpuGroups_[i].particles&&slot==gpuGroups_.size())slot=i;
    }
    if(used>=budgets_.maxGpuGroups){reason_="Live graph successor exceeds GPU group budget";return false;}
    // Complete compilation and budget admission before switching source
    // metadata, parameter values or future-birth routing.
    auto particles=std::make_unique<ComputeParticles>();
    auto desc=eligible.gpu;desc.backend=ComputePreference::RequireGpu;desc.hostGraphSourceTokens=true;
    if(!particles->init(device_,desc)||!particles->gpuActive()){
        reason_=particles->reason();return false;
    }
    Group group{"live-program:"+std::to_string(source.appearance.publication())+":"+std::to_string(version),std::move(particles)};
    group.privateProgram=true;group.programSource=next.effect.emitters[0].particleProgram;
    group.privateDefinition=std::move(next);
    source.priorProgramGroups.reserve(kLivePrivateProgramLimit);
    if(slot==gpuGroups_.size())gpuGroups_.push_back(std::move(group));
    else gpuGroups_[slot]=std::move(group);
    if(source.migrationGroup)source.priorProgramGroups.push_back(*source.migrationGroup);
    source.rollbackProgramValues=source.values;source.values=values;
    source.migrationGroup=slot;source.migrationStarted=false;++source.programVersion;++source.emissionVersion;
    groupsDirty_=true;++stats_.gpuGroups;
    reason_.clear();return true;
}
bool GpuPoolWorld::publishLiveProgram(uint64_t publication,uint64_t version,const Json& program){
    if(!publication||version>UINT64_MAX-2||frameOpen_||!device_||!device_->canUpdateSharedBuffers())return false;
    for(auto& source:sources_)if(source.appearance.publication()==publication){
        const auto old=programTarget(source);
        if(!old||old->version!=version||program.dump(-1).size()>8192||
           old->program==program||!gpu_program::compatibleLiveProgram(old->program,program,reason_))return false;
        auto next=*currentProgramDefinition(source);
        next.effect.emitters[0].particleProgram=program;
        next.authoredGraph={};next.graphOverrides={}; // no longer exact authoring recipe
        return publishSuccessor(source,version,std::move(next),source.values);
    }
    return false;
}
bool GpuPoolWorld::publishLiveGraph(uint64_t publication,uint64_t version,const Json& graph,const Json& overrides){
    if(!publication||version>UINT64_MAX-2||frameOpen_||!device_||!device_->canUpdateSharedBuffers()||
       !graph.isObject()||!overrides.isObject()||graph.dump(-1).size()>16384||overrides.dump(-1).size()>4096||
       (graph.getInt("version")!=1&&graph.getInt("version")!=2))return false;
    for(auto& source:sources_)if(source.appearance.publication()==publication){
        const auto old=graphTarget(source);
        if(!old||old->version!=version)return false;
        auto next=*currentProgramDefinition(source);
        InstanceParameterTable named;DataInterfaceBindings data;
        std::vector<std::string> errors;
        if(graph.getInt("version")==2&&
           (!loadInstanceParameterTable(graph["instanceParameters"],named,errors)||
            !loadDataInterfaceBindings(graph["dataInterfaces"],named,data,errors))){
            reason_=errors.empty()?"Invalid graph schema":errors.front();return false;
        }
        // Connected Data Interfaces are external inputs, not editable
        // graph resources. Preserve the existing contract exactly.
        if(data.size()!=next.dataBindings.size())return false;
        for(const auto& [name,b]:data){
            const auto prior=next.dataBindings.find(name);
            if(prior==next.dataBindings.end())return false;
            const auto& a=prior->second;
            if(a.provider!=b.provider||a.channel!=b.channel||a.scale!=b.scale||
               a.offset!=b.offset||a.fallback!=b.fallback||a.required!=b.required)return false;
        }
        std::array<float,8> values{};
        if(!migrateLiveInstanceParameters(next.named,named,source.values,values)){
            reason_="Incompatible live parameter schema";return false;
        }
        fx::EffectDef effect;
        // No resource reader: a remote graph may not open arbitrary files.
        if(!fx::compileSpectraGraph(graph,overrides,effect,errors)||effect.emitters.size()!=1){
            reason_=errors.empty()?"Live graph requires one supported emitter":errors.front();return false;
        }
        const auto& emitter=effect.emitters[0];
        if(emitter.collision.enabled||!emitter.subEmitters.empty())return false;
        gpu_program::Payload prior{},candidate{};
        if(!gpu_program::prepareForMetal(next.effect.emitters[0].particleProgram,prior,reason_,false)||
           !gpu_program::prepareForMetal(emitter.particleProgram,candidate,reason_,false))return false;
        uint32_t declared=0;for(const auto& [name,param]:named)declared|=uint32_t(1)<<param.slot;
        if(candidate.parameterMask&~(prior.parameterMask|declared)){
            reason_="Live graph reads an undeclared new parameter lane";return false;
        }
        if(!named.empty()&&emitter.particleProgram.isNull()&&emitter.shaderGraph.isNull())return false;
        next.effect=std::move(effect);next.named=std::move(named);next.dataBindings=std::move(data);
        next.defaults={};for(const auto& [name,param]:next.named)next.defaults[param.slot]=param.initial;
        next.authoredGraph=graph;next.graphOverrides=overrides;
        return publishSuccessor(source,version,std::move(next),values);
    }
    return false;
}
bool GpuPoolWorld::rollbackLiveProgram(uint64_t publication,uint64_t version){
    if(!publication||version==UINT64_MAX||frameOpen_||presentationBlocked())return false;
    for(auto& source:sources_)if(source.appearance.publication()==publication){
        if(!source.active||!source.migrationGroup||source.migrationStarted||source.programVersion!=version||source.emissionVersion==UINT64_MAX)return false;
        const auto index=*source.migrationGroup;
        if(index>=gpuGroups_.size()||!gpuGroups_[index].live()||
           !gpuGroups_[index].privateProgram||!gpuGroups_[index].particles->programAllocationDrained())return false;
        if(source.priorProgramGroups.empty())source.migrationGroup.reset();
        else{
            const auto prior=source.priorProgramGroups.back();
            if(prior>=gpuGroups_.size()||!gpuGroups_[prior].live()||!gpuGroups_[prior].privateProgram)return false;
            source.migrationGroup=prior;source.priorProgramGroups.pop_back();
        }
        // Restoring an already committed prior version must not reopen its
        // own rollback window.
        source.migrationStarted=source.migrationGroup.has_value();
        source.values=source.rollbackProgramValues;
        ++source.programVersion;++source.emissionVersion;groupsDirty_=true;
        // The empty successor is retired at the next owner frame boundary.
        // Never destroy in a paused render/transport callback.
        return true;
    }
    return false;
}
bool GpuPoolWorld::liveAppearanceFrameReady() const noexcept {
    for(const auto& source:sources_)if(source.active&&source.appearancePending)return false;
    return true;
}
bool GpuPoolWorld::drawPublishedGroups(const fx::FxFog& fog) {
    stats_.gpuDrawCalls=0;
    bool ok=true;
    // Verification belongs to this draw invocation, never an accumulation
    // of successes across different paused frames. Allocate only for pending
    // previews (or a rollback), not for ordinary rendering.
    const bool verifying=!liveAppearanceFrameReady();
    std::vector<uint8_t> accepted;
    if(verifying)accepted.assign(gpuGroups_.size(),0u);
    for(size_t i=0;i<gpuGroups_.size();++i){
        auto& group=gpuGroups_[i];
        if(!group.live()||!group.stepOk)continue;
        GraphLiveAppearanceTable table;
        bool pending=false,valid=true;
        for(const auto& source:sources_)if(sourceOwnsGroup(source,i)){
            const auto binding=bindings_.find(source.effectName);
            if(binding==bindings_.end()||binding->second.revision!=source.bindingRevision)continue;
            pending|=source.appearancePending;
            if(source.appearance.value()!=fx::LiveFxAppearance{}&&
               !table.add(source.token,source.appearance.value()))valid=false;
        }
        if(!valid){ok=false;continue;}
        // No draw is necessary for an explicitly published empty stream.
        // It is distinct from an unhealthy or skipped group.
        if((pending||table.count)&&group.particles->liveGraphAppearanceEmpty()){
            if(verifying)accepted[i]=1;
            continue;
        }
        group.particles->draw(fog,{},table);
        const auto draws=group.particles->stats().drawCalls;
        stats_.gpuDrawCalls+=draws;
        if((pending||table.count)&&!draws){ok=false;continue;}
        if(verifying&&pending&&draws)accepted[i]=1;
    }
    if(verifying)for(auto& source:sources_)if(source.active&&source.appearancePending){
        const auto groups=appearanceGroups(source);
        const auto binding=bindings_.find(source.effectName);
        if(binding!=bindings_.end()&&binding->second.revision==source.bindingRevision&&
           groups&&groups->all([&](size_t i){return i<accepted.size()&&accepted[i]!=0;}))
            source.appearancePending=false;
        else ok=false;
    }
    return ok&&liveAppearanceFrameReady();
}
bool GpuPoolWorld::drawPrepared(const fx::FxFog& fog,render::Renderer3D* renderer) {
    if(!initialized_||presentationBlocked()||frameOpen_)return false;
    cpu_.draw(fog,renderer);
    return drawPublishedGroups(fog);
}

void GpuPoolWorld::endPresentationFrame() {
    frameOpen_=stepped_=drawn_=false;
}

bool GpuPoolWorld::resetForRollback() {
    if(!initialized_) {
        reason_="SpectraFX rollback requires an initialized pool";
        return false;
    }
    // Any attempted rollback becomes an explicit fail-closed reset gate.
    // An unaccepted reset must never allow old particle emissions to resume.
    if(!resetReport_.retryRequired) {
        resetAccepted_.assign(gpuGroups_.size(),0u);
        resetReport_.groupsAccepted=0;
    }
    discardCollisionChildren();
    resetReport_.retryRequired=true;
    resetReport_.groupCount=uint32_t(gpuGroups_.size());
    resetReport_.failedGroup=std::numeric_limits<uint32_t>::max();
    ++resetReport_.attempts;

    if(!device_ || !device_->gpuHealthy()) {
        resetReport_.deviceLost=true;
        reason_="SpectraFX graphics Device lost; do not replay ECS VFX. "
                "Shutdown this pool while old Device still lives, then rebuild "
                "the effect definitions on a recovered graphics Device";
        return false;
    }
    // A previously LOST device cannot be assumed recovered simply because
    // gpuHealthy later flipped true. The native host must rebuild resources.
    if(resetReport_.deviceLost) {
        reason_="SpectraFX GPU resources were lost; explicit renderer recreation required";
        return false;
    }
    if(frameOpen_ || !device_->canUpdateSharedBuffers()) {
        reason_="SpectraFX rollback must execute inside Device::beginFrame, "
                "outside render/compute encoders";
        return false;
    }

    // All groups use one graphics queue, but each checked reset comprises
    // ordered RHI writes. A failed later group cannot undo an earlier group's
    // accepted writes; the accepted mask makes retries resume safely.
    for(size_t i=0;i<gpuGroups_.size();++i) {
        auto& group=gpuGroups_[i];
        group.stepOk=false;
        if(resetAccepted_[i])continue;
        if(!group.live()) { // retired: never drawn again, nothing to clear
            resetAccepted_[i]=1u;
            ++resetReport_.groupsAccepted;
            continue;
        }
        if(!group.particles->tryClear()) {
            resetReport_.failedGroup=uint32_t(i);
            reason_="SpectraFX pooled rollback partially prepared ("+
                std::to_string(resetReport_.groupsAccepted)+"/"+
                std::to_string(resetReport_.groupCount)+
                " groups accepted), failed group "+std::to_string(i)+": "+
                group.particles->reason();
            return false;
        }
        resetAccepted_[i]=1u;
        ++resetReport_.groupsAccepted;
    }

    // Only after ALL GPU reset commands are accepted do we invalidate
    // presentation-owned CPU effect handles and ECS source generations.
    cpu_.clear();
    stats_.frameBursts=stats_.gpuDrawCalls=stats_.cpuDrawCalls=0;
    stats_.cpuParticles=stats_.gpuParticlesEstimated=0;
    for(uint32_t i=0;i<uint32_t(sources_.size());++i) {
        Source& source=sources_[i];
        if(!source.active)continue;
        source.active=false;source.paused=false;
        source.effectName.clear();source.bindingRevision=0;
        source.values={};source.token=0;source.cpuHandles.clear();
        source.appearance.reset();source.emitted=source.appearancePending=false;
        source.emissionConfigured=false;source.emissionOverride.reset();
        source.migrationGroup.reset();source.priorProgramGroups.clear();source.migrationStarted=false;
        source.continuous={};source.transformAttached=false;
        if(!source.exhausted)freeSourceSlots_.push_back(i);
    }
    stats_.activeSources=0;
    dataRegistry_=nullptr;dataStats_={};
    groupsDirty_=true;
    resetReport_.retryRequired=false;
    resetReport_.failedGroup=std::numeric_limits<uint32_t>::max();
    reason_.clear();
    return true;
}

PoolRecoveryManifest GpuPoolWorld::exportRecoveryManifest() const {
    PoolRecoveryManifest manifest;
    manifest.budgets=budgets_;
    // The old per-device readback scheduler belongs to the old Device.
    // Import always provisions a fresh checkpoint budget.
    manifest.budgets.sharedCheckpointBudget.reset();
    manifest.budgets.sharedAllocationBudget.reset();
    for(const auto& [name,definition]:definitions_) {
        (void)name;
        manifest.effects.push_back(definition);
    }
    return manifest;
}

bool GpuPoolWorld::importRecoveryManifest(
    gfx::Device* recoveredDevice,const PoolRecoveryManifest& manifest) {
    if(!recoveredDevice || !recoveredDevice->gpuHealthy()) {
        reason_="SpectraFX recovery needs a new healthy graphics Device";
        return false;
    }
    // The caller must use a NEW pool and re-create the ECS presenter after
    // this import. Old GPU resources and renderer source handles cannot
    // be resurrected from a CPU-only authored-effect catalog.
    if(initialized_ || !gpuGroups_.empty() || !bindings_.empty()) {
        reason_="SpectraFX importRecoveryManifest requires a fresh uninitialized pool";
        return false;
    }
    PoolWorldBudgets requested=manifest.budgets;
    requested.sharedCheckpointBudget.reset();
    requested.sharedAllocationBudget.reset();
    if(!init(recoveredDevice,requested))return false;
    for(const auto& entry:manifest.effects) {
        if(!defineCompiled(entry.name,entry.effect,entry.options,entry.named,entry.dataBindings)) {
            const std::string why="SpectraFX failed to rebuild effect '"+entry.name+
                "' on recovered Device: "+reason_;
            shutdown();
            reason_=why;
            return false; // no partial renderer is publicly usable
        }
        auto live=bindings_.find(entry.name);
        if(live!=bindings_.end())live->second.defaults=entry.defaults;
        auto stored=definitions_.find(entry.name);
        if(stored!=definitions_.end()){
            stored->second.defaults=entry.defaults;
            stored->second.authoredGraph=entry.authoredGraph;stored->second.graphOverrides=entry.graphOverrides;
        }
    }
    reason_.clear();
    return true;
}

void GpuPoolWorld::discardCollisionChildren(){
    for(auto& group:gpuGroups_)group.collisionInbox.reset();
}
size_t GpuPoolWorld::drainCollisionChildren(fx::ParticleSystem& particles,size_t maxChildren){
    if(!initialized_||presentationBlocked()||!device_)return 0;
    size_t budget=std::min<size_t>(maxChildren,32),played=0;
    fx::SpectraFxCommandQueue commands(32);
    fx::SpectraFxEmitterEventRouter router;
    const auto frame=device_->frameSerial();
    for(size_t i=0;i<gpuGroups_.size();++i){
        auto& group=gpuGroups_[i];
        if(!group.live()||!group.collisionInbox||group.collisionChild.empty())continue;
        auto batch=std::move(*group.collisionInbox);*group.collisionInbox={};
        if(batch.events.empty())continue;
        stats_.collisionChildrenDropped+=batch.dropped;
        if(!budget||frame<batch.frameSerial||frame-batch.frameSerial>4){
            stats_.collisionChildrenDropped+=batch.events.size();continue;
        }
        // Only a bounded one-shot child asset. Missing, looping, or recursive
        // authored children are rejected rather than creating persistent FX.
        const auto id=particles.effect(group.collisionChild);
        const auto* def=particles.def(id);
        if(!def||def->emitters.empty()||std::any_of(def->emitters.begin(),def->emitters.end(),
            [](const fx::EmitterDef& e){return e.loop||e.ringBuffer||!e.subEmitters.empty();})){
            stats_.collisionChildrenDropped+=batch.events.size();continue;
        }
        const uint64_t key=i+1;
        router.link(key,fx::SpectraFxEmitterEvent::Impact,{0,group.collisionChild,1,true});
        const size_t count=std::min(budget,batch.events.size());
        for(size_t j=0;j<count;++j){
            fx::SpectraFxEmitterEventRecord event;
            event.emitterKey=key;event.type=fx::SpectraFxEmitterEvent::Impact;
            event.position=batch.events[j].position;
            // CPU authored collision child orientation: own +Y, not velocity.
            event.direction={0,1,0};
            if(router.publish(event))--budget;
        }
        stats_.collisionChildrenDropped+=batch.events.size()-count;
        router.drain(commands,count);
        router.unlink(key);
    }
    commands.flush(particles);
    played=commands.stats().played;
    stats_.collisionChildrenPlayed+=played;
    stats_.collisionChildrenDropped+=commands.stats().failed;
    return played;
}

bool GpuPoolWorld::requestGpuCollisionEvents(size_t groupIndex,GpuCollisionCallback callback){
    if(!initialized_||presentationBlocked()||!frameOpen_||!stepped_||
       groupIndex>=gpuGroups_.size()||!gpuGroups_[groupIndex].live()||
       !gpuGroups_[groupIndex].stepOk)return false;
    return gpuGroups_[groupIndex].particles->requestGpuCollisionEvents(std::move(callback));
}
bool GpuPoolWorld::requestGpuCheckpoint(
    size_t groupIndex,std::function<void(bool)> completion) {
    if(!initialized_ || presentationBlocked() ||
       groupIndex>=gpuGroups_.size() ||
       !gpuGroups_[groupIndex].live() ||
       !gpuGroups_[groupIndex].particles->gpuActive()) {
        reason_="SpectraFX GPU checkpoint request requires an active healthy group";
        return false;
    }
    if(!gpuGroups_[groupIndex].particles->requestGpuCheckpoint(
            std::move(completion))) {
        reason_="SpectraFX GPU checkpoint readback is pending, not ready or "
                "outside a safe graphics frame";
        return false;
    }
    reason_.clear();
    return true;
}

bool GpuPoolWorld::exportFreshCheckpoint(
    size_t groupIndex,std::vector<uint8_t>& bytes,
    size_t maxBytes,std::string* error) const {
    if(presentationBlocked() || !initialized_ ||
       groupIndex>=gpuGroups_.size()) {
        if(error)*error="SpectraFX checkpoint export needs a healthy active pool and valid group";
        return false;
    }
    const auto& group=gpuGroups_[groupIndex];
    if(!group.live() || !group.particles->gpuActive()) {
        if(error)*error="SpectraFX checkpoint group has no active GPU simulation";
        return false;
    }
    return group.particles->exportFreshCheckpoint(bytes,maxBytes,error);
}

bool GpuPoolWorld::gpuGroupSummary(
    size_t index,PoolGpuGroupSummary& result) const {
    if(!initialized_ || index>=gpuGroups_.size() ||
       !gpuGroups_[index].live())return false;
    const Group& group=gpuGroups_[index];
    PoolGpuGroupSummary next;
    next.index=index;
    next.gpuActive=group.particles->gpuActive();
    next.stepAccepted=group.stepOk;
    next.checkpoint=group.particles->checkpointStatus();
    next.estimatedAlive=group.particles->stats().alive;
    next.allocatedGpuBytes=group.particles->stats().gpuBytes;
    next.resetAccepted=index<resetAccepted_.size() &&
                       resetAccepted_[index]!=0;
    next.exportReady=!presentationBlocked() && next.gpuActive &&
        next.checkpoint.restoreEligible && !next.checkpoint.pending &&
        device_ && device_->gpuHealthy();
    result=std::move(next);
    return true;
}

PoolCheckpointStats GpuPoolWorld::checkpointStats() const {
    PoolCheckpointStats result;
    if(checkpointBudget_)result.budget=checkpointBudget_->stats();
    result.gpuDeviceHealthKnown=device_&&supportsSpectraCompute(*device_,false);
    if(result.gpuDeviceHealthKnown)
        result.gpuDeviceHealthy=device_->gpuHealthy();
    for(const auto& group:gpuGroups_) {
        if(!group.live())continue;
        const GpuCheckpointStatus state=group.particles->checkpointStatus();
        const ComputeStats& stats=group.particles->stats();
        result.requests+=stats.checkpointRequests;
        result.completed+=stats.checkpointCompleted;
        result.failed+=stats.checkpointFailed;
        result.budgetDenied+=stats.checkpointBudgetDenied;
        result.adaptiveBackoffs+=stats.checkpointAdaptiveBackoffs;
        result.adaptiveRecoveries+=stats.checkpointAdaptiveRecoveries;
        result.killedSlotsAwaitingFence+=state.killsAwaitingGpuFence;
        result.killedSlotsReclaimed+=stats.killedSlotsReclaimed;
        result.gpuDeviceUnhealthy+=stats.gpuDeviceUnhealthy;
        result.gpuKillUploadFailures+=stats.gpuKillUploadFailures;
        result.gpuStagingUploadFailures+=stats.gpuStagingUploadFailures;
        result.gpuComputeBeginFailures+=stats.gpuComputeBeginFailures;
        result.gpuResetFailures+=stats.gpuResetFailures;
        result.gpuPassOrderRejections+=stats.gpuPassOrderRejections;
        result.killScatterDispatches+=stats.gpuKillScatterDispatches;
        result.killIndexBytes+=stats.gpuKillIndexBytes;
        result.maximumCurrentIntervalFrames=std::max(
            result.maximumCurrentIntervalFrames,state.checkpointIntervalFrames);
        result.bytesReturned+=stats.checkpointBytesReturned;
        if(!state.gpuActive)continue;
        ++result.activeGroups;
        if(state.pending)++result.pendingGroups;
        if(state.stagingRecoveryPending)++result.stagingRecoveryGroups;
        if(!state.complete)++result.missingGroups;
        else if(state.fresh)++result.freshGroups;
        else ++result.staleGroups;
        if(state.restoreEligible)++result.restoreEligibleGroups;
        if(!presentationBlocked() && state.restoreEligible && !state.pending &&
           device_ && device_->gpuHealthy())
            ++result.exportReadyGroups;
    }
    return result;
}

bool GpuPoolWorld::isGpuEffect(const std::string& name) const {
    const auto it=bindings_.find(name);
    return it!=bindings_.end() && it->second.gpu &&
        it->second.gpuIndex<gpuGroups_.size() &&
        gpuGroups_[it->second.gpuIndex].live() &&
        gpuGroups_[it->second.gpuIndex].particles->gpuActive();
}

} // namespace aiverse::spectra
