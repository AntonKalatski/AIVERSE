# Builds the Studio HTML5 bundle (apps/studio-web) into ${out} with Vite; run by the aiverse_studio_web_bundle target
# whenever a web source changes, so `cmake --build --target aiverse_studio` never stages a stale bundle.
# npm install runs only when node_modules is missing or package.json changed since the last install here.
cmake_minimum_required(VERSION 3.22)
if(NOT EXISTS "${web}/package.json" OR NOT npm OR NOT out)
    message(FATAL_ERROR "BuildWebAssets.cmake needs -Dweb=<apps/studio-web> -Dnpm=<npm> -Dout=<dist folder>")
endif()
set(marker "${web}/node_modules/.aiverse-package.json")
file(READ "${web}/package.json" wanted)
set(installed "")
if(EXISTS "${marker}")
    file(READ "${marker}" installed)
endif()
if(NOT installed STREQUAL wanted OR NOT EXISTS "${web}/node_modules/vite/package.json")
    message(STATUS "Studio web: npm install")
    execute_process(COMMAND "${npm}" install --no-package-lock --no-audit --no-fund
                    WORKING_DIRECTORY "${web}" COMMAND_ERROR_IS_FATAL ANY)
    file(COPY_FILE "${web}/package.json" "${marker}")
endif()
message(STATUS "Studio web: vite build")
execute_process(COMMAND "${npm}" exec --no -- vite build --outDir "${out}"
                WORKING_DIRECTORY "${web}" COMMAND_ERROR_IS_FATAL ANY)
if(NOT EXISTS "${out}/index.html")
    message(FATAL_ERROR "Studio web build wrote no ${out}/index.html")
endif()
