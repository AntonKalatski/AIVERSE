#include "engine/data/Json.h"
extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}
#include <stdexcept>
#include <string>
#include <cstdio>
extern "C" int test_longjmp(void);
void loadBrokenMap();
namespace {
bool runLua(lua_State* L,const char* text,int status,const char* expected=nullptr){
    lua_settop(L,0);
    int actual=luaL_loadstring(L,text);
    if(actual==LUA_OK)actual=lua_pcall(L,0,1,0);
    if(actual!=status){std::fprintf(stderr,"Lua status: %d != %d\n",actual,status);return false;}
    if(expected){
        const char* message=lua_tostring(L,-1);
        if(!message||std::string(message).find(expected)==std::string::npos){
            std::fprintf(stderr,"Lua error message mismatch: %s\n",message?message:"(null)");return false;
        }
    }
    return true;
}
int nativeError(lua_State* L){return luaL_error(L,"native callback fixture");}
bool luaContract(){
    lua_State* L=luaL_newstate();if(!L)return false;
    LuaCtx ctx{};ctx.noFloats=1;
    *static_cast<LuaCtx**>(lua_getextraspace(L))=&ctx;
    luaL_openlibs(L);
    lua_pushcfunction(L,nativeError);lua_setglobal(L,"native_error");
    const bool ok=runLua(L,"return 6*7",LUA_OK)&&lua_tointeger(L,-1)==42
        &&runLua(L,"local =",LUA_ERRSYNTAX)
        &&runLua(L,"error('script runtime fixture')",LUA_ERRRUN,"script runtime fixture")
        &&runLua(L,"native_error()",LUA_ERRRUN,"native callback fixture")
        &&runLua(L,"local a,b=7,2; return a/b",LUA_ERRRUN,"float arithmetic is not allowed")
        &&runLua(L,"return 7//2",LUA_OK)&&lua_tointeger(L,-1)==3;
    lua_close(L);return ok;
}
}
int main(){
    if(test_longjmp()!=7)return 1;
    if(!luaContract())return 2;
    if(aiverse::Json::parse(R"({"seed":330})").getInt("seed")!=330)return 3;
#ifdef TEST_WASM_EXCEPTIONS
    bool caught=false;
    try{loadBrokenMap();}
    catch(const std::exception& e){caught=std::string(e.what())=="broken map fixture";}
    if(!caught)return 4;
    caught=false;
    try{(void)aiverse::Json::parse("{ broken");}
    catch(const aiverse::JsonError& e){caught=std::string(e.what()).find("JSON error at")!=std::string::npos;}
    if(!caught)return 5;
    // The same VM ABI remains usable after native C++ exception unwinding.
    if(!luaContract()||aiverse::Json::parse(R"({"seed":331})").getInt("seed")!=331)return 6;
#endif
    std::puts("PASS Web exception, C longjmp, engine JSON and vendored Lua recovery ABI");
    return 0;
}
