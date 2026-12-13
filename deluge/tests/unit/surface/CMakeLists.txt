# The Push 2 surface adapter's core (pure, no I/O, no firmware sources): it builds wherever CppUTest does.
add_executable(SurfaceTests surface_tests.cpp push2_display_tests.cpp hdmi_mirror_tests.cpp display_out_tests.cpp
  hdmi_shared_tests.cpp surface_core.cpp surface_mapping.cpp push2_display.cpp hdmi_mirror.cpp display_out.cpp hdmi_shared.cpp)
target_link_libraries(SurfaceTests PRIVATE CppUTest)
# The PIC link's framing, shared with the serial ports module (../firmware/pic_protocol.h, no firmware headers).
target_include_directories(SurfaceTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../firmware)
# As the other unit tests build CppUTest: without its leak-checking operator new.
target_compile_definitions(SurfaceTests PRIVATE CPPUTEST_MEM_LEAK_DETECTION_DISABLED)
set_target_properties(SurfaceTests PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
add_test(NAME SurfaceTests COMMAND SurfaceTests)
# The surface adapter: the core and its link to the PIC's plug in the serial ports module (../firmware/serial_ports.h),
# for the executables that run the firmware, which link the module (the common host library).
add_library(SurfaceLink STATIC EXCLUDE_FROM_ALL surface_link.cpp surface_core.cpp surface_mapping.cpp push2_display.cpp)
target_include_directories(SurfaceLink PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/../firmware)
set_target_properties(SurfaceLink PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
# The surface adapter on the device: the link on a thread of its own, driving the Push 2's display through libusb
# (push2_usb.cpp). libusb is loaded when the display opens (dlopen), not linked: building needs neither libusb nor its
# header, and only showing the display needs libusb-1.0-0:armhf on the board.
# Checked on the hardware; only HeadlessTests links it.
add_library(Push2Surface STATIC EXCLUDE_FROM_ALL surface_runner.cpp push2_usb.cpp)
target_link_libraries(Push2Surface PUBLIC SurfaceLink pthread ${CMAKE_DL_LIBS})
set_target_properties(Push2Surface PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
