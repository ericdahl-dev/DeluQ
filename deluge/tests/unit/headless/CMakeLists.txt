# The firmware run headless (the headless host profile, see ../firmware): start-up, scheduler, card and songs. Built
# when DELUGE_HOST_MAIN_LOOP turns it on.
if (DELUGE_HOST_MAIN_LOOP)
  # With the surface adapter (../surface: surface::Link and the Push 2 surface core), whose encoder turns the tests
  # also send to the firmware's encoders' pins.
  # patch_level_tests.cpp: the engine patch series is in the tree that is built (ADR 0006).
  # param_edit_seam_tests.cpp: the parameter-edit seam (engine patch 0002).
  # more_sections_tests.cpp: 64 sections, saved past 23 as deluqSection (engine patch 0003).
  # next_section_tests.cpp: the grid layout's next section stays inside the sections array (engine patch 0004).
  # idle_tests.cpp: the main loop sleeps when nothing is due (engine patch 0006).
  # realtime_tests.cpp: the main loop's thread is real-time, with a guard against spinning (ADR 0009).
  # popup_text_tests.cpp, popup_display_tests.cpp: the firmware's popups as text in the snapshot (popup_text.h).
  # resizeable_array_tests.cpp: the firmware's ResizeableArray on the host's allocator, which never shortens a block.
  add_executable(HeadlessTests headless_tests.cpp pic_link_tests.cpp pic_link_threads_tests.cpp surface_link_tests.cpp patch_level_tests.cpp
                 param_edit_seam_tests.cpp more_sections_tests.cpp next_section_tests.cpp
                 surface_runner_midi_tests.cpp surface_runner_display_tests.cpp clean_stop_tests.cpp idle_tests.cpp realtime_tests.cpp
                 output_meters_song_tests.cpp engine_status_tests.cpp note_repeat_tests.cpp popup_text_tests.cpp popup_display_tests.cpp
                 resizeable_array_tests.cpp)
  # Push2Surface: the surface adapter on its own thread, driving the Push 2 display (HEADLESS_PUSH2_DISPLAY=1).
  target_link_libraries(HeadlessTests PRIVATE HostHeadlessProfile SurfaceLink Push2Surface)
  # output_meters_song_tests.cpp: the instrument tests' synth, kit and audio output (instruments.h).
  target_include_directories(HeadlessTests PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../instruments)
  target_link_options(HeadlessTests PRIVATE -Wl,--gc-sections)
  set_target_properties(HeadlessTests PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
endif ()
