# Bunker Wars computer player (rules "ai": {"controller": "bw"}). A Bunker Wars project adds this directory from
# its own native/CMakeLists.txt:
#   add_subdirectory("${AIVERSE_NATIVE_ENGINE_ROOT}/games/bunker-wars/native/bw-ai" bw-ai)
aiverse_native_module(ID bw_ai VERSION 1 ENTRY createBwAIModule SOURCES
    BwAIModule.cpp BwAI.cpp BwAIBots.cpp BwAIData.cpp BwAIScript.cpp BwAISkills.cpp BwAIWorld.cpp)
