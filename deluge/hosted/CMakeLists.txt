# Hosted engines: whole synths that are not the Deluge's own, which a Sound plays through in place of its Voices
# (README.md). Each is vendored unchanged in a folder of its own, with a PIN.md.
#
# Fm18pEngine: fm1-8p (fm1-8p/PIN.md), plain C99 in fixed point, built as its own Makefile builds it but for the
# optimization level, which is the hosted build's.
file(GLOB fm18p_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/fm1-8p/engine/*.c)
# M24's sound models (m24/PIN.md), made from their source by m24/make-models.py
file(GLOB_RECURSE m24_MODELS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/m24/models/*.cc)
add_library(Fm18pEngine STATIC ${fm18p_SOURCES} ${CMAKE_CURRENT_SOURCE_DIR}/fm1-8p/firmware/patch_codec.c
  ${CMAKE_CURRENT_SOURCE_DIR}/fm18p_hosted.cpp ${CMAKE_CURRENT_SOURCE_DIR}/hosted_slot.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/hosted_record_text.cpp ${CMAKE_CURRENT_SOURCE_DIR}/unplayable_samples.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/song_file_hooks.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/bass303/open303_hosted.cpp ${CMAKE_CURRENT_SOURCE_DIR}/bass303/open303/bass303.c
  ${CMAKE_CURRENT_SOURCE_DIR}/mini/mini_hosted.cpp ${CMAKE_CURRENT_SOURCE_DIR}/drum/drum_hosted.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/rxl/rxl_hosted.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/m24/m24_hosted.cpp ${CMAKE_CURRENT_SOURCE_DIR}/m24/m24_voice.cpp ${m24_MODELS}
  ${CMAKE_CURRENT_SOURCE_DIR}/haze/haze.cpp ${CMAKE_CURRENT_SOURCE_DIR}/haze/haze_texture.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/haze/haze_values.cpp)
target_include_directories(Fm18pEngine PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(Fm18pEngine PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/fm1-8p/engine)
set_target_properties(Fm18pEngine PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
# The audio routine calls it: no exceptions or run-time type information to pay for, as in the firmware.
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/fm18p_hosted.cpp ${CMAKE_CURRENT_SOURCE_DIR}/hosted_record_text.cpp
  PROPERTIES COMPILE_OPTIONS "-fno-exceptions")
target_compile_options(Fm18pEngine PRIVATE -ffunction-sections -fdata-sections)
# The 303 (bass303/PIN.md): Open303 as fm1-x0x ported it, vendored unchanged in bass303/open303, GPL-3.0-only, with
# its wrapper. Single-precision float, built without fused multiply-add so that every build makes the same samples
# (bass303/armhf.sh compared armhf with x86). bass303_hosted.cpp, DeluQ's own first voice, is not built here: only
# bass303/run.sh's standalone tests use it.
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/bass303/open303_hosted.cpp
  PROPERTIES COMPILE_OPTIONS "-fno-exceptions;-ffp-contract=off")
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/bass303/open303/bass303.c
  PROPERTIES COMPILE_OPTIONS "-ffp-contract=off;-w")
# MINI (mini/PIN.md): DeluQ's own three-oscillator monosynth. Single-precision float with no libm in the render,
# built without fused multiply-add for the same reason (mini/armhf.sh compares armhf with x86).
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/mini/mini_hosted.cpp
  PROPERTIES COMPILE_OPTIONS "-fno-exceptions;-ffp-contract=off")
# DRUM (drum/PIN.md): DeluQ's own drum synth voice, under the same rules; the unit test pins a hash of its presets
# that armhf and x86 must both give.
# On a PC the suites are 32-bit x86, whose default float math is the x87's, with more bits in between than a float has:
# SSE gives the single-precision results ARM and x86-64 give.
set(DRUM_OPTIONS "-fno-exceptions;-ffp-contract=off")
if (CMAKE_SYSTEM_PROCESSOR MATCHES "x86|i[3-6]86|AMD64|amd64")
  list(APPEND DRUM_OPTIONS -msse2 -mfpmath=sse)
endif ()
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/drum/drum_hosted.cpp
  PROPERTIES COMPILE_OPTIONS "${DRUM_OPTIONS}")
# RXL (rxl/PIN.md): the second drum synth, its voices from the LXR-02 firmware published by Erica Synths, modified,
# GPL-3.0-only. Built as DRUM is, for the same reasons.
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/rxl/rxl_hosted.cpp
  PROPERTIES COMPILE_OPTIONS "${DRUM_OPTIONS}")
# M24 (m24/PIN.md): the same float rules; the models are another's code, whose warnings are not ours to fix.
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/m24/m24_hosted.cpp ${CMAKE_CURRENT_SOURCE_DIR}/m24/m24_voice.cpp
  ${m24_MODELS} PROPERTIES COMPILE_OPTIONS "${DRUM_OPTIONS};-w")
# HAZE (haze/PIN.md), the texture effect the tracks send to: no synth, but built as those are, for the same reasons.
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/haze/haze.cpp ${CMAKE_CURRENT_SOURCE_DIR}/haze/haze_texture.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/haze/haze_values.cpp PROPERTIES COMPILE_OPTIONS "${DRUM_OPTIONS}")

# fm1-8p's frozen patch records (fm1-8p/tests/vectors/records.txt), as a table a test can walk without a file system:
# {id, hex} for each, in the file's order.
file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/fm1-8p/tests/vectors/records.txt fm18p_lines REGEX "^(record|hex) ")
set(fm18p_rows "")
set(fm18p_factory "")
foreach (line IN LISTS fm18p_lines)
  if (line MATCHES "^record (.*)$")
    set(fm18p_id "${CMAKE_MATCH_1}")
  elseif (line MATCHES "^hex ([0-9a-f]*)$")
    set(fm18p_hex "${CMAKE_MATCH_1}")
    string(APPEND fm18p_rows "\t{\"${fm18p_id}\", \"${fm18p_hex}\"},\n")
    if (fm18p_id MATCHES "^factory-[0-9][0-9]$")
      string(APPEND fm18p_factory "\t\"${fm18p_hex}\",\n")
    endif ()
  endif ()
endforeach ()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/fm1-8p/tests/vectors/records.txt)
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/generated/fm18p_vector_records.h CONTENT
"/* Generated from fm1-8p/tests/vectors/records.txt (deluge/hosted/CMakeLists.txt). */
static const struct {
	const char* id;
	const char* hex;
} fm18p_vector_records[] = {
${fm18p_rows}};
" @ONLY)
# And what each record loads as, there too: its name and every param by the engine's own name
# ({record id, param or null for the name, value, name}), for the value-by-value check.
file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/fm1-8p/tests/vectors/records.txt fm18p_all REGEX "^(record |name|[a-z0-9_]+ -?[0-9]+$)")
set(fm18p_expected "")
foreach (line IN LISTS fm18p_all)
  if (line MATCHES "^record (.*)$")
    set(fm18p_at "${CMAKE_MATCH_1}")
  elseif (line MATCHES "^name ?(.*)$")
    string(APPEND fm18p_expected "\t{\"${fm18p_at}\", nullptr, 0, \"${CMAKE_MATCH_1}\"},\n")
  elseif (line MATCHES "^([a-z0-9_]+) (-?[0-9]+)$")
    string(APPEND fm18p_expected "\t{\"${fm18p_at}\", \"${CMAKE_MATCH_1}\", ${CMAKE_MATCH_2}, nullptr},\n")
  endif ()
endforeach ()
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/generated/fm18p_vector_expected.h CONTENT
"/* Generated from fm1-8p/tests/vectors/records.txt (deluge/hosted/CMakeLists.txt). */
static const struct {
	const char* id;
	const char* param;
	int value;
	const char* name;
} fm18p_vector_expected[] = {
${fm18p_expected}};
" @ONLY)

# The 32 factory tones (factory-01 to factory-32 there), as hex records, in the JX-8P's order.
file(CONFIGURE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/generated/fm18p_factory_tones.h CONTENT
"/* Generated from fm1-8p/tests/vectors/records.txt (deluge/hosted/CMakeLists.txt). */
static const char* const fm18p_factory_tones[] = {
${fm18p_factory}};
" @ONLY)
target_include_directories(Fm18pEngine PUBLIC ${CMAKE_CURRENT_BINARY_DIR}/generated)
