# The parameter code, tested on the firmware above its hardware (../firmware) on the instrument host profile: its
# outputs, clips, song, action logger and UI are the firmware's, so these need the 32-bit host it's built for.
add_executable(ParameterTests
  RunAllTests.cpp
  dropped_cable_read_tests.cpp
  param_manager_tests.cpp
  string_tests.cpp
  auto_param_tests.cpp
  midi_param_tests.cpp
  parameter_io_tests.cpp
  parameter_save_tests.cpp
  track_link_tests.cpp
  parameter_control_value_tests.cpp
  param_render_values_tests.cpp
  physical_memory_tests.cpp
  physical_pool_tests.cpp
  fm18p_gate_tests.cpp
  fm18p_hosted_tests.cpp
  hosted_controls_tests.cpp
  open303_hosted_tests.cpp
  mini_hosted_tests.cpp
  drum_hosted_tests.cpp
  rxl_hosted_tests.cpp
  m24_hosted_tests.cpp
  numbered_values_tests.cpp
  haze_texture_tests.cpp
  ../../../hosted/haze/haze_tests.cpp
  ../../32bit_unit_tests/container/lazy_param_node_vector.cpp)
target_include_directories(ParameterTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(ParameterTests PRIVATE -ffunction-sections -fdata-sections)
# HAZE's own tests: in single precision, as what they test is built (../../../hosted/CMakeLists.txt)
set(HAZE_TEST_OPTIONS "-DHAZE_TESTS_IN_A_SUITE;-ffp-contract=off;-O2")
if (CMAKE_SYSTEM_PROCESSOR MATCHES "x86|i[3-6]86|AMD64|amd64")
  list(APPEND HAZE_TEST_OPTIONS -msse2 -mfpmath=sse)
endif ()
set_source_files_properties(../../../hosted/haze/haze_tests.cpp PROPERTIES COMPILE_OPTIONS "${HAZE_TEST_OPTIONS}")
target_link_libraries(ParameterTests PRIVATE HostInstrumentProfile Fm18pEngine)
target_link_options(ParameterTests PRIVATE -Wl,--gc-sections)
set_target_properties(ParameterTests PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
add_test(NAME ParameterTests COMMAND ParameterTests)
set_tests_properties(ParameterTests PROPERTIES LABELS "parameters" TIMEOUT 60)

# Give clang-tidy an explicit C++ command for the adapter header too, instead of
# letting it infer firmware flags or a header/precompiled-header language mode.
add_library(parameter_test_headers OBJECT mocks/memory.h)
set_source_files_properties(mocks/memory.h PROPERTIES LANGUAGE CXX)
target_compile_features(parameter_test_headers PRIVATE cxx_std_23)
