# Shared vendored Lua target: same C ABI, sources and platform defines in engine and WASM probes.
set(_aiverse_lua_dir "${CMAKE_CURRENT_LIST_DIR}/../../third_party/lua")
set(AIVERSE_LUA_SRC lapi.c lauxlib.c lbaselib.c lcode.c lcorolib.c lctype.c ldebug.c ldo.c ldump.c lfunc.c lgc.c
    llex.c lmathlib.c lmem.c lobject.c lopcodes.c lparser.c lstate.c lstring.c lstrlib.c ltable.c ltablib.c
    ltm.c lundump.c lutf8lib.c lvm.c lzio.c aiverse_lua.c)
list(TRANSFORM AIVERSE_LUA_SRC PREPEND "${_aiverse_lua_dir}/")
add_library(aiverse_lua STATIC ${AIVERSE_LUA_SRC})
target_include_directories(aiverse_lua PUBLIC "${_aiverse_lua_dir}")
set_target_properties(aiverse_lua PROPERTIES LINKER_LANGUAGE C)
if(MSVC)
    target_compile_options(aiverse_lua PRIVATE /W0)
else()
    target_compile_options(aiverse_lua PRIVATE -w)
endif()
# os library for the UI / meta-screen Lua (engine/ui/UiLua.cpp: clocks and dates only, the dangerous
# functions are removed there); simulation states never open it
target_sources(aiverse_lua PRIVATE "${_aiverse_lua_dir}/loslib.c")
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    target_compile_definitions(aiverse_lua PRIVATE LUA_USE_IOS)   # no system() on iOS
endif()
if(UNIX)
    target_compile_definitions(aiverse_lua PRIVATE LUA_USE_POSIX)  # os.tmpname via mkstemp (the linker warns about tmpnam)
endif()
unset(_aiverse_lua_dir)
