# Windows shell of the HTML5 Studio: Win32 window + WebView2 UI + Vulkan Scene / Game views (win/Main.cpp)
# around the shared StudioHost. Included from apps/studio-native/CMakeLists.txt.
#   Output: AiverseStudio.exe + WebView2Loader.dll + studio-web/ (the built UI) in one folder.
#   Needs WebView2 and either a Vulkan driver or OpenGL 3.3 core.
#   aiverse_runtime propagates the optional Vulkan target and its compile definition.
include(FetchContent)

# WebView2 SDK: headers + WebView2Loader.dll from the NuGet package (loaded at run time, so MSVC and MinGW link alike).
set(AIVERSE_WEBVIEW2_VERSION "1.0.3485.44" CACHE STRING "Microsoft.Web.WebView2 NuGet package version")
set(AIVERSE_WEBVIEW2_DIR "" CACHE PATH "Unpacked Microsoft.Web.WebView2 package (empty: download it from NuGet)")
if(NOT AIVERSE_WEBVIEW2_DIR)
    set(_aiverse_wv2_hash "")
    if(AIVERSE_WEBVIEW2_VERSION STREQUAL "1.0.3485.44")
        set(_aiverse_wv2_hash URL_HASH SHA256=bc09150b179246ac90189649b13be8e6b11b3ac200e817e18df106e1f3cf489e)
    endif()
    FetchContent_Declare(aiverse_webview2
        URL "https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/${AIVERSE_WEBVIEW2_VERSION}/microsoft.web.webview2.${AIVERSE_WEBVIEW2_VERSION}.nupkg"
        ${_aiverse_wv2_hash}
        DOWNLOAD_NAME webview2.zip # a .nupkg is a zip; the extension tells CMake to unpack it
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
    FetchContent_MakeAvailable(aiverse_webview2)
    set(AIVERSE_WEBVIEW2_DIR "${aiverse_webview2_SOURCE_DIR}")
endif()
if(CMAKE_GENERATOR_PLATFORM MATCHES "^[Aa][Rr][Mm]64$" OR CMAKE_SYSTEM_PROCESSOR MATCHES "^(ARM64|arm64|aarch64)$")
    set(_aiverse_wv2_arch arm64)
else()
    set(_aiverse_wv2_arch x64)
endif()
set(_aiverse_wv2_loader "${AIVERSE_WEBVIEW2_DIR}/build/native/${_aiverse_wv2_arch}/WebView2Loader.dll")
if(NOT EXISTS "${AIVERSE_WEBVIEW2_DIR}/build/native/include/WebView2.h" OR NOT EXISTS "${_aiverse_wv2_loader}")
    message(FATAL_ERROR "WebView2 SDK not found in ${AIVERSE_WEBVIEW2_DIR}")
endif()

# SQLite for the asset GUID index: MSVC uses Windows' own winsqlite3 (Windows 10+); other compilers build the
# amalgamation (AIVERSE_SQLITE_AMALGAMATION_DIR, or downloaded from sqlite.org).
if(MSVC)
    add_library(aiverse_studio_sqlite INTERFACE)
    target_compile_definitions(aiverse_studio_sqlite INTERFACE AIVERSE_WINSQLITE=1)
    target_link_libraries(aiverse_studio_sqlite INTERFACE winsqlite3)
else()
    set(AIVERSE_SQLITE_AMALGAMATION_DIR "" CACHE PATH "Folder with sqlite3.c and sqlite3.h (empty: download from sqlite.org)")
    if(NOT AIVERSE_SQLITE_AMALGAMATION_DIR)
        FetchContent_Declare(aiverse_sqlite
            URL "https://www.sqlite.org/2025/sqlite-amalgamation-3500400.zip"
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
        FetchContent_MakeAvailable(aiverse_sqlite)
        set(AIVERSE_SQLITE_AMALGAMATION_DIR "${aiverse_sqlite_SOURCE_DIR}")
    endif()
    add_library(aiverse_studio_sqlite STATIC "${AIVERSE_SQLITE_AMALGAMATION_DIR}/sqlite3.c")
    target_include_directories(aiverse_studio_sqlite SYSTEM PUBLIC "${AIVERSE_SQLITE_AMALGAMATION_DIR}")
    target_compile_definitions(aiverse_studio_sqlite PRIVATE SQLITE_THREADSAFE=1 SQLITE_OMIT_LOAD_EXTENSION=1 SQLITE_DQS=0)
    if(NOT MSVC)
        target_compile_options(aiverse_studio_sqlite PRIVATE -w)
    endif()
endif()
add_library(SQLite::SQLite3 ALIAS aiverse_studio_sqlite)

if(MSVC)
    set(_aiverse_studio_manifest win/AiverseStudio.manifest) # merged into the linker's manifest
else()
    set(_aiverse_studio_manifest win/AiverseStudio.rc)       # RT_MANIFEST resource for MinGW
endif()
add_executable(aiverse_studio WIN32 win/Main.cpp ${AIVERSE_STUDIO_SOURCES} ${_aiverse_studio_manifest} win/AiverseStudio.icon.rc)
target_include_directories(aiverse_studio PRIVATE "${PROJECT_SOURCE_DIR}")
target_include_directories(aiverse_studio SYSTEM PRIVATE "${AIVERSE_WEBVIEW2_DIR}/build/native/include")
if(NOT MSVC)
    target_include_directories(aiverse_studio SYSTEM PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/win/mingw") # EventToken.h
endif()
target_link_libraries(aiverse_studio PRIVATE aiverse_hosted_client SQLite::SQLite3 aiverse_lua aiverse_editor_core aiverse_runtime
    aiverse_fx aiverse_game_view AIVERSE::vivid_human AIVERSE::libraries
    ole32 oleaut32 uuid shell32 shlwapi user32 gdi32 advapi32 dwmapi)
target_sources(aiverse_studio PRIVATE $<TARGET_OBJECTS:aiverse_runtime>)
target_compile_definitions(aiverse_studio PRIVATE AIVERSE_STUDIO_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}" _WIN32_WINNT=0x0A00)
if(MSVC)
    target_compile_options(aiverse_studio PRIVATE /utf-8 /bigobj)
else()
    target_compile_options(aiverse_studio PRIVATE -Wa,-mbig-obj)
endif()
set_target_properties(aiverse_studio PROPERTIES OUTPUT_NAME AiverseStudio)
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_studio_win_device_overlay_tests tests/StudioWindowsDeviceOverlayTests.cpp ${_aiverse_studio_manifest})
    target_include_directories(aiverse_studio_win_device_overlay_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_definitions(aiverse_studio_win_device_overlay_tests PRIVATE _WIN32_WINNT=0x0A00)
    target_link_libraries(aiverse_studio_win_device_overlay_tests PRIVATE aiverse_engine gdi32 user32)
    add_test(NAME studio_win_device_overlay COMMAND aiverse_studio_win_device_overlay_tests)
    set_tests_properties(studio_win_device_overlay PROPERTIES LABELS "EDITOR")
    # Play / Stop / Play of the in-process game on a fake device (StudioGameSurface + the real HostedClient).
    add_executable(aiverse_studio_game_surface_tests tests/StudioGameSurfaceTests.cpp StudioGameSurface.cpp ../actor/client.cpp
        $<TARGET_OBJECTS:aiverse_runtime>)
    target_include_directories(aiverse_studio_game_surface_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_compile_definitions(aiverse_studio_game_surface_tests PRIVATE AIVERSE_SOURCE_DIR="${AIVERSE_BAKED_SOURCE_DIR}" _WIN32_WINNT=0x0A00)
    if(MSVC)
        target_compile_options(aiverse_studio_game_surface_tests PRIVATE /utf-8 /bigobj)
    endif()
    target_link_libraries(aiverse_studio_game_surface_tests PRIVATE aiverse_hosted_client aiverse_lua aiverse_editor_core
        aiverse_runtime aiverse_fx aiverse_game_view AIVERSE::vivid_human AIVERSE::libraries aiverse_ui aiverse_authority
        aiverse_render2d aiverse_roads_view AIVERSE::MotionWeave AIVERSE::View)
    add_test(NAME studio_game_surface COMMAND aiverse_studio_game_surface_tests)
    set_tests_properties(studio_game_surface PROPERTIES LABELS "EDITOR")
endif()
# The UI and the WebView2 loader next to the exe; runs every build so UI-only changes are picked up.
add_custom_target(aiverse_studio_web_assets
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:aiverse_studio>"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:aiversemcp>" "$<TARGET_FILE_DIR:aiverse_studio>/$<TARGET_FILE_NAME:aiversemcp>"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:aiverse_studio>/tools/studio-plugins" "$<TARGET_FILE_DIR:aiverse_studio>/tools/pkg"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${STUDIO_PKG_TOOL_FILES} "$<TARGET_FILE_DIR:aiverse_studio>/tools/pkg"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${STUDIO_PLUGIN_TOOL_FILES} "$<TARGET_FILE_DIR:aiverse_studio>/tools/studio-plugins"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:aiverse_studio>/engine/fx/physis"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${STUDIO_NATURE_TEXTURES} "$<TARGET_FILE_DIR:aiverse_studio>/engine/fx/physis"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:aiverse_studio>/engine/fonts"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${STUDIO_CAPTION_FONT} "$<TARGET_FILE_DIR:aiverse_studio>/engine/fonts"
    COMMAND "${CMAKE_COMMAND}" "-Dsource=${AIVERSE_STUDIO_WEB_DIST}" "-Ddestination=$<TARGET_FILE_DIR:aiverse_studio>/studio-web" -P "${CMAKE_CURRENT_SOURCE_DIR}/StageWebAssets.cmake"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${_aiverse_wv2_loader}" "$<TARGET_FILE_DIR:aiverse_studio>"
    VERBATIM)
add_dependencies(aiverse_studio aiverse_studio_web_assets)

# Studio session contract (the same test macOS runs after every Studio build).
if(AIVERSE_BUILD_TESTS)
    add_executable(aiverse_studio_session_tests tests/StudioSessionTests.cpp StudioSession.cpp StudioHumanCreator.cpp StudioAssetCatalog.cpp StudioAssetTransfers.cpp)
    target_include_directories(aiverse_studio_session_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_session_tests PRIVATE aiverse_lua aiverse_editor_core SQLite::SQLite3 aiverse_vivid_human aiverse_modeling aiverse_models aiverse_zstd_dec)
    if(MSVC)
        target_compile_options(aiverse_studio_session_tests PRIVATE /utf-8 /bigobj)
    else()
        target_compile_options(aiverse_studio_session_tests PRIVATE -Wa,-mbig-obj)
    endif()
    add_executable(aiverse_studio_asset_transfer_tests tests/StudioAssetTransferTests.cpp StudioAssetCatalog.cpp StudioAssetTransfers.cpp)
    target_include_directories(aiverse_studio_asset_transfer_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_asset_transfer_tests PRIVATE SQLite::SQLite3 aiverse_editor_core)
    add_test(NAME studio_asset_transfers COMMAND aiverse_studio_asset_transfer_tests)
    add_executable(aiverse_studio_move_journal_tests tests/StudioMoveJournalTests.cpp)
    target_include_directories(aiverse_studio_move_journal_tests PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(aiverse_studio_move_journal_tests PRIVATE aiverse_editor_core)
    add_test(NAME studio_move_journal COMMAND aiverse_studio_move_journal_tests)
    add_test(NAME studio_session COMMAND aiverse_studio_session_tests)
    set_tests_properties(studio_session PROPERTIES LABELS "EDITOR")
endif()
