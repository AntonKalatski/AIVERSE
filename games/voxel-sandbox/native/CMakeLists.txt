# Voxel sandbox game (docs/voxel.md, skills/workflow/aiverse-voxel-game): module + session, dedicated server,
# desktop client, tests. The voxel library packages come from libraries/catalog.json (AIVERSE::lib_voxel_*).
# Game code outside the engine (games/README.md): the engine core never names it; VoxelHostRegistration.cpp
# registers its systems with the one game host (engine/game/HostSystems.h).
set(VOXEL_GAME_DIR "${CMAKE_CURRENT_LIST_DIR}/..")
set(AIVERSE_VOXEL_LIBS AIVERSE::lib_voxel_world AIVERSE::lib_voxel_light AIVERSE::lib_voxel_mesh AIVERSE::lib_voxel_gen
    AIVERSE::lib_voxel_ticks AIVERSE::lib_voxel_nav AIVERSE::lib_voxel_replication)
add_library(aiverse_voxelgame STATIC VoxelGame.cpp VoxelSession.cpp)
target_link_libraries(aiverse_voxelgame PUBLIC aiverse_engine aiverse_net ${AIVERSE_VOXEL_LIBS})
# Sessions build their Simulation on game::GameCore (the one host).
target_link_libraries(aiverse_voxelgame PUBLIC aiverse_game)
target_include_directories(aiverse_voxelgame PUBLIC ${PROJECT_SOURCE_DIR})
add_library(AIVERSE::voxelgame ALIAS aiverse_voxelgame)
if(AIVERSE_GAME_WITH_VOXEL_SYSTEMS)
    # Every program that links the game host gets the registration object; it references makeVoxelHost(), which
    # pulls the module out of the static library. The object only needs the engine headers (no link to
    # aiverse_game, which would make a cycle through these interface sources).
    add_library(aiverse_voxelgame_registration OBJECT VoxelHostRegistration.cpp)
    target_link_libraries(aiverse_voxelgame_registration PRIVATE aiverse_engine)
    target_include_directories(aiverse_voxelgame_registration PRIVATE ${PROJECT_SOURCE_DIR})
    target_sources(aiverse_game INTERFACE $<TARGET_OBJECTS:aiverse_voxelgame_registration>)
    target_link_libraries(aiverse_game INTERFACE aiverse_voxelgame)
else()
    # Packaged client without the module: voxel projects are refused with the packaging.engineModules message.
    add_library(aiverse_voxelgame_registration OBJECT VoxelHostDisabled.cpp)
    target_link_libraries(aiverse_voxelgame_registration PRIVATE aiverse_engine)
    target_include_directories(aiverse_voxelgame_registration PRIVATE ${PROJECT_SOURCE_DIR})
    target_sources(aiverse_game INTERFACE $<TARGET_OBJECTS:aiverse_voxelgame_registration>)
endif()
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_voxel_game_tests ${VOXEL_GAME_DIR}/tests/game_tests.cpp)
    target_link_libraries(aiverse_voxel_game_tests PRIVATE aiverse_voxelgame)
    add_test(NAME voxel_game COMMAND aiverse_voxel_game_tests ${PROJECT_SOURCE_DIR})
    if(TARGET aiverse_headless)   # bot match runner on a voxel project (GameCore host systems, grid bots idle)
        add_test(NAME voxel_bot_match COMMAND aiverse_headless --project ${AIVERSE_TEMPLATES_DIR}/voxel_sandbox --seed 1 --max-seconds 10)
        # Debug options that read the grid state: --dump skips it, the benchmarks refuse voxel projects.
        add_test(NAME voxel_bot_match_dump COMMAND aiverse_headless --project ${AIVERSE_TEMPLATES_DIR}/voxel_sandbox --seed 1 --max-seconds 2 --dump)
        add_test(NAME voxel_bench_refused COMMAND aiverse_headless --project ${AIVERSE_TEMPLATES_DIR}/voxel_sandbox --seed 1 --bench-paths 10)
        set_tests_properties(voxel_bench_refused PROPERTIES PASS_REGULAR_EXPRESSION "not supported on voxel projects")
    endif()
endif()
if(AIVERSE_BUILD_SERVER AND NOT EMSCRIPTEN)
    add_executable(aiverse_voxel_server ${VOXEL_GAME_DIR}/apps/server.cpp)
    target_link_libraries(aiverse_voxel_server PRIVATE aiverse_voxelgame)
    if(AIVERSE_BUILD_TESTS)
        add_test(NAME voxel_server COMMAND aiverse_voxel_server --project ${AIVERSE_TEMPLATES_DIR}/voxel_sandbox --ticks 100 --loopback --port 27290)
    endif()
endif()
# Voxel projects run in the one game client (apps/client/main.cpp: game.json "module" "voxel").
if(TARGET aiverse_client AND AIVERSE_DESKTOP AND NOT AIVERSE_SCENE_CLIENT AND AIVERSE_GAME_WITH_VOXEL_SYSTEMS)
    target_sources(aiverse_client PRIVATE ${VOXEL_GAME_DIR}/apps/client.cpp view/VoxelView.cpp)
    target_compile_definitions(aiverse_client PRIVATE AIVERSE_CLIENT_VOXEL=1)
    target_link_libraries(aiverse_client PRIVATE aiverse_voxelgame)
endif()
