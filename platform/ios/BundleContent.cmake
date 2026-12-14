# Copies a game's content into the iOS .app at Xcode build time (POST_BUILD of the client target).
# $<TARGET_BUNDLE_DIR> of an Xcode iOS target holds ${EFFECTIVE_PLATFORM_NAME}, which Xcode expands only in
# its own build settings, not inside a VERBATIM custom command; the content then landed in a sibling folder
# named Release${EFFECTIVE_PLATFORM_NAME}. Xcode exports the real bundle path to build phases, so read it here.
# Inputs: PACK (content.rpak) or CONTENT + ASSETS (loose content), RM ("|"-separated project files to drop).
set(bundle "$ENV{TARGET_BUILD_DIR}/$ENV{UNLOCALIZED_RESOURCES_FOLDER_PATH}")
if("$ENV{TARGET_BUILD_DIR}" STREQUAL "" OR NOT IS_DIRECTORY "${bundle}")
    message(FATAL_ERROR "BundleContent.cmake: no Xcode app bundle (run as an Xcode build phase)")
endif()
if(PACK)
    file(REMOVE_RECURSE "${bundle}/content")   # a pack build ships no loose files from an earlier build
    file(MAKE_DIRECTORY "${bundle}/content")
    file(COPY_FILE "${PACK}" "${bundle}/content/content.rpak")
    return()
endif()
if(NOT IS_DIRECTORY "${CONTENT}" OR NOT IS_DIRECTORY "${ASSETS}")
    message(FATAL_ERROR "BundleContent.cmake: content or engine assets folder is missing")
endif()
file(REMOVE_RECURSE "${bundle}/content")
file(COPY "${CONTENT}/" DESTINATION "${bundle}/content")
file(REMOVE_RECURSE "${bundle}/content/Builds" "${bundle}/content/logs")
string(REPLACE "|" ";" _rm "${RM}")
foreach(f IN LISTS _rm)
    if(f)
        file(REMOVE_RECURSE "${bundle}/content/${f}")
    endif()
endforeach()
file(COPY "${ASSETS}/" DESTINATION "${bundle}/content/engine")
