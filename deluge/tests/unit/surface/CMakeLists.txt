# The Push 2 surface adapter: its sources are listed in surface_library.cmake (Surface, SurfaceRunner), and its tests are
# every *_tests.cpp in this folder.
include(${CMAKE_CURRENT_LIST_DIR}/surface_library.cmake)
# The adapter's core and screens, tested with no I/O and no firmware sources: this builds wherever CppUTest does.
file(GLOB surface_TESTS CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/*_tests.cpp)
# The master recorder's own tests too (../firmware/master_record.h): they need no firmware either. push_palette_file.cpp
# is SurfaceRunner's, which SurfaceTests doesn't link.
# So are the export job's (../firmware/export_job.h).
# The pad latency probe (../firmware/pad_latency.h) too: its tests are here, as it is the surface it times.
# push2_rawmidi.cpp and usb_midi_alsa.cpp too, on a stand-in for ALSA (fake_rawmidi.cpp): only ALSA's headers are needed.
add_executable(SurfaceTests ${surface_TESTS} push_palette_file.cpp push2_rawmidi.cpp usb_midi_alsa.cpp fake_rawmidi.cpp ../firmware/master_record.cpp ../firmware/free_room.cpp ../firmware/master_record_tests.cpp ../firmware/free_room_tests.cpp ../firmware/export_job.cpp ../firmware/export_job_tests.cpp ../firmware/pad_latency.cpp)
target_link_libraries(SurfaceTests PRIVATE Surface CppUTest)
# As the other unit tests build CppUTest: without its leak-checking operator new.
target_compile_definitions(SurfaceTests PRIVATE CPPUTEST_MEM_LEAK_DETECTION_DISABLED)
set_target_properties(SurfaceTests PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
add_test(NAME SurfaceTests COMMAND SurfaceTests)
# The surface adapter on the device, whole: the runner with the Push 2's MIDI over ALSA rawmidi (push2_rawmidi.cpp), and
# USB MIDI out's ports (usb_midi_alsa.cpp). ALSA is linked by name, as the host layer links it. Checked on the hardware;
# the engine (deluq) and HeadlessTests link it. The runner's objects are in this archive, not linked beside it: the
# runner opens the ports, so the linker must find them after it.
add_library(Push2Surface STATIC EXCLUDE_FROM_ALL $<TARGET_OBJECTS:SurfaceRunner> push2_rawmidi.cpp usb_midi_alsa.cpp)
target_link_libraries(Push2Surface PUBLIC Surface pthread ${CMAKE_DL_LIBS} asound)
set_target_properties(Push2Surface PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
# The HDMI screen's states (docs/ux/hdmi-mix-page.md, section 10), drawn by the kiosk's own code into PNG files, for
# looking at with no X and no board: HdmiPageShot <folder> [state...].
add_executable(HdmiPageShot EXCLUDE_FROM_ALL hdmi_page_shot.cpp)
# The Push 2 Mix page's design cases, drawn by its own render() into image files (PPM), to compare with the design's
# renders (docs/ux/push-mix-page/): MixPageShot <folder>.
add_executable(MixPageShot EXCLUDE_FROM_ALL push_mix_page_shot.cpp)
# The Push 2 Device page's, likewise (docs/ux/push-device-page/): DevicePageShot <folder>.
add_executable(DevicePageShot EXCLUDE_FROM_ALL push_device_page_shot.cpp)
foreach (shot IN ITEMS HdmiPageShot MixPageShot DevicePageShot)
  target_link_libraries(${shot} PRIVATE Surface)
  set_target_properties(${shot} PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
endforeach ()
# The HDMI kiosk (hdmi_kiosk.cpp): its own executable, a fullscreen X11 window showing the frames the HDMI mirror
# publishes. Built where Xlib's header is (the cross image has libx11-dev:armhf; linked by name, as ALSA is, from the
# compiler's multiarch paths); the board needs libx11-6:armhf.
include(CheckIncludeFileCXX)
unset(DELUGE_HAVE_XLIB CACHE) # checked afresh each configure: a build folder may outlive an image without Xlib
check_include_file_cxx(X11/Xlib.h DELUGE_HAVE_XLIB)
if (DELUGE_HAVE_XLIB)
  add_executable(HdmiKiosk EXCLUDE_FROM_ALL hdmi_kiosk.cpp)
  target_link_libraries(HdmiKiosk PRIVATE SurfaceRunner DeluqVersion X11) # SurfaceRunner: the mirror's shared memory, hdmi_shm.cpp
  set_target_properties(HdmiKiosk PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
else ()
  message(STATUS "No X11/Xlib.h: HdmiKiosk not built (the cross image has it: libx11-dev:armhf)")
endif ()
