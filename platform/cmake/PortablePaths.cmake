# Packaged builds must not carry configure-time paths of the machine that built them (path privacy rule,
# AGENTS.md): the source tree, the build tree or the user's home. AIVERSE_PORTABLE_PATHS=ON (set by the
# release packaging, docs/agents/contracts/release-site.md §8):
#   - AIVERSE_BAKED_SOURCE_DIR is empty, so AIVERSE_SOURCE_DIR / AIVERSE_STUDIO_SOURCE_DIR are "" and
#     platform::resolveEngineDir finds the engine next to the executable;
#   - AIVERSE_TEMPLATES_DIR is not compiled in (platform::templatesDir resolves it from the environment);
#   - __FILE__ and debug info name files relative to the source tree (build tree as build/).
# tools/release/package_engine.py refuses to package binaries that still contain such paths.
option(AIVERSE_PORTABLE_PATHS "Bake no source, build or home paths into binaries (release packages)" OFF)
if(AIVERSE_PORTABLE_PATHS)
    set(AIVERSE_BAKED_SOURCE_DIR "")
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        add_compile_options("-ffile-prefix-map=${PROJECT_SOURCE_DIR}/=" "-ffile-prefix-map=${CMAKE_BINARY_DIR}/=build/")
    elseif(MSVC)
        file(TO_NATIVE_PATH "${PROJECT_SOURCE_DIR}/" _aiverse_src_native)
        file(TO_NATIVE_PATH "${CMAKE_BINARY_DIR}/" _aiverse_bin_native)
        add_compile_options("/d1trimfile:${_aiverse_bin_native}" "/d1trimfile:${_aiverse_src_native}")
    endif()
else()
    set(AIVERSE_BAKED_SOURCE_DIR "${PROJECT_SOURCE_DIR}")
endif()
