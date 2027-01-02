# The firmware above its hardware, which the instrument, parameter, render spike and headless tests build on: the
# instruments, the song, playback, the MIDI engine, the UI and what it draws into, built whole. What isn't built stands
# in in the host's files: each function with the firmware's signature and each variable with its type and the
# firmware's value (unbuilt.h).
#
# Each test executable links one host profile, which is what it runs the firmware on (README.md):
#   instrument  (InstrumentTests, ParameterTests): no audio engine, no scheduler, no start-up; the tests' display.
#   engine      (RenderSpike): the firmware's audio engine playing through ALSA, without its scheduler or start-up.
#   headless    (HeadlessTests): the firmware's start-up, task scheduler and audio engine; the card is a disk image.
# The firmware's sources are built once, whatever the profiles: HostedFirmware holds what every profile runs, and
# FirmwareAudioEngine and FirmwareMainLoop what only some do. Every executable builds in the same build folder; the
# options below only turn executables on.
#
# Its sources need a host whose pointers are 32 bits wide, as the firmware's are, so this is only built on Linux, as in
# CI, where the tests are built 32-bit unless DELUGE_HOST_64BIT is on (see ../../CMakeLists.txt).
option(DELUGE_HOST_AUDIO_ENGINE "Build RenderSpike, on the engine profile (the audio engine through ALSA)" OFF)
option(DELUGE_HOST_MAIN_LOOP "Build HeadlessTests, on the headless profile (start-up and task scheduler)" OFF)

