cmake_minimum_required(VERSION 3.24)
project(DelugeTests)

# A compile database for clangd, which tests/.clangd points at in build/tests.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if (WIN32 AND NOT CMAKE_CXX_COMPILER_ID STREQUAL "Gcc")
    # CPPUTEST_PLATFORM defaults to Gcc, which causes the test binaries to
    # segfault on Windows/Clang builds, since they use the stdlib from MSVC.
    set(CPPUTEST_PLATFORM VisualCpp)
endif ()

set(DELUGE_C_STANDARD 23)
set(DELUGE_CXX_STANDARD 23)

enable_testing()

include(FetchContent)

# The DSP headers are written against Argon. Keep this tag in sync with lib/CMakeLists.txt.
FetchContent_Declare(argon
  GIT_REPOSITORY https://github.com/stellar-aria/argon
  GIT_TAG 4b8efc4f4f21595d454e415fb619dd91223c0400
)
FetchContent_MakeAvailable(argon)

# Argon falls back to SIMDe's <arm/neon.h> shim when the host isn't ARM, which is
# what lets the DSP headers build (and be specced) on a normal x86 dev machine.
# This is v0.8.4 pinned by hash for safety
FetchContent_Declare(simde
  GIT_REPOSITORY https://github.com/simd-everywhere/simde
  GIT_TAG 2a00b791016f71a2f49e2a51553e53987ad28a58
)
FetchContent_MakeAvailable(simde)

add_compile_options(-Wno-unknown-warning-option)
# Signed integers wrap around in every build of the engine here (the tests on a PC, armhf for the board and CI, the
# bounce, the fuzzer), as they do on the Deluge's processor. The engine overflows them on purpose, in phases, wavetable
# positions and Q31 sums; without this the compiler may assume that they never do and drop the range checks that
# follow, so that a wavetable lookup at a very high pitch reads far outside its table. Before any subdirectory, so that
# no target is left out. UBSan no longer reports a signed overflow because of it: it isn't undefined any more.
# unit/signed_wrap_tests.cpp fails without it.
add_compile_options(-fwrapv)
# Undefined behaviour stops the test which reaches it. CI runs the unit, instrument and parameter tests built so.
option(TESTS_UBSAN "Build the tests with UBSan, stopping at the first undefined behaviour" OFF)
if (TESTS_UBSAN)
    add_compile_options(-fsanitize=undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
    add_link_options(-fsanitize=undefined)
endif ()
# DELUGE_HOST_64BIT: build with the host's own 64-bit pointers, without -m32 (the start of a Mac build; the firmware
# doesn't compile 64-bit yet).
option(DELUGE_HOST_64BIT "Build the hosted tests with the host's 64-bit pointers, not -m32" OFF)

# The host the tests are built for (host_architecture.cmake): DELUGE_HOST_IS_X86, DELUGE_HOST_IS_A9, DELUGE_HOST_M32,
# DELUGE_HOST_POINTER_BITS.
include(${CMAKE_CURRENT_LIST_DIR}/host_architecture.cmake)

if (UNIX AND NOT APPLE)
    if (DELUGE_HOST_M32)
        add_compile_options(-m32)
        add_link_options(-m32)
    endif ()
    # Signed char everywhere, as the firmware is built (deluge/CMakeLists.txt): ARM's is unsigned otherwise. The host's
    # own code too, since it includes the engine's headers. The firmware's -ffast-math is for the engine's sources alone,
    # on ARM (unit/firmware/CMakeLists.txt).
    add_compile_options(-fsigned-char)
    if (DELUGE_HOST_IS_A9)
        # The Deluge's own A9 + NEON target. -fpermissive: argon casts vld1q_*_x3 pointers for an old GCC.
        add_compile_options(-mcpu=cortex-a9 -mfpu=neon -mfp16-format=ieee -mfloat-abi=hard -Wno-psabi $<$<COMPILE_LANGUAGE:CXX>:-fpermissive>)
        add_link_options(-mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard)
    endif ()
    # DELUGE_HOST_OPT: -Og to debug (default); -O2 to time code as the firmware ships it. More than one flag may be
    # given, separated by spaces, to compare builds: "-O3 -mtune=cortex-a53". After the target's, so that they win.
    set(DELUGE_HOST_OPT "-Og" CACHE STRING "Optimization for the hosted build")
    separate_arguments(host_opt UNIX_COMMAND "${DELUGE_HOST_OPT}")
    # DELUGE_HOST_DEBUG_INFO: for a debugger, macros and all (default); -g1 for no more than a file and line, which CI
    # builds (scripts/pc-suites.sh). It changes no code.
    set(DELUGE_HOST_DEBUG_INFO "-ggdb3" CACHE STRING "Debug info for the hosted build")
    add_compile_options(${host_opt} ${DELUGE_HOST_DEBUG_INFO})
    # The allocator's tests: on a 64-bit host built -m32, as they link (32bit_unit_tests/CMakeLists.txt). Not in a
    # 64-bit build, whose CppUTest is 64-bit too, nor on an ARM host, whose gcc has no -m32.
    if (DELUGE_HOST_M32)
        add_subdirectory(32bit_unit_tests)
    endif ()
endif ()
add_subdirectory(oled_handshake)
add_subdirectory(cv_gate)
add_subdirectory(spec)
add_subdirectory(unit)
add_subdirectory(unit/surface)
# The tests built on the firmware above its hardware: its sources need 32-bit pointers, as the firmware's are (with
# DELUGE_HOST_64BIT they are configured 64-bit, but don't compile yet).
if (UNIX AND NOT APPLE)
    # Hosted engines (../hosted/README.md): not upstream's, so outside src/.
    add_subdirectory(../hosted hosted)
    add_subdirectory(unit/firmware)
    add_subdirectory(unit/share_sync)
    add_subdirectory(unit/instruments)
    add_subdirectory(unit/render_spike)
    add_subdirectory(unit/headless)
    add_subdirectory(unit/bench)
    add_subdirectory(unit/bounce)
    add_subdirectory(unit/parameters)
endif ()
add_subdirectory(hardware)

add_subdirectory(section_reorder)
