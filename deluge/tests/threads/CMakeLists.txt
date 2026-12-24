# ThreadTests: the host layer's threads under ThreadSanitizer, so a data race between them stops the run. A project of
# its own, not part of deluge/tests: TSan needs 64-bit pointers on x86, and the firmware doesn't build 64-bit yet, so
# this builds only the code that runs on more than one thread without it: the serial ports module (the PIC link, both
# sides), the snapshot's popup text, the surface adapter's runner (its thread, talking MIDI with the Push 2) and the
# Push screen (its own thread), USB MIDI out and in (the engine's side and the MIDI writer), the master recorder's ring and writer, the engine-late counters' store, and the Codec ring with its cards. Run it with scripts/thread-tests.sh, which gives TSan the suppressions in tsan.supp.
cmake_minimum_required(VERSION 3.24)
project(ThreadTests C CXX)
if (NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "ThreadTests needs a 64-bit compiler: ThreadSanitizer has no 32-bit x86 runtime")
endif ()

# Everything built with TSan, the test framework too, so every access on every thread is seen.
add_compile_options(-fsanitize=thread -O1 -g -fno-omit-frame-pointer)
add_link_options(-fsanitize=thread)

include(FetchContent)
FetchContent_Declare(
  CppUTest
  GIT_REPOSITORY https://github.com/cpputest/cpputest.git
  GIT_TAG eccbc2190c672e598c1dd2bf5e4295f5ba27aad1 # as ../unit
)
set(TESTS OFF CACHE BOOL "Switch off CppUTest Test build")
set(CPPUTEST_MEM_LEAK_DETECTION_DISABLED ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(CppUTest)

set(unit ${CMAKE_CURRENT_SOURCE_DIR}/../unit)
set(src ${CMAKE_CURRENT_SOURCE_DIR}/../../src)
add_executable(ThreadTests
  ${unit}/RunAllTests.cpp
  # The serial ports module, and its tests on two threads (shared with HeadlessTests).
  ${unit}/firmware/serial_ports.cpp
  ${unit}/headless/pic_link_threads_tests.cpp
  # The scroll command's ordering against the PIC link, on two threads (shared with HeadlessTests).
  ${unit}/headless/scroll_command_threads_tests.cpp
  # The Mix page's volume turns, asked on one thread and taken on another (mix_command.h).
  mix_command_threads_tests.cpp
  # The snapshot's popup text, and its tests (shared with HeadlessTests).
  ${unit}/firmware/popup_text.cpp ${unit}/headless/popup_text_tests.cpp
  # The surface adapter: the link, the runner on its thread and the Push screen on its own.
  ${unit}/surface/surface_link.cpp ${unit}/surface/surface_core.cpp ${unit}/surface/touch_strip.cpp ${unit}/surface/midi_in.cpp
  ${unit}/surface/surface_mapping.cpp ${unit}/surface/push2_frame.cpp ${unit}/surface/push2_display.cpp ${unit}/surface/push_screen.cpp
  ${unit}/surface/hdmi_mirror.cpp ${unit}/surface/hdmi_shared.cpp ${unit}/surface/font5x7.cpp
  ${unit}/surface/readout.cpp ${unit}/surface/push_mix_page.cpp ${unit}/surface/engine_feed.cpp
  ${unit}/surface/hdmi_shm.cpp ${unit}/surface/push2_usb.cpp ${unit}/surface/surface_runner.cpp ${unit}/surface/wav_take.cpp
  ${unit}/firmware/front_panel.cpp ${unit}/firmware/front_panel_plug.cpp ${unit}/firmware/host_encoder_pins.cpp
  # Note repeat, with its tests (one on two threads): the repeater between the surface and the firmware.
  ${unit}/firmware/note_repeat.cpp ${unit}/surface/note_repeat_page.cpp ${unit}/surface/note_repeat_tests.cpp
  ${unit}/surface/push_screen_tests.cpp
  no_rawmidi.cpp
  # USB MIDI out and in: the engine's side and the MIDI writer on their two threads.
  ${unit}/surface/usb_midi_out.cpp usb_midi_out_threads_tests.cpp usb_midi_in_threads_tests.cpp
  ${unit}/headless/surface_runner_display_tests.cpp
  ${unit}/headless/surface_runner_replug_tests.cpp
  surface_runner_threads_tests.cpp
  # The card reader: sample clusters read on its thread, delivered on the firmware's (shared with HeadlessTests).
  ${unit}/firmware/card_reader.cpp ${unit}/firmware/card_reader_tests.cpp
  # The settings' flash: the firmware's thread changes it, a thread of its own saves it (shared with HeadlessTests).
  ${unit}/firmware/host_flash.cpp ${unit}/firmware/host_flash_tests.cpp
  # The master recorder: the player's ring and the writer thread (master_record.h).
  ${unit}/firmware/master_record.cpp master_record_threads_tests.cpp
  # The engine-late counters' store: the firmware's thread publishing, the player counting, a reader (engine_late.h).
  ${unit}/firmware/engine_late.cpp ${unit}/firmware/engine_late_tests.cpp engine_late_threads_tests.cpp
  # The Codec ring and its cards: the player's thread, the counts read by others, and the EVO 4's card on a stand-in for
  # ALSA (the ring's own tests shared with HeadlessTests).
  ${unit}/firmware/codec_ring.cpp ${unit}/firmware/host_audio_alsa.cpp ${unit}/firmware/codec_ring_tests.cpp monotonic_host_clock.cpp
  fake_alsa.cpp alsa_card_tests.cpp codec_ring_threads_tests.cpp)
target_include_directories(ThreadTests PRIVATE
  ${unit}/firmware ${unit}/firmware/host ${unit}/surface ${unit}/headless
  ${src} ${src}/deluge ${src}/OSLikeStuff ${src}/lib)
target_compile_definitions(ThreadTests PRIVATE IN_UNIT_TESTS=1 CPPUTEST_MEM_LEAK_DETECTION_DISABLED)
find_package(Threads REQUIRED)
target_link_libraries(ThreadTests PRIVATE CppUTest Threads::Threads ${CMAKE_DL_LIBS})
set_target_properties(ThreadTests PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
