# The host the tests are built for, decided once for every directory of deluge/tests: its CMakeLists.txt includes this
# before adding any, after DELUGE_HOST_64BIT. host64-config-check.sh also includes it alone, to configure it natively
# on the UNO Q. Both architectures are asked of the compiler, not of the processor's name: a native armhf container
# on a 64-bit kernel is named aarch64.
#   DELUGE_HOST_IS_X86  an x86 compiler, 32- or 64-bit (__x86_64__, __i386__): its float math needs SSE to round as
#                       the Deluge does.
#   DELUGE_HOST_IS_A9   a 32-bit ARM compiler (__arm__, 4-byte pointers; armhf, e.g. on the UNO Q's A53): the Deluge's
#                       own Cortex-A9 + NEON target, so the firmware's ARM-only code is built as on the Deluge. A 64-bit
#                       ARM compiler (arm64, aarch64) is not the Deluge's A9 and takes the other path.
#   DELUGE_HOST_M32     a 64-bit x86 Linux compiler building with 32-bit pointers (-m32), as the firmware's are, which
#                       the memory tests assume: unless DELUGE_HOST_64BIT. Any other 64-bit compiler has no -m32, so
#                       without DELUGE_HOST_64BIT the configure stops.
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
    if (NOT DELUGE_HOST_IS_X86)
        message(FATAL_ERROR "A 64-bit ${CMAKE_SYSTEM_PROCESSOR} compiler that isn't x86 has no -m32, so the tests can't "
            "be built 32-bit with it: configure with -DDELUGE_HOST_64BIT=ON, or use a 32-bit compiler (armhf).")
    endif ()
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
