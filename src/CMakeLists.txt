# The application: the engine in modules, the window and its page in an ordinary unit.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "The window of BeamFormers is implemented for Linux (Wayland or X11) for now. The core and its tests build "
        "everywhere: -DBEAMFORMERS_BUILD_APP=OFF.")
endif()

find_program(BEAMFORMERS_GLSLC glslc HINTS "$ENV{VULKAN_SDK}/bin" REQUIRED)

# The headers of Vulkan only: the loader is opened when the program starts (engine/VulkanApi.hpp).
find_path(BEAMFORMERS_VULKAN_HEADERS vulkan/vulkan_core.h HINTS "$ENV{VULKAN_SDK}/include")
if(NOT BEAMFORMERS_VULKAN_HEADERS)
    CPMAddPackage(NAME VulkanHeaders GITHUB_REPOSITORY KhronosGroup/Vulkan-Headers GIT_TAG v1.4.309 DOWNLOAD_ONLY YES)
    set(BEAMFORMERS_VULKAN_HEADERS "${VulkanHeaders_SOURCE_DIR}/include" CACHE PATH "The headers of Vulkan" FORCE)
endif()

# WebFront, with the web engine of the system: nothing of a browser is downloaded, whatever is missing.
# -DCPM_WebFront_SOURCE=/path/to/WebFront builds against a local checkout.
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(BEAMFORMERS_WEBKITGTK QUIET webkitgtk-6.0)
endif()
if(NOT BEAMFORMERS_WEBKITGTK_FOUND)
    message(FATAL_ERROR "The interface is drawn by WebKitGTK 6, the web engine of the system, which was not found. Install it:\n"
        "  Ubuntu, Debian:  sudo apt install pkg-config libwebkitgtk-6.0-dev\n"
        "  Fedora:          sudo dnf install pkgconf-pkg-config webkitgtk6.0-devel\n"
        "  Arch Linux:      sudo pacman -S pkgconf webkitgtk-6.0\n"
        "The core and its tests do not need it: -DBEAMFORMERS_BUILD_APP=OFF.")
endif()
set(BEAMFORMERS_WEBFRONT_TAG v1.7.0 CACHE STRING "Tag or commit of WebFront")
CPMAddPackage(
    NAME WebFront
    GITHUB_REPOSITORY BareNative/WebFront
    GIT_TAG ${BEAMFORMERS_WEBFRONT_TAG}
    OPTIONS "WEBFRONT_EMBED_WEBKITGTK ON" "WEBFRONT_BUILD_EXAMPLES OFF")

# The shaders, compiled to SPIR-V and put in the program as arrays of words.
set(shader_sources ${PROJECT_SOURCE_DIR}/shaders)
set(shader_output ${CMAKE_CURRENT_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${shader_output})
set(shader_words "")
# The header names its neighbours without their directory: a path of this checkout in it would keep the compiler cache
# from serving another checkout.
set(shader_header "#pragma once\n#include <cstdint>\nnamespace beamformers::engine::shaders {\n")
function(beamformers_shader name source)
    add_custom_command(
        OUTPUT ${shader_output}/${name}.inc
        COMMAND ${BEAMFORMERS_GLSLC} --target-env=vulkan1.1 -O ${ARGN} -mfmt=num -o ${shader_output}/${name}.inc ${shader_sources}/${source}
        DEPENDS ${shader_sources}/${source} ${shader_sources}/frame.glsl
        COMMENT "Compiling ${source} (${name})" VERBATIM)
    set(shader_words ${shader_words} ${shader_output}/${name}.inc PARENT_SCOPE)
    set(shader_header "${shader_header}inline constexpr std::uint32_t ${name}[] = {\n#include \"${name}.inc\"\n};\n" PARENT_SCOPE)
endfunction()
beamformers_shader(simulate simulate.comp)
beamformers_shader(beamform beamform.comp)
beamformers_shader(view view.comp)
beamformers_shader(blur blur.comp)
beamformers_shader(composeVertex compose.vert)
beamformers_shader(composeFragment compose.frag)
file(CONFIGURE OUTPUT ${shader_output}/Shaders.hpp CONTENT "${shader_header}}\n" @ONLY)
add_custom_target(beamformers_shaders DEPENDS ${shader_words})

# The engine: the module `beamformers.engine` and its partitions.
add_library(beamformers_engine STATIC)
target_sources(beamformers_engine
    PUBLIC
        FILE_SET CXX_MODULES BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/engine FILES
            engine/Engine.cppm
            engine/Renderer.cppm
            engine/Studio.cppm
    PRIVATE
        engine/Renderer.cpp
        app/Backend.cpp)
set_target_properties(beamformers_engine PROPERTIES CXX_SCAN_FOR_MODULES ON CXX_MODULE_STD ON)
set_source_files_properties(engine/Renderer.cpp PROPERTIES OBJECT_DEPENDS "${shader_words}")
add_dependencies(beamformers_engine beamformers_shaders)
target_include_directories(beamformers_engine PRIVATE engine ${shader_output})
target_include_directories(beamformers_engine SYSTEM PRIVATE ${BEAMFORMERS_VULKAN_HEADERS})
target_link_libraries(beamformers_engine PUBLIC BeamFormers::core Threads::Threads PRIVATE beamformers_warnings ${CMAKE_DL_LIBS})
# Vulkan's structures are filled by naming the members that are not zero.
target_compile_options(beamformers_engine PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wno-missing-field-initializers>)

add_executable(beamformers app/main.cpp app/Host.cpp)
target_compile_definitions(beamformers PRIVATE BEAMFORMERS_VERSION="${PROJECT_VERSION}")
target_link_libraries(beamformers PRIVATE WebFront::WebFront beamformers_engine)
webfront_embed_directory(beamformers ${PROJECT_SOURCE_DIR}/ui CLASS StudioUI NAMESPACE beamformers::app EXCLUDE "(^|/)[.]")
webfront_link_graphics(beamformers)
webfront_setup_frontends_for_target(beamformers)
