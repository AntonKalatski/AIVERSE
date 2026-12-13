# Bunker Wars computer player tests: the module sources compiled into one test executable with the engine core.
add_executable(aiverse_bunker_wars_tests BwAITests.cpp
    ../native/bw-ai/BwAI.cpp ../native/bw-ai/BwAIBots.cpp ../native/bw-ai/BwAIData.cpp ../native/bw-ai/BwAIScript.cpp
    ../native/bw-ai/BwAISkills.cpp ../native/bw-ai/BwAIWorld.cpp)
target_include_directories(aiverse_bunker_wars_tests PRIVATE "${PROJECT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(aiverse_bunker_wars_tests PRIVATE aiverse_game)
target_compile_definitions(aiverse_bunker_wars_tests PRIVATE AIVERSE_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME bunker_wars_ai COMMAND aiverse_bunker_wars_tests)
