# The core: the module `beamformers` and its partitions. It depends on nothing but the standard library.
add_library(beamformers_core STATIC)
add_library(BeamFormers::core ALIAS beamformers_core)
target_sources(beamformers_core
    PUBLIC
        FILE_SET CXX_MODULES BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR} FILES
            Beamformers.cppm
            Math.cppm
            Probe.cppm
            Medium.cppm
            Phantom.cppm
            Transmit.cppm
            Acquisition.cppm
            Reference.cppm
            Scene.cppm
            Png.cppm)
set_target_properties(beamformers_core PROPERTIES CXX_SCAN_FOR_MODULES ON CXX_MODULE_STD ON)
target_compile_features(beamformers_core PUBLIC cxx_std_23)
target_link_libraries(beamformers_core PRIVATE $<BUILD_INTERFACE:beamformers_warnings>)
