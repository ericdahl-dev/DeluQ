# The Push 2 surface adapter's core (pure, no I/O, no firmware sources): it builds wherever CppUTest does.
add_executable(SurfaceTests surface_tests.cpp share_combo_tests.cpp front_panel_tests.cpp push2_display_tests.cpp hdmi_mirror_tests.cpp
  push_screen_tests.cpp replug_tests.cpp hdmi_shared_tests.cpp hdmi_dashboard_tests.cpp midi_in_tests.cpp note_repeat_tests.cpp note_repeat_page_tests.cpp note_repeat_page.cpp touch_strip.cpp touch_strip_tests.cpp surface_core.cpp midi_in.cpp surface_mapping.cpp
  ../firmware/front_panel.cpp ../firmware/note_repeat.cpp push2_frame.cpp push2_display.cpp push_screen.cpp hdmi_mirror.cpp hdmi_shared.cpp hdmi_dashboard.cpp font5x7.cpp readout.cpp readout_tests.cpp
  push_mix_page.cpp push_mix_page_tests.cpp engine_feed.cpp engine_feed_tests.cpp hdmi_mix_page.cpp hdmi_mix_page_cases.cpp hdmi_mix_page_tests.cpp
  usb_midi_out.cpp usb_midi_out_tests.cpp usb_midi_in.cpp usb_midi_in_tests.cpp
  ../firmware/master_record.cpp ../firmware/master_record_tests.cpp wav_take.cpp wav_take_tests.cpp)
find_package(Threads REQUIRED)
target_link_libraries(SurfaceTests PRIVATE CppUTest Threads::Threads)
# The front panel (../firmware/front_panel.h) and the PIC link's framing it shares with the serial ports module
# (pic_protocol.h): no firmware headers.
target_include_directories(SurfaceTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../firmware)
# As the other unit tests build CppUTest: without its leak-checking operator new.
target_compile_definitions(SurfaceTests PRIVATE CPPUTEST_MEM_LEAK_DETECTION_DISABLED)
set_target_properties(SurfaceTests PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
add_test(NAME SurfaceTests COMMAND SurfaceTests)
# The surface adapter: the core and the front panel over the PIC's plug in the serial ports module
# (../firmware/serial_ports.h) and the encoders' pins (host_encoder_pins.h), for the executables that run the firmware,
# which link both (the common host library).
add_library(SurfaceLink STATIC EXCLUDE_FROM_ALL surface_link.cpp surface_core.cpp note_repeat_page.cpp touch_strip.cpp midi_in.cpp surface_mapping.cpp push2_frame.cpp push2_display.cpp
  push_screen.cpp hdmi_mirror.cpp hdmi_shared.cpp font5x7.cpp readout.cpp push_mix_page.cpp engine_feed.cpp ../firmware/front_panel.cpp ../firmware/front_panel_plug.cpp
  ../firmware/note_repeat.cpp usb_midi_out.cpp usb_midi_in.cpp wav_take.cpp)
target_link_libraries(SurfaceLink PUBLIC Threads::Threads) # push_screen.cpp
target_include_directories(SurfaceLink PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../firmware)
set_target_properties(SurfaceLink PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
# The surface adapter on the device: the link on a thread of its own, driving the Push 2's display through libusb
# (push2_usb.cpp) and the HDMI mirror's shared memory (hdmi_shm.cpp). libusb is loaded when the display opens (dlopen),
# not linked: building needs neither libusb nor its header, and only showing the display needs libusb-1.0-0:armhf on
# the board.
# Checked on the hardware; only HeadlessTests links it.
add_library(Push2Surface STATIC EXCLUDE_FROM_ALL surface_runner.cpp push2_usb.cpp hdmi_shm.cpp push2_rawmidi.cpp usb_midi_alsa.cpp)
# The Push 2's MIDI over ALSA rawmidi (push2_rawmidi.cpp), and USB MIDI out's ports (usb_midi_alsa.cpp): linked by
# name, as the host layer links ALSA.
target_link_libraries(Push2Surface PUBLIC SurfaceLink pthread ${CMAKE_DL_LIBS} asound)
set_target_properties(Push2Surface PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
# The HDMI screen's states (docs/ux/hdmi-mix-page.md, section 10), drawn by the kiosk's own code into PNG files, for
# looking at with no X and no board: HdmiPageShot <folder> [state...].
add_executable(HdmiPageShot EXCLUDE_FROM_ALL hdmi_page_shot.cpp hdmi_mix_page.cpp wav_take.cpp hdmi_mix_page_cases.cpp push_mix_page.cpp
  hdmi_mirror.cpp font5x7.cpp readout.cpp)
target_include_directories(HdmiPageShot PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../firmware)
set_target_properties(HdmiPageShot PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
# The Push 2 Mix page's design cases, drawn by its own render() into image files (PPM), to compare with the design's
# renders (docs/ux/push-mix-page/): MixPageShot <folder>.
add_executable(MixPageShot EXCLUDE_FROM_ALL push_mix_page_shot.cpp push_mix_page.cpp font5x7.cpp readout.cpp)
target_include_directories(MixPageShot PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../firmware)
set_target_properties(MixPageShot PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
# The HDMI kiosk (hdmi_kiosk.cpp): its own executable, a fullscreen X11 window showing the frames the HDMI mirror
# publishes. Built where Xlib's header is (the cross image has libx11-dev:armhf; linked by name, as ALSA is, from the
# compiler's multiarch paths); the board needs libx11-6:armhf.
include(CheckIncludeFileCXX)
unset(DELUGE_HAVE_XLIB CACHE) # checked afresh each configure: a build folder may outlive an image without Xlib
check_include_file_cxx(X11/Xlib.h DELUGE_HAVE_XLIB)
if (DELUGE_HAVE_XLIB)
  add_executable(HdmiKiosk EXCLUDE_FROM_ALL hdmi_kiosk.cpp hdmi_dashboard.cpp hdmi_mix_page.cpp wav_take.cpp push_mix_page.cpp hdmi_mirror.cpp font5x7.cpp
    readout.cpp hdmi_shared.cpp hdmi_shm.cpp)
  target_include_directories(HdmiKiosk PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../firmware) # engine_status.h's plain struct
  target_link_libraries(HdmiKiosk PRIVATE X11)
  set_target_properties(HdmiKiosk PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
else ()
  message(STATUS "No X11/Xlib.h: HdmiKiosk not built (the cross image has it: libx11-dev:armhf)")
endif ()
