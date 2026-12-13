// Opt-in installation of the seven universal World Processes ECS systems.
// No per-game branches or second authoritative simulation state.
#pragma once
#include "engine/world/MorphEcs.h"
#include "CrowdEcs.h"
#include "CrowdRoutes.h"
#include "ImprintEcs.h"
#include "ImprintTrails.h"
#include "ImprintCrowdBridge.h"
#include "CircuitEcs.h"
#include "CircuitDevices.h"
#include "GranularEcs.h"
#include "EvolveEcs.h"
#include "EvolveArea.h"
#include "EvolvePhysisBridge.h"
#include "SocietyEcs.h"
#include "SocietyNpcTriggers.h"
#include "engine/data/Json.h"
#include <stdexcept>
#include <string>
#include <utility>

namespace aiverse::lib::worldprocess {
struct SuiteFlags {
    bool morph=false,crowd=false,imprint=false,circuit=false;
    bool granular=false,evolve=false,society=false;
    bool morphGravity=false,aetherStratification=false,crowdGravitySupport=false;
    bool any()const {
        return morph||crowd||imprint||circuit||granular||evolve||society||morphGravity||aetherStratification||crowdGravitySupport;
    }
};
inline SuiteFlags suiteFlags(const Json& json) {
    if(!json.isObject())throw std::invalid_argument("World Processes suite config must be an object");
    SuiteFlags f;
    for(const auto& [key,value]:json.members()){
        if(value.type()!=Json::Type::Bool)
            throw std::invalid_argument("World Processes suite flag must be Boolean: "+key);
        if(key=="morph")f.morph=value.boolean();
        else if(key=="morphGravity")f.morphGravity=value.boolean();
        else if(key=="aetherStratification")f.aetherStratification=value.boolean();
        else if(key=="crowdGravitySupport")f.crowdGravitySupport=value.boolean();
        else if(key=="crowd")f.crowd=value.boolean();
        else if(key=="imprint")f.imprint=value.boolean();
        else if(key=="circuit")f.circuit=value.boolean();
        else if(key=="granular")f.granular=value.boolean();
        else if(key=="evolve")f.evolve=value.boolean();
        else if(key=="society")f.society=value.boolean();
        else throw std::invalid_argument("Unknown World Processes suite flag: "+key);
    }
    f.morph|=f.morphGravity;
    f.crowd|=f.crowdGravitySupport;
    return f;
}
using ImprintTrailInstaller=void(*)(Simulation&);
using CrowdInstaller=void(*)(Simulation&);
using EvolveAreaInstaller=void(*)(Simulation&);
using GranularInstaller=void(*)(Simulation&);
using MorphGravityInstaller=void(*)(Simulation&);
using AetherStratificationInstaller=void(*)(Simulation&);
inline void installSuite(Simulation& sim,SuiteFlags flags,ImprintTrailInstaller trails=nullptr,CrowdInstaller crowdInstaller=nullptr,EvolveAreaInstaller areas=nullptr,GranularInstaller granularInstaller=nullptr,MorphGravityInstaller morphGravityInstaller=nullptr) {
    if(flags.crowdGravitySupport&&!crowdInstaller)
        throw std::invalid_argument("CROWD gravity support requires a native surface owner");
    flags.crowd|=flags.crowdGravitySupport;
    // Order is stable across game/server/editor builds. Integrations can
    // place their own producer systems before this opt-in installation.
    if(flags.morphGravity){
        if(!morphGravityInstaller)throw std::invalid_argument("MORPH gravity requires a native frame owner");
        morphGravityInstaller(sim);
    }else if(flags.morph)morph::install(sim);
    if(flags.crowd){
        if(crowdInstaller)crowdInstaller(sim);
        else {crowd::installRoutes(sim);crowd::install(sim);}
    }
    if(flags.imprint){
        if(trails)trails(sim);
        else {
            if(flags.crowd)installCrowdFootprints(sim);
            imprint::installTrails(sim);
        }
        imprint::install(sim);
    }
    if(flags.circuit){
        circuit::registerDevicePersistence(sim);
        circuit::installSwitches(sim);
        circuit::install(sim);
        circuit::installDevices(sim);
    }
    if(flags.granular){
        if(granularInstaller)granularInstaller(sim);else granular::install(sim);
    }
    if(flags.evolve){
        if(areas)areas(sim);else evolve::registerAreaPersistence(sim);
        evolve::registerClimatePersistence(sim);
        evolve::installClimateBridge(sim);
        evolve::install(sim);
    }
    if(flags.society){
        society::registerNpcTriggerPersistence(sim);
        society::install(sim);
        society::installNpcTriggers(sim);
    }
}
inline void installSuite(Simulation& sim,const Json& config){
    installSuite(sim,suiteFlags(config));
}
} // namespace aiverse::lib::worldprocess
