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
FetchContent_Declare(simde
  GIT_REPOSITORY https://github.com/simd-everywhere/simde
  GIT_TAG v0.8.2
)
FetchContent_MakeAvailable(simde)

add_compile_options(-Wno-unknown-warning-option)
# Undefined behaviour stops the test which reaches it. CI runs the unit, instrument and parameter tests built so.
option(TESTS_UBSAN "Build the tests with UBSan, stopping at the first undefined behaviour" OFF)
if (TESTS_UBSAN)
    add_compile_options(-fsanitize=undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
    add_link_options(-fsanitize=undefined)
endif ()
# DELUGE_HOST_64BIT: build with the host's own 64-bit pointers, without -m32 (the start of a Mac build; the firmware
# doesn't compile 64-bit yet).
option(DELUGE_HOST_64BIT "Build the hosted tests with the host's 64-bit pointers, not -m32" OFF)

# The host the tests are built for, decided here once for every directory below. Both architectures are asked of the
# compiler, not of the processor's name: a native armhf container on a 64-bit kernel is named aarch64.
#   DELUGE_HOST_IS_X86  an x86 compiler, 32- or 64-bit (__x86_64__, __i386__): its float maths needs SSE to round as
#                       the Deluge does.
#   DELUGE_HOST_IS_A9   a 32-bit ARM compiler (__arm__, 4-byte pointers; armhf, e.g. on the UNO Q's A53): the Deluge's
#                       own Cortex-A9 + NEON target, so the firmware's ARM-only code is built as on the Deluge. A 64-bit
#                       ARM compiler (arm64, aarch64) is not the Deluge's A9 and takes the other path.
#   DELUGE_HOST_M32     a 64-bit Linux host building with 32-bit pointers (-m32), as the firmware's are, which the
#                       memory tests assume: unless DELUGE_HOST_64BIT.
#   DELUGE_HOST_POINTER_BITS  32 or 64: the pointers the hosted tests are built with, as the line below prints it
#                       (host64-config-check.sh reads it).
include(CheckSymbolExists)
check_symbol_exists(__x86_64__ "" DELUGE_HOST_COMPILER_X86_64)
check_symbol_exists(__i386__ "" DELUGE_HOST_COMPILER_I386)
if (DELUGE_HOST_COMPILER_X86_64 OR DELUGE_HOST_COMPILER_I386)
    set(DELUGE_HOST_IS_X86 ON)
else ()
    set(DELUGE_HOST_IS_X86 OFF)
endif ()
check_symbol_exists(__arm__ "" DELUGE_HOST_COMPILER_ARM32)
if (DELUGE_HOST_COMPILER_ARM32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
    set(DELUGE_HOST_IS_A9 ON)
else ()
    set(DELUGE_HOST_IS_A9 OFF)
endif ()
if (UNIX AND NOT APPLE AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND NOT DELUGE_HOST_64BIT)
    set(DELUGE_HOST_M32 ON)
else ()
    set(DELUGE_HOST_M32 OFF)
endif ()
if (CMAKE_SIZEOF_VOID_P EQUAL 8 AND NOT DELUGE_HOST_M32)
    set(DELUGE_HOST_POINTER_BITS 64)
else ()
    set(DELUGE_HOST_POINTER_BITS 32)
endif ()
message(STATUS "Deluge host: ${CMAKE_SYSTEM_PROCESSOR}, ${DELUGE_HOST_POINTER_BITS}-bit pointers, "
    "A9 ${DELUGE_HOST_IS_A9}, x86 ${DELUGE_HOST_IS_X86}")

if (UNIX AND NOT APPLE)
    if (DELUGE_HOST_M32)
        add_compile_options(-m32)
        add_link_options(-m32)
    endif ()
    # DELUGE_HOST_OPT: -Og to debug (default); -O2 to time code as the firmware ships it.
    set(DELUGE_HOST_OPT "-Og" CACHE STRING "Optimization for the hosted build")
    add_compile_options(${DELUGE_HOST_OPT} -ggdb3)
    if (DELUGE_HOST_IS_A9)
        # The Deluge's own A9 + NEON target. -fpermissive: argon casts vld1q_*_x3 pointers for an old GCC.
        add_compile_options(-mcpu=cortex-a9 -mfpu=neon -mfp16-format=ieee -mfloat-abi=hard -Wno-psabi $<$<COMPILE_LANGUAGE:CXX>:-fpermissive>)
        add_link_options(-mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard)
    endif ()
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
    add_subdirectory(unit/firmware)
    add_subdirectory(unit/instruments)
    add_subdirectory(unit/render_spike)
    add_subdirectory(unit/headless)
    add_subdirectory(unit/parameters)
endif ()
add_subdirectory(hardware)

add_subdirectory(section_reorder)
