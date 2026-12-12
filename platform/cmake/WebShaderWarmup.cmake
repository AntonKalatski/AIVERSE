# Web build option: which model shader programs link before the first map frame on browsers without
# KHR_parallel_shader_compile (Android Chrome). Set by aiversebuild from game.json
# packaging.targets.web.shaderWarmup; docs/startup-loading.md "Web shader warmup".
#   all               - every required type links during loading (default before 4.1.0)
#   visible           - only types in the first camera view; the rest link after the first frame
#   after-first-frame - nothing links during loading; draws and the post-load queue link them (default)
if(EMSCRIPTEN)
    set(AIVERSE_WEB_SHADER_WARMUP "after-first-frame" CACHE STRING "Web shader warmup: all, visible or after-first-frame")
    set_property(CACHE AIVERSE_WEB_SHADER_WARMUP PROPERTY STRINGS all visible after-first-frame)
    if(AIVERSE_WEB_SHADER_WARMUP STREQUAL "all")
        set(_aiverse_shader_warmup 0)
    elseif(AIVERSE_WEB_SHADER_WARMUP STREQUAL "visible")
        set(_aiverse_shader_warmup 1)
    elseif(AIVERSE_WEB_SHADER_WARMUP STREQUAL "after-first-frame")
        set(_aiverse_shader_warmup 2)
    else()
        message(FATAL_ERROR "AIVERSE_WEB_SHADER_WARMUP must be all, visible or after-first-frame")
    endif()
    set_property(SOURCE apps/client/ClientLoading.cpp APPEND PROPERTY
        COMPILE_DEFINITIONS AIVERSE_WEB_SHADER_WARMUP=${_aiverse_shader_warmup})
endif()
