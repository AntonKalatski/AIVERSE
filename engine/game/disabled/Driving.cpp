// Packaged clients only. Disable the grid-map driving host, not the
// shared vehicle ECS, controller, persistence or road geometry libraries.
#include "../Driving.h"
#include "../Systems.h"
#include <stdexcept>

namespace aiverse::game {
void Driving::setup(Simulation&,GameHost& m,const Json& rulesJson){
    m_=&m;
    rules_={};
    if(rulesJson["driving"].isObject())
        throw std::runtime_error("rules.driving: add driving (or auto) to packaging.engineModules");
}
void Driving::loadMap(Simulation&,const Json&,const Json&){}
bool Driving::command(Simulation&,const Command& cmd){return cmd.type==kCmdDirectControlEnter;}
void Driving::tick(Simulation&){}
void Driving::hash(Simulation&,Hasher&) const{}
void Driving::io(Simulation&,Archive&){}
const std::vector<DrivingDeck>* Driving::decks(Simulation&) const{return nullptr;}
const vehicles::VehicleDrive* Driving::carOf(Simulation&,Entity) const{return nullptr;}
Entity Driving::vehicleOf(Simulation&,Entity) const{return kNullEntity;}
const vehicles::VehicleDrive* Driving::car(Simulation&,Entity) const{return nullptr;}
Fixed Driving::speed(Simulation&,Entity) const{return {};}
bool Driving::setAutopilot(Simulation&,Entity,const lib::mechanics::VehicleInput&){return false;}
bool Driving::clearAutopilot(Simulation&,Entity){return false;}
bool Driving::setLocked(Simulation&,Entity,bool){return false;}
bool Driving::locked(Simulation&,Entity) const{return false;}
Entity Driving::enterTarget(Simulation&,Entity) const{return kNullEntity;}
int Driving::deckOf(Simulation&,Entity) const{return -1;}
int Driving::deckIndex(Simulation&,const std::string&) const{return -1;}
Fixed Driving::height(Simulation&,Entity) const{return {};}
bool Driving::setDeck(Simulation&,Entity,int){return false;}
bool Driving::racing(Simulation&) const{return false;}
void Driving::loadRace(Simulation&,const Json&,const Json& map){
    race_.reset();
    if(map.has("race"))
        throw std::runtime_error("map race: the cars are the vehicles of rules \"driving\"; this build requires the driving module");
}
lib::mechanics::RaceView Driving::raceView(Simulation&,uint8_t) const{return {};}
bool Driving::adopt(Simulation&,Entity,Fixed){return false;}
bool Driving::policeExit(Simulation&,Entity){return false;}
} // namespace aiverse::game
