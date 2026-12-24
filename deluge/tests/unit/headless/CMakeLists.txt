# The firmware run headless (the headless host profile, see ../firmware): start-up, scheduler, card and songs. Built
# when DELUGE_HOST_MAIN_LOOP turns it on.
if (DELUGE_HOST_MAIN_LOOP)
  # The DeluQ instance (boot, song, sound card, surface, run, stop), and USB MIDI's rings connected to the engine's USB
  # host port: what deluq, below, runs and HeadlessTests tests.
  set(deluq_SOURCES deluq_instance.cpp usb_midi_link.cpp)

  # HeadlessTests: every *_tests.cpp in this folder, each of which says at its top what it tests.
  file(GLOB headless_TESTS CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/*_tests.cpp)
  # freeze_tests.cpp is listed before engine_status_tests.cpp, so it runs after it (CppUTest runs the last listed first):
  # once the main loop has run a while, a song loaded outside a task is billed to the task in the scheduler's first slot,
  # there the status task, which is then held off past what ASongLoadsWithTheTaskInstalled waits.
  list(PREPEND headless_TESTS ${CMAKE_CURRENT_LIST_DIR}/freeze_tests.cpp)
  list(REMOVE_DUPLICATES headless_TESTS)
  # With the host layer's own tests that need no other profile (ThreadTests runs them too): the card reader and the
  # settings' flash. And simulated time (../firmware/simulated_time.h), for idle_tests.cpp.
  add_executable(HeadlessTests ${deluq_SOURCES} ${headless_TESTS}
    ../firmware/simulated_time.cpp
    ../firmware/card_reader_tests.cpp
    ../firmware/host_flash_tests.cpp)
  # Push2Surface: the surface adapter on its own thread, driving the Push 2 display (HEADLESS_PUSH2_DISPLAY=1).
  target_link_libraries(HeadlessTests PRIVATE HostHeadlessProfile Surface Push2Surface)
  # output_meters_song_tests.cpp: the instrument tests' synth, kit and audio output (instruments.h).
  target_include_directories(HeadlessTests PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../instruments)
  target_link_options(HeadlessTests PRIVATE -Wl,--gc-sections)
  set_target_properties(HeadlessTests PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
  # deluq: the engine as a program of its own, which the engine service on the UNO Q runs (deluq-engine.service): one
  # DeluQ instance until SIGTERM (deluq_main.cpp). The same host profile and surface as HeadlessTests, and no tests. It
  # still links CppUTest's library, which the profile's allocator stand-in (../parameters/mocks/memory.cpp) calls on a
  # bad free; its runner never runs here.
  add_executable(deluq deluq_main.cpp ${deluq_SOURCES})
  target_link_libraries(deluq PRIVATE HostHeadlessProfile Surface Push2Surface)
  target_link_options(deluq PRIVATE -Wl,--gc-sections)
  set_target_properties(deluq PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
endif ()