set(firmware ${CMAKE_CURRENT_SOURCE_DIR}/../../../src/deluge)
file(GLOB_RECURSE firmware_SOURCES CONFIGURE_DEPENDS ${firmware}/*.cpp ${firmware}/*.c)
# The firmware's own allocator, the drivers, the debug port and the version template: not built. The encoders' file
# sets up their interrupts: only the headless profile builds it.
list(FILTER firmware_SOURCES EXCLUDE REGEX
  "/src/deluge/(memory|drivers|testing|version)/|/io/debug/|/hid/encoders\\.cpp$")
# The audio engine, which the codec drives, and the start-up (deluge.cpp): built apart, for the profiles that run them
# (below).
list(FILTER firmware_SOURCES EXCLUDE REGEX "/processing/engines/audio_engine\\.cpp$|/src/deluge/deluge\\.cpp$")
# The card's file system, the firmware's printf and the virtual analog and physical engines (src/dsp), built as the
# firmware builds them.
list(APPEND firmware_SOURCES ${firmware}/../fatfs/ff.c ${firmware}/../fatfs/ffunicode.c
  ${firmware}/../fatfs/fatfs.cpp ${firmware}/../lib/printf.c ${firmware}/../dsp/fixed/osc/analog/part.cpp
  ${firmware}/../dsp/fixed/osc/physical/part.cpp)
# ARM-only code: the live pitch shifter's NEON, and the supersaw's (src/dsp), built on the Deluge's A9 as on the
# Deluge (DELUGE_HOST_IS_A9, ../../host_architecture.cmake). Any other host takes the other path.
if (DELUGE_HOST_IS_A9)
  list(APPEND firmware_SOURCES ${firmware}/../dsp/fixed/osc/supersaw.cpp)
else ()
  list(FILTER firmware_SOURCES EXCLUDE REGEX "/processing/live/live_pitch_shifter_play_head\\.cpp$")
endif ()
# NE10's int32 real FFTs (wavetables and sample pitch detection) and the DX7 operators' kernel. On the A9, the Deluge's
# own NEON: NE10's intrinsics and the kernel's assembly. Any other host has no assembler for the one and no "fpu=neon"
# target for the other, so it runs the C that NE10 and the DX7 engine have beside them, under the NEON's names
# (host_dsp_c.cpp).
set(ne10 ${firmware}/../NE10)
set(ne10_SOURCES ${ne10}/modules/dsp/NE10_fft.c ${ne10}/modules/dsp/NE10_fft_int32.c
  ${ne10}/modules/dsp/NE10_fft_generic_int32.cpp)
if (DELUGE_HOST_IS_A9)
  list(APPEND ne10_SOURCES ${ne10}/modules/dsp/NE10_fft_int32.neonintrinsic.c
    ${ne10}/modules/dsp/NE10_fft_generic_int32.neonintrinsic.cpp)
  enable_language(ASM)
  set(fm_kernel ${firmware}/dsp/dx/neon_fm_kernel.s)
  list(APPEND firmware_SOURCES ${fm_kernel})
  # It is written in ARM instructions, and Debian's compiler assembles Thumb unless told; and it doesn't say that it
  # needs no executable stack, without which the linker gives the whole program one.
  set_source_files_properties(${fm_kernel} PROPERTIES COMPILE_OPTIONS "-marm;-Wa,--noexecstack")
else ()
  list(APPEND firmware_SOURCES ${CMAKE_CURRENT_LIST_DIR}/host_dsp_c.cpp)
endif ()
set_source_files_properties(${ne10_SOURCES} PROPERTIES INCLUDE_DIRECTORIES "${ne10}/common;${ne10}/modules/dsp")
list(APPEND firmware_SOURCES ${ne10_SOURCES})
# On the A9, __arm__ selects the firmware's hardware paths: chainload.cpp is replaced, and unbuilt_arm.cpp stands in.
if (DELUGE_HOST_IS_A9)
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
  ${CMAKE_CURRENT_SOURCE_DIR}/../../../hosted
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

# deluge_firmware_library(<name> <STATIC|OBJECT> <sources>...): firmware sources, built as the firmware builds them.
function(deluge_firmware_library name type)
  add_library(${name} ${type} ${ARGN})
  target_include_directories(${name} PRIVATE ${firmware_INCLUDES})
  # As the firmware is built: its scheduler's code paths (USE_TASK_MANAGER).
  target_compile_definitions(${name} PRIVATE IN_UNIT_TESTS=1 USE_TASK_MANAGER CPPUTEST_MEM_LEAK_DETECTION_DISABLED)
  # The firmware's own warnings are the firmware build's to report.
  target_compile_options(${name} PRIVATE -w -ffunction-sections -fdata-sections)
  # -ffast-math as in deluge/CMakeLists.txt, and only here: it lets the compiler assume no infinity and no NaN, and the
  # host's own code uses both. Not at link time, though the firmware has it there too: on Linux that links GCC's
  # crtfastmath.o, which flushes denormals to zero in every thread. The Deluge doesn't flush them: its firmware is linked
  # with -nostartfiles, so without that file, and nothing in it sets FPSCR's flush-to-zero bit (NEON always flushes, on
  # both). So nor do we (docs/benchmarks/hardware-compare.md). On the Deluge's own target only: x86's x87 math rounds unlike the Deluge's either way, and a save from
  # an x86 build is a test's reference to the byte (headless/more_sections_tests.cpp). (-fsigned-char, the firmware's
  # other flag that changes results, is everyone's: ../../CMakeLists.txt.)
  if (DELUGE_HOST_IS_A9)
    target_compile_options(${name} PRIVATE -ffast-math)
  endif ()
  # Fm18pEngine: the hosted engines (deluge/hosted), which a Sound in a hosted synth mode plays through.
  target_link_libraries(${name} PUBLIC Fm18pEngine)
  target_link_libraries(${name} PRIVATE CppUTestExt argon etl::etl)
  set_target_properties(${name} PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON C_STANDARD 23)
endfunction()
# What every profile runs. The linker takes from it what each executable reaches.
# engine_build_flags.cpp: the flags they are built with, for the tests to check.
deluge_firmware_library(HostedFirmware STATIC ${firmware_SOURCES} engine_build_flags.cpp)
# The firmware's own sync helpers, not the unit tests' mocks of what they call.
set_source_files_properties(${firmware}/model/sync.cpp PROPERTIES COMPILE_OPTIONS -UIN_UNIT_TESTS)
# Upstream's delayMS() can wait 2 s when its thread is held off: its name is moved aside, and host_time.cpp defines it.
set_source_files_properties(${firmware}/util/cfunctions.c PROPERTIES COMPILE_DEFINITIONS "delayMS=delayMSOnTheDeluge")
# The audio engine (engine and headless profiles), and the start-up, the task scheduler and the encoders' file
# (headless profile). Built only when a profile that runs them is.
deluge_firmware_library(FirmwareAudioEngine OBJECT EXCLUDE_FROM_ALL ${firmware}/processing/engines/audio_engine.cpp)
file(GLOB scheduler_SOURCES CONFIGURE_DEPENDS ${firmware}/../OSLikeStuff/task_scheduler/*.cpp)
deluge_firmware_library(FirmwareMainLoop OBJECT EXCLUDE_FROM_ALL
  ${firmware}/deluge.cpp ${scheduler_SOURCES} ${firmware}/hid/encoders.cpp)
# The firmware's own allocator (memory/), for the profiles that run the audio engine: its regions, the queues of
# memory it can steal back, and the fast paths. Not operators.cpp, which would route the host's own new and delete
# (libstdc++, the sanitizers) into it; the firmware never needs that here, since its objects come from the allocator
# by name. host_memory.cpp maps the memory the regions are in and gives the linker symbols they are bounded by.
# Two of general_memory_allocator.cpp's functions are the Deluge's alone and the host has its own: the stack check
# (against the firmware's stack in internal RAM) and delugeDealloc() (which, built for unit tests, calls free()).
# Their names are moved aside in that file, and host_memory.cpp defines them.
deluge_firmware_library(FirmwareMemory OBJECT EXCLUDE_FROM_ALL ${firmware}/memory/general_memory_allocator.cpp
  ${firmware}/memory/memory_region.cpp ${firmware}/memory/cache_manager.cpp
  ${firmware}/memory/memory_allocator_interface.cpp)
set_source_files_properties(${firmware}/memory/general_memory_allocator.cpp
  PROPERTIES COMPILE_DEFINITIONS "checkStack=checkStackOnTheDeluge;delugeDealloc=delugeDeallocInUnitTests")

# The common host library: what the tests give the firmware in place of its hardware and start-up, the same in every
# profile: the stand-ins for the drivers, the DSP and the allocator's fast paths, the services every test uses, the
# version.
add_library(HostCommon OBJECT
  host_services.cpp
  host_encoder_pins.cpp
  host_time.cpp
  host_clock_scale.cpp
  host_divide.cpp
  serial_ports.cpp
  output_meters.cpp
  engine_late.cpp
  popup_text.cpp
  unbuilt_drivers.cpp
  unbuilt_dsp.cpp
  ${firmware_version}/version.cpp)
target_include_directories(HostCommon PUBLIC ${firmware_INCLUDES})
# What the tests share in this directory: their leak checks, what they set and read of the firmware, the codec.
target_include_directories(HostCommon PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(HostCommon PUBLIC IN_UNIT_TESTS=1 CPPUTEST_MEM_LEAK_DETECTION_DISABLED)
target_compile_options(HostCommon PRIVATE -ffunction-sections -fdata-sections)
target_link_libraries(HostCommon PUBLIC CppUTestExt argon etl::etl)
set_target_properties(HostCommon PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)

# Builds the firmware with PARAMETER_RESOLVED_VERIFY, which checks every resolved render read against the parameter's
# layers. The parameter tests then fail if any read mismatched. On every library which compiles the firmware's headers,
# so they agree on them.
option(PARAMETER_TESTS_RESOLVED_VERIFY "Check every resolved render read in the tests built on the firmware" OFF)
if (PARAMETER_TESTS_RESOLVED_VERIFY)
  foreach (library HostedFirmware FirmwareAudioEngine FirmwareMainLoop FirmwareMemory HostCommon)
    target_compile_definitions(${library} PUBLIC PARAMETER_RESOLVED_VERIFY)
  endforeach ()
endif ()

# deluge_host_profile(<name> <host sources>... [FIRMWARE <firmware object libraries>...] [LIBS <libraries>...]): a host
# profile, which a test executable links (target_link_libraries(<test> PRIVATE <name>)) to get, as objects, the
# profile's own stand-ins, the common host library and the firmware the profile runs, then the firmware every profile
# runs (HostedFirmware). Objects, not archives, so each stand-in is linked whether or not something reaches it first
# (a display, a clock started with the program), and --gc-sections drops what nothing reaches.
function(deluge_host_profile name)
  cmake_parse_arguments(PARSE_ARGV 1 profile "" "" "FIRMWARE;LIBS")
  add_library(${name} OBJECT EXCLUDE_FROM_ALL ${profile_UNPARSED_ARGUMENTS})
  target_compile_options(${name} PRIVATE -ffunction-sections -fdata-sections)
  set(objects $<TARGET_OBJECTS:HostCommon>)
  foreach (library IN LISTS profile_FIRMWARE)
    list(APPEND objects $<TARGET_OBJECTS:${library}>)
  endforeach ()
  # The objects first, so the firmware library after them resolves what they reach.
  target_link_libraries(${name} INTERFACE ${objects})
  target_link_libraries(${name} PUBLIC HostCommon HostedFirmware ${profile_LIBS})
  # Integer divisions (host_divide.cpp). On ARM, the static libgcc's, asked for by name (--undefined, so wherever in the
  # link it comes) and before the driver's own libraries, where a C++ program finds the shared one's. Only what is asked
  # for is taken: exceptions stay the shared one's, as libstdc++'s. On x86, wrapped.
  if (DELUGE_HOST_IS_A9)
    foreach (division IN ITEMS uidiv idiv uidivmod idivmod uldivmod ldivmod)
      target_link_options(${name} INTERFACE -Wl,--undefined=__aeabi_${division})
    endforeach ()
    target_link_libraries(${name} PUBLIC gcc)
  elseif (DELUGE_HOST_M32)
    target_link_options(${name} INTERFACE
      LINKER:--wrap=__udivdi3,--wrap=__divdi3,--wrap=__umoddi3,--wrap=__moddi3,--wrap=__udivmoddi4,--wrap=__divmoddi4)
  endif ()
  set_target_properties(${name} PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
endfunction()

# The firmware's own allocator on the Deluge's memory map (host_memory.cpp): its linker symbols, which bound the
# regions, at fixed addresses. They are absolute, so the executable is linked at a fixed address too (-no-pie): a
# position-independent one would move them with itself.
set(host_memory_LINK_OPTIONS -no-pie)
foreach (symbol IN ITEMS __sdram_bss_start=0x0C11AF80 __sdram_bss_end=0x0C145AE4 __frunk_bss_end=0x10005250
                         __frunk_slack_end=0x10020000 __heap_start=0x1016CAF4 __heap_end=0x1016CAF4
                         program_stack_start=0x102F8000 program_stack_end=0x10300000)
  list(APPEND host_memory_LINK_OPTIONS -Wl,--defsym=${symbol})
endforeach ()

# The profiles' own stand-ins and adapters. What two profiles share is one list; a profile that differs is that list with
# its own files in place of the ones it leaves out.
# The Codec ring, the sound card that takes periods from it (ALSA), and the master recorder on its player.
set(sound_card_SOURCES codec_ring.cpp ring_memory.cpp host_audio_alsa.cpp null_card.cpp master_record.cpp free_room.cpp)
# With no start-up and no scheduler: each a stand-in, no card, no USB, and the display the tests' own.
set(no_start_up_SOURCES
  host_system_clock.cpp
  unbuilt_scheduler.cpp
  unbuilt_startup.cpp
  unbuilt_card.cpp
  unbuilt_hardware.cpp
  unbuilt_encoders.cpp
  unbuilt_usb_host.cpp
  test_display.cpp)
# With the firmware's start-up and scheduler (the headless host layer): all but the codec, which each profile picks.
# card_reader.cpp reads the headless card's sample clusters on a thread of its own (card_reader.h, host_card.cpp).
set(headless_host_SOURCES
  host_memory.cpp
  host_engine_io.cpp
  track_outputs.cpp
  song_clock.cpp
  host_main.cpp
  host_realtime.cpp
  memory_lock.cpp
  engine_status.cpp
  engine_late_engine.cpp
  host_stop.cpp
  host_clock_real.cpp
  host_clock.cpp
  host_hardware.cpp
  host_flash.cpp
  host_card.cpp
  own_transfers.cpp
  note_repeat_engine.cpp
  no_card_timer.cpp
  pic_pads.cpp
  scroll_command_engine.cpp
  quantize_command_engine.cpp
  browse_command_engine.cpp
  clip_command_engine.cpp
  drum_command_engine.cpp
  song_compressor_engine.cpp
  haze_command_engine.cpp
  touch_strip_engine.cpp
  mix_command_engine.cpp
  master_command_engine.cpp
  hosted_command_engine.cpp
  command_path_engine.cpp
  turns_in_order.cpp
  song_changes.cpp
  load_question.cpp
  song_loads.cpp
  popup_display.cpp
  freeze_wait.cpp
  host_usb_midi.cpp
  share_sync_engine.cpp
  export_command_engine.cpp
  export_job.cpp
  card_reader.cpp)

# instrument: the firmware runs straight from the tests' calls. No audio engine, no scheduler, no start-up, no card:
# each is a stand-in, the clock stands still, the display is the tests' own, and the allocator is the parameter tests'
# (../parameters/mocks/memory.cpp), which can fail a chosen allocation.
deluge_host_profile(HostInstrumentProfile
  unbuilt_memory.cpp ../parameters/mocks/memory.cpp host_clock_stepped.cpp unbuilt_audio.cpp unbuilt_engine_io.cpp
  ${no_start_up_SOURCES})
# engine: the firmware's audio engine, playing the Codec ring through ALSA, on the host's clock, with the firmware's
# own allocator; otherwise as the instrument profile.
deluge_host_profile(HostEngineProfile
  host_memory.cpp ${sound_card_SOURCES} host_engine_io.cpp track_outputs.cpp host_clock_real.cpp ${no_start_up_SOURCES}
  FIRMWARE FirmwareAudioEngine FirmwareMemory LIBS asound ${CMAKE_DL_LIBS})
target_link_options(HostEngineProfile INTERFACE ${host_memory_LINK_OPTIONS})
# deluge_headless_profile(<name> <host sources>... [LIBS <libraries>...]): a host profile on the firmware's start-up,
# task scheduler, audio engine and allocator.
function(deluge_headless_profile name)
  cmake_parse_arguments(PARSE_ARGV 1 profile "" "" "LIBS")
  deluge_host_profile(${name} ${profile_UNPARSED_ARGUMENTS}
    FIRMWARE FirmwareAudioEngine FirmwareMainLoop FirmwareMemory LIBS ${profile_LIBS} ${CMAKE_DL_LIBS})
  # The firmware's freeze (FREEZE_WITH_ERROR) goes to the host's own (popup_display.cpp), whichever display is on.
  # And a song's deletion is noted by the Command path (command_path_engine.cpp): the first call of Song::~Song().
  # And as a loaded song's view opens, what was played meanwhile is forgotten (song_loads.cpp).
  # And a clip that leaves the song's isn't copied by Duplicate any more (clip_command_engine.cpp), and the MIDI command
  # for the next song does nothing over the question before a new song (load_question.cpp). And a look at the song's
  # unsaved work takes what a save would write, and the drums' places in it (song_changes.cpp).
  target_link_options(${name} INTERFACE ${host_memory_LINK_OPTIONS} "LINKER:--wrap=freezeWithError"
    "LINKER:--wrap=_ZN6deluge3gui13NoteClipboard13songDestroyedEPK4Song"
    "LINKER:--wrap=_Z18setUIForLoadedSongP4Song"
    "LINKER:--wrap=_ZN10MidiFollow10removeClipEP4ClipP10ModelStack"
    "LINKER:--wrap=_ZN6deluge3gui10LoadSongUI28queueLoadNextSongIfAvailableEa"
    "LINKER:--wrap=_Z13GetSerializerv" "LINKER:--wrap=_ZN3Kit12getDrumIndexEP4Drum"
    # And MIDI Start and Continue, and the commands learned to a note, do nothing while an export has the song stopped
    # (export_command_engine.cpp).
    "LINKER:--wrap=_ZN15PlaybackHandler24offerNoteToLearnedThingsER9MIDICablebii"
    "LINKER:--wrap=_ZN15PlaybackHandler20startMessageReceivedEv"
    "LINKER:--wrap=_ZN15PlaybackHandler23continueMessageReceivedEv")
endfunction()
# headless: the firmware's start-up, task scheduler and audio engine, with the hardware answering as it does with
# nothing connected, the card a disk image, the display the firmware's own and the firmware's own allocator.
deluge_headless_profile(HostHeadlessProfile ${sound_card_SOURCES} ${headless_host_SOURCES} LIBS asound ShareSync)
# bench: the headless profile with the null card (null_card.h) on the Codec ring in place of the sound card: the engine
# renders in real time with no sound card (the voice benchmark, ../bench).
deluge_headless_profile(HostBenchProfile codec_ring.cpp ring_memory.cpp null_card.cpp master_record.cpp free_room.cpp ${headless_host_SOURCES} LIBS asound ShareSync)
foreach (profile IN ITEMS HostHeadlessProfile HostBenchProfile)
  # The share sync (share_sync_engine.h) notes the firmware's saves on their way to FatFs: its f_open, f_close and
  # f_rename are wrapped at link time, for every executable on this profile.
  target_link_options(${profile} INTERFACE "LINKER:--wrap=f_open,--wrap=f_close,--wrap=f_rename,--wrap=f_mount")
endforeach ()
# bounce: the headless profile with the offline codec (host_audio_offline.cpp, in the Codec ring's memory: ring_memory.cpp) in place of the sound card and of the OS
# timer (host_clock.cpp): the engine renders as fast as it can, and the scheduler's clock follows the samples rendered
# while a bounce takes them (../bounce, Dex liw2iywv). No sound card, and no share sync.
set(bounce_host_SOURCES ${headless_host_SOURCES})
list(REMOVE_ITEM bounce_host_SOURCES host_clock.cpp share_sync_engine.cpp song_clock.cpp track_outputs.cpp) # the last two: no sound card
deluge_headless_profile(HostBounceProfile host_audio_offline.cpp ring_memory.cpp ${bounce_host_SOURCES})
# In track_outputs.cpp's place, ../bounce/track_tap.cpp: a song's tracks for the files of an export. HAZE's return is taken from around the
# engine's call of it, a kit's drums from around a drum's render and the kit's volume.
target_link_options(HostBounceProfile INTERFACE "LINKER:--wrap=_ZN6hosted4haze7returnsERNS0_4PartEPijRKNS0_6MomentE"
  "LINKER:--wrap=_ZN5Sound6renderEP29ModelStackWithThreeMainThingsSt4spanI12StereoSampleLj4294967295EEPiiibiP14SampleRecorder"
  "LINKER:--wrap=_ZN20ModControllableAudio26processReverbSendAndVolumeESt4spanI12StereoSampleLj4294967295EEPiiiiib"
  "LINKER:--wrap=_ZN6hosted10unplayable4noteEPKcNS0_3WhyE") # and of the samples it couldn't load (../bounce/bounce.cpp)
