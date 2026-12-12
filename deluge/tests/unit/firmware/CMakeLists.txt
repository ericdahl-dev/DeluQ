# The firmware above its hardware, which the instrument and parameter tests build on: the instruments, the song,
# playback, the MIDI engine, the UI and what it draws into, built whole. What isn't built, the start-up, the drivers
# and the audio engine the codec drives, stands in in the unbuilt_*.cpp files (unbuilt.h): each function with the
# firmware's signature and each variable with its type and the firmware's value.
#
# Its sources need a host whose pointers are 32 bits wide, as the firmware's are, so this is only built on Linux, as in
# CI, where the tests are built 32-bit unless DELUGE_HOST_64BIT is on (see ../../CMakeLists.txt).
set(firmware ${CMAKE_CURRENT_SOURCE_DIR}/../../../src/deluge)
file(GLOB_RECURSE firmware_SOURCES CONFIGURE_DEPENDS ${firmware}/*.cpp ${firmware}/*.c)
# Start-up, the firmware's own allocator, the drivers, the encoders' interrupts, the debug port, and the audio engine,
# which the codec drives: not built.
list(FILTER firmware_SOURCES EXCLUDE REGEX
  "/src/deluge/(memory|drivers|testing|version)/|/io/debug/|/hid/encoders\\.cpp$")
# The audio engine itself, unless DELUGE_HOST_AUDIO_ENGINE builds it to play through ALSA (host_audio_alsa.cpp).
option(DELUGE_HOST_AUDIO_ENGINE "Build the firmware's audio engine, playing through ALSA (Linux, ARM)" OFF)
if (NOT DELUGE_HOST_AUDIO_ENGINE)
  list(FILTER firmware_SOURCES EXCLUDE REGEX "/processing/engines/audio_engine\\.cpp$")
endif ()
# The firmware's start-up and main loop, headless (host_main.cpp): with the audio engine, the firmware's own task
# scheduler and its start-up (deluge.cpp) are built, and the card is a disk image file.
option(DELUGE_HOST_MAIN_LOOP "Build the firmware's start-up and task scheduler, headless (needs DELUGE_HOST_AUDIO_ENGINE)" OFF)
if (DELUGE_HOST_MAIN_LOOP AND NOT DELUGE_HOST_AUDIO_ENGINE)
  message(FATAL_ERROR "DELUGE_HOST_MAIN_LOOP needs DELUGE_HOST_AUDIO_ENGINE")
endif ()
if (DELUGE_HOST_MAIN_LOOP)
  file(GLOB scheduler_SOURCES CONFIGURE_DEPENDS ${firmware}/../OSLikeStuff/task_scheduler/*.cpp)
  list(APPEND firmware_SOURCES ${scheduler_SOURCES} ${firmware}/hid/encoders.cpp)
else ()
  list(FILTER firmware_SOURCES EXCLUDE REGEX "/src/deluge/deluge\\.cpp$")
endif ()
# The card's file system, the firmware's printf and the virtual analog oscillators (src/dsp), built as the firmware
# builds them.
list(APPEND firmware_SOURCES ${firmware}/../fatfs/ff.c ${firmware}/../fatfs/ffunicode.c
  ${firmware}/../fatfs/fatfs.cpp ${firmware}/../lib/printf.c ${firmware}/../dsp/fixed/osc/analog/part.cpp)
# ARM-only code: the live pitch shifter's NEON, and the supersaw's (src/dsp), built on a 32-bit ARM host as on the
# Deluge. A 64-bit ARM host (arm64, aarch64) is not the Deluge's A9 and takes the other path.
if (CMAKE_SYSTEM_PROCESSOR MATCHES "^arm" AND CMAKE_SIZEOF_VOID_P EQUAL 4)
  list(APPEND firmware_SOURCES ${firmware}/../dsp/fixed/osc/supersaw.cpp)
else ()
  list(FILTER firmware_SOURCES EXCLUDE REGEX "/processing/live/live_pitch_shifter_play_head\\.cpp$")
endif ()
# On a 32-bit ARM host, __arm__ selects the firmware's hardware paths: chainload.cpp is replaced, and unbuilt_arm.cpp
# stands in.
if (CMAKE_SYSTEM_PROCESSOR MATCHES "^arm" AND CMAKE_SIZEOF_VOID_P EQUAL 4)
  list(FILTER firmware_SOURCES EXCLUDE REGEX "/util/chainload\\.cpp$")
  list(APPEND firmware_SOURCES ${CMAKE_CURRENT_LIST_DIR}/unbuilt_arm.cpp)
endif ()

# The firmware's version, as its build gives it (project() in ../../../CMakeLists.txt): a song is saved with it, and a
# load converts a file from older firmware by it. The headers and strings are the firmware's own templates, filled as a
# release build fills them.
file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/../../../CMakeLists.txt deluge_version REGEX "^ *VERSION [0-9]+\\.[0-9]+\\.[0-9]+")
string(REGEX MATCH "([0-9]+)\\.([0-9]+)\\.([0-9]+)" PROJECT_VERSION "${deluge_version}")
set(PROJECT_VERSION_MAJOR ${CMAKE_MATCH_1})
set(PROJECT_VERSION_MINOR ${CMAKE_MATCH_2})
set(PROJECT_VERSION_PATCH ${CMAKE_MATCH_3})
set(BUILD_VERSION_STRING "c${PROJECT_VERSION}")
set(BUILD_VERSION_STRING_SHORT "c${PROJECT_VERSION}")
set(GIT_COMMIT_SHORT "host")
set(firmware_version ${CMAKE_CURRENT_BINARY_DIR}/version)
configure_file(${firmware}/util/firmware_version.h.in ${firmware_version}/util/firmware_version.h @ONLY)
configure_file(${firmware}/version/version.h.in ${firmware_version}/version.h @ONLY)
configure_file(${firmware}/version/version.cpp.in ${firmware_version}/version.cpp @ONLY)

set(firmware_INCLUDES
  ${firmware_version}
  ${CMAKE_CURRENT_SOURCE_DIR}/host
  ${CMAKE_CURRENT_SOURCE_DIR}/../parameters
  ${CMAKE_CURRENT_SOURCE_DIR}/../../32bit_unit_tests/mocks
  ${CMAKE_CURRENT_SOURCE_DIR}/../../../src
  ${firmware}
  ${CMAKE_CURRENT_SOURCE_DIR}/../../../src/NE10/inc
  ${CMAKE_CURRENT_SOURCE_DIR}/../../../src/lib
  ${CMAKE_CURRENT_SOURCE_DIR}/../../../src/OSLikeStuff
  ${CMAKE_CURRENT_SOURCE_DIR}/../../../src/fatfs
  ${simde_SOURCE_DIR}/simde)

add_library(HostedFirmware STATIC ${firmware_SOURCES})
target_include_directories(HostedFirmware PRIVATE ${firmware_INCLUDES})
# As the firmware is built: its scheduler's code paths (USE_TASK_MANAGER).
target_compile_definitions(HostedFirmware PRIVATE IN_UNIT_TESTS=1 USE_TASK_MANAGER CPPUTEST_MEM_LEAK_DETECTION_DISABLED)
# The firmware's own sync helpers, not the unit tests' mocks of what they call.
set_source_files_properties(${firmware}/model/sync.cpp PROPERTIES COMPILE_OPTIONS -UIN_UNIT_TESTS)
# The firmware's own warnings are the firmware build's to report.
target_compile_options(HostedFirmware PRIVATE -w -ffunction-sections -fdata-sections)
target_link_libraries(HostedFirmware PRIVATE CppUTestExt argon etl::etl)
set_target_properties(HostedFirmware PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON C_STANDARD 23)

# What the tests give the firmware in place of its hardware and start-up, linked into each test executable as objects
# the firmware library's references resolve to: the stand-ins, the display, and the parameter tests' allocator.
# Start-up and the scheduler: the firmware's own, headless (DELUGE_HOST_MAIN_LOOP), or stand-ins.
if (DELUGE_HOST_MAIN_LOOP)
  set(host_startup_SOURCES host_main.cpp host_clock.cpp host_hardware.cpp host_card.cpp)
else ()
  set(host_startup_SOURCES unbuilt_scheduler.cpp unbuilt_startup.cpp unbuilt_card.cpp)
endif ()
add_library(FirmwareHost OBJECT
  host_services.cpp
  $<IF:$<BOOL:${DELUGE_HOST_AUDIO_ENGINE}>,host_audio_alsa.cpp,unbuilt_audio.cpp>
  unbuilt_drivers.cpp
  unbuilt_dsp.cpp
  unbuilt_memory.cpp
  ${host_startup_SOURCES}
  ${firmware_version}/version.cpp
  ../parameters/mocks/memory.cpp)
target_include_directories(FirmwareHost PUBLIC ${firmware_INCLUDES})
# What the tests share in this directory: their leak checks.
target_include_directories(FirmwareHost PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(FirmwareHost PUBLIC IN_UNIT_TESTS=1 CPPUTEST_MEM_LEAK_DETECTION_DISABLED)
target_compile_options(FirmwareHost PRIVATE -ffunction-sections -fdata-sections)
target_link_libraries(FirmwareHost PUBLIC HostedFirmware CppUTestExt argon etl::etl)
if (DELUGE_HOST_AUDIO_ENGINE)
  target_compile_definitions(FirmwareHost PUBLIC DELUGE_HOST_AUDIO_ENGINE=1)
  if (DELUGE_HOST_MAIN_LOOP)
    target_compile_definitions(FirmwareHost PUBLIC DELUGE_HOST_MAIN_LOOP=1)
  endif ()
  target_link_libraries(FirmwareHost PUBLIC asound)
endif ()
set_target_properties(FirmwareHost PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
