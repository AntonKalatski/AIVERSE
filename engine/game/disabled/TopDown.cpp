// Packaged clients only. Keep the inactive direct-control API and reject
// any authored active rules; shared input math is in TopDownInput.cpp.
#include "../TopDown.h"
#include "../Systems.h"
#include <stdexcept>

namespace aiverse::game {
TopDownRules TopDown::parse(const Json& j,const std::vector<std::string>&){
    if(j.isObject())throw std::runtime_error("rules.topDown: direct-control is not in this build; add direct-control (or auto) to packaging.engineModules");
    return {};
}
void TopDown::setup(Simulation&,GameHost& m,const Json& rulesJson){m_=&m;rules_=parse(rulesJson["topDown"],{});}
bool TopDown::command(Simulation&,const Command& cmd){return cmd.type==kCmdTopDown||cmd.type==kCmdTopDownAbility;}
void TopDown::tick(Simulation&){}
void TopDown::hash(Simulation&,Hasher&) const{}
void TopDown::io(Simulation&,Archive&){}
TopDownStore* TopDown::store(Simulation&) const{return nullptr;}
Entity TopDown::heroOf(Simulation&,uint8_t) const{return kNullEntity;}
bool TopDown::isHero(Simulation&,Entity) const{return false;}
bool TopDown::heroVelocity(Simulation&,Entity,Vec3&) const{return false;}
bool TopDown::botCommand(Simulation&,uint8_t,Command&){return false;}
bool TopDown::steerCommand(Simulation&,uint8_t,Vec3,Fixed,Command&,Fixed){return false;}
Fixed TopDown::botOrbRange(Simulation&,uint8_t) const{return rules_.bot.orbRange;}
bool TopDown::botPickupGoal(Simulation&,uint8_t,Vec3&,Fixed&) const{return false;}
bool TopDown::reachable(Simulation&,Entity,Vec3) const{return true;}
std::vector<Entity> TopDown::squadOf(Simulation&,uint8_t) const{return {};}
bool TopDown::isFollower(Simulation&,Entity) const{return false;}
Fixed TopDown::escapeBudget(Simulation&,uint8_t) const{return {};}
bool TopDown::escapeAllowed(Simulation&,uint8_t,Vec3,std::string* why) const{if(why)*why="escape is off";return false;}
uint32_t TopDown::escapeReadyAt(Simulation&,uint8_t) const{return 0;}
Vec3 TopDown::squadSlot(Simulation&,Vec3 centre,int32_t,int,int,Fixed) const{return centre;}
std::vector<TopDown::AimCandidate> TopDown::aimCandidates(Simulation&,uint8_t,Fixed) const{return {};}
} // namespace aiverse::game
