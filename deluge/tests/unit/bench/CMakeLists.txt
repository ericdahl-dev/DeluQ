# The voice benchmark (Dex hfb41yd4, docs/benchmarks/voices.md), on the bench host profile (../firmware: headless, with
# the paced null codec in place of ALSA). Built when DELUGE_HOST_MAIN_LOOP turns the headless profile on.
#   VoiceBenchTests  its seams, fast: a step of each scenario at N = 8, and the null codec's underrun count. A suite.
#   VoiceBench       the ramp itself (voice_bench_main.cpp): minutes, so no suite runs it; bench-run.sh runs it on the
#                    board, and by hand on a PC.
if (DELUGE_HOST_MAIN_LOOP)
  add_library(VoiceBenchCore OBJECT voice_bench.cpp)
  target_link_libraries(VoiceBenchCore PRIVATE HostBenchProfile)
  set_target_properties(VoiceBenchCore PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
  # VoiceBenchTests: every *_tests.cpp in this folder.
  file(GLOB bench_TESTS CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/*_tests.cpp)
  foreach (exe VoiceBench VoiceBenchTests)
    if (exe STREQUAL VoiceBench)
      add_executable(${exe} voice_bench_main.cpp $<TARGET_OBJECTS:VoiceBenchCore>)
    else ()
      add_executable(${exe} ${bench_TESTS} ../firmware/simulated_time.cpp $<TARGET_OBJECTS:VoiceBenchCore>)
    endif ()
    target_link_libraries(${exe} PRIVATE HostBenchProfile)
    target_link_options(${exe} PRIVATE -Wl,--gc-sections)
    set_target_properties(${exe} PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
  endforeach ()
  # What VoiceBench says it was built with, for the results' environment.
  target_compile_definitions(VoiceBench PRIVATE
    VOICE_BENCH_BUILD="${DELUGE_HOST_OPT} ${CMAKE_SYSTEM_PROCESSOR} ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
endif ()
