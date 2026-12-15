// Career ladder adapter for packaged clients built without the "careers" engine module
// (packaging.engineModules, CMake AIVERSE_GAME_WITH_CAREERS=OFF). Careers stay inactive, exactly like
// rules without "careers"; rules with that block fail at match start with a readable error. The Lua
// table `career` keeps only active() (false).
#include "../Career.h"
#include "../ScriptInternal.h"
#include <stdexcept>

namespace aiverse::game {
namespace {
[[noreturn]] void missingModule() {
    throw std::runtime_error("rules.careers: this client was built without the careers module; "
                             "add \"careers\" (or \"auto\") to packaging.engineModules in game.json");
}
} // namespace

CareerRules parseCareers(const Json& j) {
    if (j.isObject()) missingModule();
    return {};
}
void setupCareers(Simulation&, const Json& rulesJson) {   // nothing is set: careerRules() stays null
    if (rulesJson["careers"].isObject()) missingModule();
}
const CareerRules* careerRules(const World&) { return nullptr; }
bool careerCommand(Simulation&, const Command&) { return false; }
void hashCareers(Simulation&, Hasher&) {}
void ioCareers(Simulation&, Archive&) {}
int careerIndex(const World&, const std::string&) { return -1; }
const CareerProgress* careerProgress(const World&, uint8_t, int) { return nullptr; }
int careerRank(const World&, uint8_t, int) { return -1; }
bool careerHasPerk(const World&, uint8_t, const std::string&) { return false; }
bool careerJoin(World&, uint8_t, int) { return false; }
bool careerLeave(World&, uint8_t, int) { return false; }
int careerAdd(World&, uint8_t, int, Real) { return 0; }
Json careerSave(const World&, uint8_t) { return Json(); }
void careerLoad(World&, uint8_t, const Json&) {}
void careerClear(World&, uint8_t) {}

namespace script {
namespace {
int kActive(lua_State* L, Vm&) { lua_pushboolean(L, 0); return 1; }
} // namespace
void openCareerApi(Vm& vm) {
    lua_State* L = vm.L;
    static const luaL_Reg queries[] = {{"active", bindQ<kActive>}, {nullptr, nullptr}};
    luaL_newlib(L, queries);
    lua_setglobal(L, "career");
}
} // namespace script

} // namespace aiverse::game
