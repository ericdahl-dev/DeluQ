# The offline bounce (Dex liw2iywv): a song rendered to a WAV faster than real time, by an engine of its own, on the
# bounce host profile (../firmware: the headless profile with the offline codec). Built with the headless profile,
# when DELUGE_HOST_MAIN_LOOP turns it on.
#   deluq-bounce  the program scripts/bounce.sh runs (bounce_main.cpp).
#   BounceTests   bounce.h through its interface: songs on a read-only card in, WAV files out.
if (DELUGE_HOST_MAIN_LOOP)
  add_library(BounceCore OBJECT bounce.cpp ../firmware/master_record.cpp)
  target_link_libraries(BounceCore PUBLIC HostCommon)
  set_target_properties(BounceCore PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)

  add_executable(deluq-bounce bounce_main.cpp $<TARGET_OBJECTS:BounceCore>)
  target_link_libraries(deluq-bounce PRIVATE HostBounceProfile)
  target_link_options(deluq-bounce PRIVATE -Wl,--gc-sections)
  set_target_properties(deluq-bounce PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)

  # Every *_tests.cpp in this folder.
  file(GLOB bounce_TESTS CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/*_tests.cpp)
  add_executable(BounceTests ${bounce_TESTS} $<TARGET_OBJECTS:BounceCore>)
  target_compile_definitions(BounceTests PRIVATE BOUNCE_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
  target_link_libraries(BounceTests PRIVATE HostBounceProfile)
  target_link_options(BounceTests PRIVATE -Wl,--gc-sections)
  set_target_properties(BounceTests PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
endif ()
