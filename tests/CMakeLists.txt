# The tests of the core: one program without a framework, and without a GPU.
add_executable(beamformersTests tests.cpp)
target_link_libraries(beamformersTests PRIVATE BeamFormers::core beamformers_warnings)
set_target_properties(beamformersTests PROPERTIES CXX_SCAN_FOR_MODULES ON CXX_MODULE_STD ON)
add_test(NAME core COMMAND beamformersTests)
