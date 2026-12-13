// Packaged clients only. Keep the inactive direct-control API and reject
// any authored active rules; shared input math is in DirectControlInput.cpp.
#include "../DirectControl.h"
#include "../Systems.h"
#include <stdexcept>

namespace aiverse::game {
DirectControlRules DirectControl::parse(const Json& j,const std::vector<std::string>&){
    if(j.isObject())throw std::runtime_error("rules.topDown: direct-control is not in this build; add direct-control (or auto) to packaging.engineModules");
    return {};
}
void DirectControl::setup(Simulation&,GameHost& m,const Json& rulesJson){m_=&m;rules_=parse(rulesJson["topDown"],{});}
bool DirectControl::command(Simulation&,const Command& cmd){return cmd.type==kCmdDirectControl||cmd.type==kCmdDirectControlAbility;}
void DirectControl::tick(Simulation&){}
void DirectControl::hash(Simulation&,Hasher&) const{}
void DirectControl::io(Simulation&,Archive&){}
DirectControlStore* DirectControl::store(Simulation&) const{return nullptr;}
Entity DirectControl::heroOf(Simulation&,uint8_t) const{return kNullEntity;}
bool DirectControl::isHero(Simulation&,Entity) const{return false;}
bool DirectControl::heroVelocity(Simulation&,Entity,Vec3&) const{return false;}
bool DirectControl::botCommand(Simulation&,uint8_t,Command&){return false;}
bool DirectControl::steerCommand(Simulation&,uint8_t,Vec3,Fixed,Command&,Fixed){return false;}
Fixed DirectControl::botOrbRange(Simulation&,uint8_t) const{return rules_.bot.orbRange;}
bool DirectControl::botPickupGoal(Simulation&,uint8_t,Vec3&,Fixed&) const{return false;}
bool DirectControl::reachable(Simulation&,Entity,Vec3) const{return true;}
std::vector<Entity> DirectControl::squadOf(Simulation&,uint8_t) const{return {};}
bool DirectControl::isFollower(Simulation&,Entity) const{return false;}
Fixed DirectControl::escapeBudget(Simulation&,uint8_t) const{return {};}
bool DirectControl::escapeAllowed(Simulation&,uint8_t,Vec3,std::string* why) const{if(why)*why="escape is off";return false;}
uint32_t DirectControl::escapeReadyAt(Simulation&,uint8_t) const{return 0;}
Vec3 DirectControl::squadSlot(Simulation&,Vec3 centre,int32_t,int,int,Fixed) const{return centre;}
std::vector<DirectControl::AimCandidate> DirectControl::aimCandidates(Simulation&,uint8_t,Fixed) const{return {};}
} // namespace aiverse::game
