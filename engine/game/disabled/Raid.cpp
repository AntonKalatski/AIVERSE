// Packaged clients only. Keep the inactive raid contract; generic items,
// inventories and the shared raider queries remain available.
#include "../Systems.h"
#include "../GameData.h"
#include "../ScriptInternal.h"
#include <stdexcept>

namespace aiverse::game {
namespace {
[[noreturn]] void missingRaid(){
    throw std::runtime_error("Raid rules require the raid module; add raid (or auto) to packaging.engineModules");
}
}
void loadRaidRules(Rules&,const Json& j){if(!j["raid"].isNull())missingRaid();}
RaidRules raidRulesForMap(const Rules& r,const Json& map){
    if(r.raid.enabled||!map["raid"].isNull())missingRaid();
    return r.raid;
}
void Raid::setup(Simulation&,GameHost& m,const Json& map){m_=&m;R_=raidRulesForMap(m.rules(),map);}
void Raid::tick(Simulation&){}
void Raid::hash(Simulation&,Hasher&) const{}
void Raid::io(Simulation&,Archive&){}
bool Raid::command(Simulation&,const Command&){return true;}
RaidStore* Raid::store(Simulation&) const{return nullptr;}
bool Raid::canUsePoint(Simulation&,uint8_t,int) const{return false;}
bool Raid::objectiveDone(Simulation&,uint8_t,int) const{return false;}
int64_t Raid::securedValue(const RaidPlayer& p) const{
    int64_t value=0;
    for(size_t i=0;i<p.securedRes.size();++i)value+=p.securedRes[i].toInt();
    return value;
}
std::string Raid::receiptJson(Simulation&,const RaidPlayer&) const{missingRaid();}
bool Raid::extract(Simulation&,uint8_t,int){return false;}
bool Raid::resolve(Simulation&,uint8_t,RaidStatus){return false;}
void Raid::progress(Simulation&,uint8_t,int,int){}
int Raid::spawnLoot(Simulation&,int,Vec3,uint8_t){return 0;}
bool Raid::give(Simulation&,uint8_t,int,int,bool){return false;}
void raidBotThink(Simulation&,GameCore&,uint8_t){}
namespace script {
namespace {
int inactive(lua_State* L,Vm&){lua_pushboolean(L,0);return 1;}
int nilValue(lua_State* L,Vm&){lua_pushnil(L);return 1;}
int empty(lua_State* L,Vm&){lua_newtable(L);return 1;}
int unavailable(lua_State*,Vm& vm){return fail(vm,"the game has no raid (rules \"raid\")");}
}
void openRaidApi(Vm& vm){
    lua_State* L=vm.L;
    static const luaL_Reg queries[]={
        {"active",bindQ<inactive>},{"phase",bindQ<nilValue>},{"time_left",bindQ<nilValue>},
        {"players",bindQ<empty>},{"player",bindQ<unavailable>},{"points",bindQ<empty>},
        {"point",bindQ<unavailable>},{"can_use",bindQ<unavailable>},{"receipt",bindQ<unavailable>},{nullptr,nullptr}};
    static const luaL_Reg actions[]={
        {"extract",bind<unavailable>},{"fail",bind<unavailable>},{"progress",bind<unavailable>},
        {"complete",bind<unavailable>},{"give",bind<unavailable>},{"spawn_loot",bind<unavailable>},{nullptr,nullptr}};
    luaL_newlib(L,queries);
    if(vm.mode==Mode::Sim)luaL_setfuncs(L,actions,0);
    lua_setglobal(L,"raid");
}
}
} // namespace aiverse::game
