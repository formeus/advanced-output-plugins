cmake_minimum_required(VERSION 3.21)
project(SliceEdge CXX)

if(NOT APPLE)
    message(FATAL_ERROR "SliceEdge currently only targets macOS (FFGL .bundle build).")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# SliceEdge is a standalone project (its own CMAKE_SOURCE_DIR), sharing only
# the repo-root FFGL SDK/tooling with the Chaser plugin -- not each other's
# plugin code. REPO_ROOT is the one indirection needed to reach those.
set(REPO_ROOT "${CMAKE_SOURCE_DIR}/..")

# FFGL SDK example plugins are not built: FFGL_BUILD_EXAMPLE_PLUGINS defaults to OFF
# automatically here because we're including the SDK as a subdirectory of our own
# project (CMAKE_SOURCE_DIR != vendor/ffgl's CMAKE_CURRENT_SOURCE_DIR).
add_subdirectory("${REPO_ROOT}/vendor/ffgl" "${CMAKE_BINARY_DIR}/vendor-ffgl")

add_library(SliceEdge MODULE
    src/SliceEdgePlugin.h
    src/SliceEdgePlugin.cpp
    src/SharedClock.h
    src/SharedClock.cpp
    src/ColorParam.h
)

target_link_libraries(SliceEdge PRIVATE
    ffgl::sdk
    "-framework OpenGL"
    "-framework CoreFoundation"
)

target_include_directories(SliceEdge PRIVATE
    "${CMAKE_SOURCE_DIR}/src"
)

# Dev-loop shader loading: read straight from disk so edits show up on the
# next build without a re-embed step (Phase D switches to compiled-in strings
# for distribution builds).
target_compile_definitions(SliceEdge PRIVATE
    SLICEEDGE_SHADER_DIR="${CMAKE_SOURCE_DIR}/shaders"
)

set_target_properties(SliceEdge PROPERTIES
    BUNDLE TRUE
    BUNDLE_EXTENSION "bundle"
    OUTPUT_NAME "SliceEdge"
    PREFIX ""
    MACOSX_BUNDLE_INFO_PLIST "${REPO_ROOT}/cmake/Info.plist.in"
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.gregorkunc.sliceedge"
    MACOSX_BUNDLE_BUNDLE_NAME "SliceEdge"
    MACOSX_BUNDLE_BUNDLE_VERSION "1.0"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "1.0"
)

# Dev-loop install target: symlinks the built .bundle into Resolume's
# "Extra Effects" folder so `cmake --build build --target install_dev`
# is all that's needed between edit/build/test cycles.
add_custom_target(install_dev
    COMMAND "${REPO_ROOT}/scripts/install_dev.sh" "$<TARGET_BUNDLE_DIR:SliceEdge>"
    DEPENDS SliceEdge
    COMMENT "Symlinking SliceEdge.bundle into ~/Documents/Resolume/Extra Effects"
)
