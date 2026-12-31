# The surface adapter's sources, each listed here and nowhere else: a new one goes in this file. Included by the tests'
# build (CMakeLists.txt, here) and by ThreadTests (../../threads), a project of its own that builds them with
# ThreadSanitizer. Archives, so a program that links one gets only the files it reaches: SurfaceTests, the kiosk and the
# engine all link Surface, and the engine carries no HDMI page.
find_package(Threads REQUIRED)

# Surface: the Push 2 core, its screens, the HDMI pages and the link to the serial ports module. No I/O and no firmware
# headers, so it builds wherever CppUTest does. A program that uses surface_link.cpp or front_panel_plug.cpp brings what
# they plug into, ../firmware's serial ports (serial_ports.h) and encoders' pins (host_encoder_pins.h), as every host
# profile does.
add_library(Surface STATIC EXCLUDE_FROM_ALL)
target_sources(Surface PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}/surface_link.cpp
  ${CMAKE_CURRENT_LIST_DIR}/surface_core.cpp
  ${CMAKE_CURRENT_LIST_DIR}/push_session.cpp
  ${CMAKE_CURRENT_LIST_DIR}/push_pictures.cpp
  ${CMAKE_CURRENT_LIST_DIR}/push_palette.cpp
  ${CMAKE_CURRENT_LIST_DIR}/note_repeat_page.cpp
  ${CMAKE_CURRENT_LIST_DIR}/touch_strip.cpp
  ${CMAKE_CURRENT_LIST_DIR}/midi_in.cpp
  ${CMAKE_CURRENT_LIST_DIR}/port_wait.cpp
  ${CMAKE_CURRENT_LIST_DIR}/surface_mapping.cpp
  ${CMAKE_CURRENT_LIST_DIR}/push2_frame.cpp
  ${CMAKE_CURRENT_LIST_DIR}/push2_display.cpp
  ${CMAKE_CURRENT_LIST_DIR}/push_screen.cpp
  ${CMAKE_CURRENT_LIST_DIR}/hdmi_mirror.cpp
  ${CMAKE_CURRENT_LIST_DIR}/hdmi_shared.cpp
  ${CMAKE_CURRENT_LIST_DIR}/hdmi_help.cpp
  ${CMAKE_CURRENT_LIST_DIR}/hdmi_help_view.cpp
  ${CMAKE_CURRENT_LIST_DIR}/font5x7.cpp
  ${CMAKE_CURRENT_LIST_DIR}/readout.cpp
  ${CMAKE_CURRENT_LIST_DIR}/push_page.cpp
  ${CMAKE_CURRENT_LIST_DIR}/push_mix_page.cpp
  ${CMAKE_CURRENT_LIST_DIR}/master_words.cpp
  ${CMAKE_CURRENT_LIST_DIR}/push_oled_view.cpp
  ${CMAKE_CURRENT_LIST_DIR}/start_screen.cpp
  ${CMAKE_CURRENT_LIST_DIR}/push_load_question.cpp
  ${CMAKE_CURRENT_LIST_DIR}/push_export_page.cpp
  ${CMAKE_CURRENT_LIST_DIR}/push_device_page.cpp
  ${CMAKE_CURRENT_LIST_DIR}/push_haze_page.cpp
  ${CMAKE_CURRENT_LIST_DIR}/engine_feed.cpp
  ${CMAKE_CURRENT_LIST_DIR}/../firmware/front_panel.cpp
  ${CMAKE_CURRENT_LIST_DIR}/../firmware/front_panel_plug.cpp
  ${CMAKE_CURRENT_LIST_DIR}/../firmware/note_repeat.cpp
  ${CMAKE_CURRENT_LIST_DIR}/usb_midi_out.cpp
  ${CMAKE_CURRENT_LIST_DIR}/usb_midi_in.cpp
  ${CMAKE_CURRENT_LIST_DIR}/wav_take.cpp
  # The HDMI screen's pages, for the kiosk, and the Mix page's design cases, for its tests and HdmiPageShot.
  ${CMAKE_CURRENT_LIST_DIR}/hdmi_dashboard.cpp
  ${CMAKE_CURRENT_LIST_DIR}/hdmi_mix_page.cpp
  ${CMAKE_CURRENT_LIST_DIR}/hdmi_mix_page_cases.cpp)
target_link_libraries(Surface PUBLIC Threads::Threads) # push_screen.cpp
# The hosted engines' names of what is on their maps (hosted_maps.h), and HAZE's values (haze/haze_values.h): headers alone, no engine is linked.
target_include_directories(Surface PUBLIC ${CMAKE_CURRENT_LIST_DIR} ${CMAKE_CURRENT_LIST_DIR}/../firmware
  ${CMAKE_CURRENT_LIST_DIR}/../../../hosted)

# SurfaceRunner: the surface adapter on the device, but for its MIDI ports: the link on a thread of its own, driving the
# Push 2's display through libusb (push2_usb.cpp) and the HDMI mirror's shared memory (hdmi_shm.cpp). libusb is loaded
# when the display opens (dlopen), not linked: building needs neither libusb nor its header, and only showing the display
# needs libusb-1.0-0:armhf on the board. The runner's MIDI ports are ALSA's (Push2Surface, CMakeLists.txt) or, in
# ThreadTests, a stand-in (no_rawmidi.cpp).
add_library(SurfaceRunner STATIC EXCLUDE_FROM_ALL)
target_sources(SurfaceRunner PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}/surface_runner.cpp
  ${CMAKE_CURRENT_LIST_DIR}/push_palette_file.cpp
  ${CMAKE_CURRENT_LIST_DIR}/push2_usb.cpp
  ${CMAKE_CURRENT_LIST_DIR}/hdmi_shm.cpp)
target_link_libraries(SurfaceRunner PUBLIC Surface ${CMAKE_DL_LIBS})

# DeluqVersion: which commit this is (build_version.h), looked up at each build. For deluq and the kiosk alone: the rest is
# told a build, so that no test's binary changes with each commit.
add_custom_target(DeluqVersionFile BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/build_version.cpp VERBATIM
  COMMAND ${CMAKE_COMMAND} -DSOURCE=${CMAKE_CURRENT_LIST_DIR} -DOUT=${CMAKE_CURRENT_BINARY_DIR}/build_version.cpp
          -P ${CMAKE_CURRENT_LIST_DIR}/build_version.cmake)
add_library(DeluqVersion STATIC EXCLUDE_FROM_ALL ${CMAKE_CURRENT_BINARY_DIR}/build_version.cpp)
target_include_directories(DeluqVersion PUBLIC ${CMAKE_CURRENT_LIST_DIR})
add_dependencies(DeluqVersion DeluqVersionFile)

set_target_properties(Surface SurfaceRunner PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
