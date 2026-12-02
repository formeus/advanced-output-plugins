cmake_minimum_required(VERSION 3.21)
project(Tiler CXX)

# Default to an optimised build. With no CMAKE_BUILD_TYPE a single-config
# generator (Makefiles, Ninja) compiles with no -O flag at all, i.e. -O0 --
# which is how every plugin here was built, render loop included, until this
# was noticed. Only a default: -DCMAKE_BUILD_TYPE=Debug still wins, and
# multi-config generators (Xcode) pick per build instead.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type (default Release)" FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release RelWithDebInfo MinSizeRel)
endif()

if(NOT APPLE)
    message(FATAL_ERROR "Tiler currently only targets macOS (FFGL .bundle build).")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Tiler is a standalone project (its own CMAKE_SOURCE_DIR), sharing only the
# repo-root FFGL SDK/tooling with the sibling plugins -- not each other's plugin
# code. REPO_ROOT is the one indirection needed to reach those.
set(REPO_ROOT "${CMAKE_SOURCE_DIR}/..")

# FFGL SDK example plugins are not built: FFGL_BUILD_EXAMPLE_PLUGINS defaults to OFF
# automatically here because we're including the SDK as a subdirectory of our own
# project (CMAKE_SOURCE_DIR != vendor/ffgl's CMAKE_CURRENT_SOURCE_DIR).
add_subdirectory("${REPO_ROOT}/vendor/ffgl" "${CMAKE_BINARY_DIR}/vendor-ffgl")

# tinyxml2 is two plain committed files here rather than a submodule, following
# Outliner rather than Chaser/Bumper/Random -- see CLAUDE.md.
add_library(Tiler MODULE
    src/TilerPlugin.h
    src/TilerPlugin.cpp
    src/ColorParam.h
    src/SharedClock.h
    src/SharedClock.cpp
    src/ScreenSetupParser.h
    src/ScreenSetupParser.cpp
    src/SequenceFileParser.h
    src/SequenceFileParser.cpp
    src/StatusWriter.h
    vendor/tinyxml2/tinyxml2.h
    vendor/tinyxml2/tinyxml2.cpp
)

target_link_libraries(Tiler PRIVATE
    ffgl::sdk
    "-framework OpenGL"
    "-framework CoreFoundation"
)

target_include_directories(Tiler PRIVATE
    "${CMAKE_SOURCE_DIR}/src"
    "${CMAKE_SOURCE_DIR}/vendor/tinyxml2"
)

# Dev-loop shader loading: read straight from disk so edits show up on the
# next build without a re-embed step, same convention as Chaser/SliceEdge.
target_compile_definitions(Tiler PRIVATE
    TILER_SHADER_DIR="${CMAKE_SOURCE_DIR}/shaders"
)

set_target_properties(Tiler PROPERTIES
    BUNDLE TRUE
    BUNDLE_EXTENSION "bundle"
    OUTPUT_NAME "Tiler"
    PREFIX ""
    MACOSX_BUNDLE_INFO_PLIST "${REPO_ROOT}/cmake/Info.plist.in"
    MACOSX_BUNDLE_GUI_IDENTIFIER "com.gregorkunc.tiler"
    MACOSX_BUNDLE_BUNDLE_NAME "Tiler"
    MACOSX_BUNDLE_BUNDLE_VERSION "1.0"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "1.0"
)

# Dev-loop install target: symlinks the built .bundle into Resolume's
# "Extra Effects" folder so `cmake --build build --target install_dev`
# is all that's needed between edit/build/test cycles.
add_custom_target(install_dev
    COMMAND "${REPO_ROOT}/scripts/install_dev.sh" "$<TARGET_BUNDLE_DIR:Tiler>"
    DEPENDS Tiler
    COMMENT "Symlinking Tiler.bundle into ~/Documents/Resolume/Extra Effects"
)
