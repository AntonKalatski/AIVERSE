// Packaged clients only. Match the inactive full module's public behavior,
// including command consumption and Lua query shape, without perk machinery.
#include "../Progression.h"
#include "../GameHost.h"
#include "../ScriptInternal.h"
#include "../../core/Archive.h"
#include <algorithm>
#include <stdexcept>

namespace aiverse::game {
namespace {
[[noreturn]] void missingModule(){
    throw std::runtime_error("rules.progression: this client was built without the progression module; "
                             "add \"progression\" (or \"auto\") to packaging.engineModules in game.json");
}
}
void loadProgressionRules(Rules&,const Json& rules,EffectParser&){
    if(!rules["progression"].isNull())missingModule();
}
const ProgUnit* ProgressionStore::find(Entity e) const {
    const uint64_t k=e.packed();
    auto it=std::lower_bound(units.begin(),units.end(),k,
        [](const ProgUnit& u,uint64_t key){return u.entity<key;});
    return it!=units.end()&&it->entity==k?&*it:nullptr;
}
void Progression::setup(Simulation&,GameHost& m,const Json&){
    R_=nullptr;m_=&m;
    if(m.rules().progression&&m.rules().progression->enabled)missingModule();
}
void Progression::tick(Simulation&){}
void Progression::hash(Simulation&,Hasher&) const {}
void Progression::io(Simulation&,Archive& a){a.fail();}
bool Progression::command(Simulation&,const Command& cmd){return cmd.type==kCmdProgression;}
ProgressionStore* Progression::store(Simulation&) const {return nullptr;}
bool Progression::botCommand(Simulation&,uint8_t,Command&) const {return false;}
bool Progression::botGoal(Simulation&,uint8_t,Vec3&,Fixed&,Fixed) const {return false;}
void Progression::modStat(Simulation&,Entity,Stat,Fixed&) const {}
Fixed Progression::damage(Simulation&,Entity,Entity,Fixed amount,bool* critical) const {
    if(critical)*critical=false;
    return amount;
}
int16_t Progression::hitPayload(Simulation&,Entity) const {return -1;}
void Progression::beforeShot(Simulation&,Projectile&) const {}
void Progression::afterShot(Simulation&,Projectile&) const {}
void Progression::onShot(Simulation&,Entity){}
int Progression::fireCount(Simulation&,Entity) const {return 1;}
bool Progression::pausesGameplay(Simulation&) const {return false;}
const projectile::ProjectileFlight* Progression::variantFlight(int) const {return nullptr;}
const lib::mechanics::PlayerProgress* Progression::progress(Simulation&,uint8_t) const {return nullptr;}
Entity Progression::heroOf(Simulation&,uint8_t) const {return {};}
int64_t Progression::statOf(Simulation&,Entity,int64_t,int64_t base) const {return base;}
bool Progression::grantXp(Simulation&,uint8_t,int64_t,bool){return false;}
bool Progression::grantPerk(Simulation&,uint8_t,int64_t,int){return false;}
bool Progression::choose(Simulation&,uint8_t,uint32_t,int){return false;}
bool Progression::reroll(Simulation&,uint8_t,uint32_t){return false;}
bool Progression::open(Simulation&,uint8_t){return false;}
bool Progression::close(Simulation&,uint8_t){return false;}
Entity Progression::spawnSlot(Simulation&,uint8_t,int,Vec3,bool){return {};}
bool Progression::atCircle(Simulation&,uint8_t) const {return false;}

namespace script {
namespace {
int inactive(lua_State* L,Vm&){lua_pushboolean(L,0);return 1;}
int empty(lua_State* L,Vm&){lua_newtable(L);return 1;}
int noUnit(lua_State* L,Vm&){lua_pushnil(L);return 1;}
int unavailable(lua_State*,Vm& vm){return fail(vm,"the game has no progression (rules \"progression\")");}
}
void openProgressionApi(Vm& vm){
    lua_State* L=vm.L;
    static const luaL_Reg queries[]={
        {"active",bindQ<inactive>},{"players",bindQ<empty>},{"player",bindQ<unavailable>},
        {"offer",bindQ<unavailable>},{"orbs",bindQ<empty>},{"points",bindQ<empty>},
        {"stat",bindQ<unavailable>},{"unit",bindQ<noUnit>},{nullptr,nullptr}};
    static const luaL_Reg actions[]={
        {"grant_xp",bind<unavailable>},{"grant_perk",bind<unavailable>},
        {"clear_perks",bind<unavailable>},{"choose",bind<unavailable>},
        {"reroll",bind<unavailable>},{"open",bind<unavailable>},{"close",bind<unavailable>},
        {"magnet",bind<unavailable>},{"spawn_orb",bind<unavailable>},{nullptr,nullptr}};
    luaL_newlib(L,queries);
    if(vm.mode==Mode::Sim)luaL_setfuncs(L,actions,0);
    lua_setglobal(L,"progression");
}
}
}
