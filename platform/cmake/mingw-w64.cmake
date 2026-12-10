# Cross-compile for Windows x64 with MinGW-w64 (apt install mingw-w64 / brew install mingw-w64).
#   cmake -S . -B build/windows-mingw -G Ninja -DCMAKE_TOOLCHAIN_FILE=platform/cmake/mingw-w64.cmake
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(AIVERSE_MINGW_PREFIX x86_64-w64-mingw32 CACHE STRING "MinGW-w64 target triple")
set(CMAKE_C_COMPILER   ${AIVERSE_MINGW_PREFIX}-gcc)
set(CMAKE_CXX_COMPILER ${AIVERSE_MINGW_PREFIX}-g++)
set(CMAKE_RC_COMPILER  ${AIVERSE_MINGW_PREFIX}-windres)
# Headers and libraries come only from the MinGW sysroot, <dir>/<triple> next to the compiler's bin
# (Debian/Ubuntu: /usr/x86_64-w64-mingw32; Homebrew: .../toolchain-x86_64/x86_64-w64-mingw32). Without a root
# path the ONLY modes below fall back to the host's /usr/include and /usr/lib.
if(NOT CMAKE_FIND_ROOT_PATH)
    find_program(AIVERSE_MINGW_CXX_PATH ${CMAKE_CXX_COMPILER})
    if(AIVERSE_MINGW_CXX_PATH)
        file(REAL_PATH "${AIVERSE_MINGW_CXX_PATH}" _aiverse_mingw_cxx)
        get_filename_component(_aiverse_mingw_bin "${_aiverse_mingw_cxx}" DIRECTORY)
        get_filename_component(_aiverse_mingw_root "${_aiverse_mingw_bin}/../${AIVERSE_MINGW_PREFIX}" ABSOLUTE)
        set(CMAKE_FIND_ROOT_PATH "${_aiverse_mingw_root}")
    endif()
endif()
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
# A self-contained .exe: no libstdc++/libgcc/winpthread DLLs next to it.
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static -static-libgcc -static-libstdc++")
# Tests and headless run under Wine in CI.
set(CMAKE_CROSSCOMPILING_EMULATOR wine CACHE STRING "")
