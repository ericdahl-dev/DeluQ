# The firmware run headless (the headless host profile, see ../firmware): start-up, scheduler, card and songs. Built
# when DELUGE_HOST_MAIN_LOOP turns it on.
if (DELUGE_HOST_MAIN_LOOP)
  # The DeluQ instance (boot, song, sound card, surface, run, stop), the pad latency measurement, and USB MIDI's rings
  # connected to the engine's USB host port: what deluq, below, runs and HeadlessTests tests.
  set(deluq_SOURCES deluq_instance.cpp usb_midi_link.cpp pad_latency_run.cpp ../firmware/pad_latency.cpp)

  # HeadlessTests: every *_tests.cpp in this folder, each of which says at its top what it tests. A new one needs no line
  # here: it is found, and runs after the others.
  file(GLOB found_TESTS CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/*_tests.cpp)
  # The order the others run in: CppUTest runs the last listed first. They share one running firmware, and each starts from
  # the same state of it (known_start.h), so they pass shuffled too (-s<seed>), and backwards (-b). The order stays fixed so
  # that two runs are alike. The three in ../firmware are the host layer's own (ThreadTests runs them too).
  set(ordered_TESTS
    deluq_instance_tests.cpp
    share_sync_engine_tests.cpp
    surface_runner_replug_tests.cpp
    headless_tests.cpp
    pic_link_tests.cpp
    pic_link_threads_tests.cpp
    surface_link_tests.cpp
    patch_level_tests.cpp
    param_edit_seam_tests.cpp
    more_sections_tests.cpp
    next_section_tests.cpp
    surface_runner_midi_tests.cpp
    surface_runner_display_tests.cpp
    clean_stop_tests.cpp
    freeze_tests.cpp
    idle_tests.cpp
    realtime_tests.cpp
    memory_lock_tests.cpp
    output_meters_song_tests.cpp
    engine_status_tests.cpp
    note_repeat_tests.cpp
    popup_text_tests.cpp
    popup_display_tests.cpp
    resizeable_array_tests.cpp
    scroll_command_tests.cpp
    scroll_command_threads_tests.cpp
    touch_strip_tests.cpp
    mix_command_tests.cpp
    usb_midi_out_engine_tests.cpp
    usb_midi_in_engine_tests.cpp
    master_record_player_tests.cpp
    sample_memory_tests.cpp
    player_late_tests.cpp
    engine_late_engine_tests.cpp
    cull_counts_tests.cpp
    build_flags_tests.cpp
    settings_menu_tests.cpp
    ../firmware/card_reader_tests.cpp
    ../firmware/own_transfers_tests.cpp
    ../firmware/codec_ring_tests.cpp
    ../firmware/host_flash_tests.cpp
    sample_streaming_tests.cpp
    song_render_tests.cpp
    wavetable_dx7_tests.cpp
    dsp_known_answers_tests.cpp
    usb_input_tests.cpp
    dx7_bank_tests.cpp
    fm18p_presets_tests.cpp
    fm18p_sound_tests.cpp
    hosted_cull_tests.cpp
    master_bus_tests.cpp
    physical_exciter_tests.cpp)
  list(TRANSFORM ordered_TESTS PREPEND ${CMAKE_CURRENT_LIST_DIR}/)
  list(REMOVE_ITEM found_TESTS ${ordered_TESTS})
  # simulated_time.cpp: simulated time (../firmware/simulated_time.h), for idle_tests.cpp.
  add_executable(HeadlessTests ${deluq_SOURCES} ../firmware/simulated_time.cpp known_start.cpp filled_memory.cpp ${found_TESTS} ${ordered_TESTS})
  # Push2Surface: the surface adapter on its own thread, driving the Push 2 display (HEADLESS_PUSH2_DISPLAY=1).
  target_link_libraries(HeadlessTests PRIVATE HostHeadlessProfile Surface Push2Surface)
  # output_meters_song_tests.cpp: the instrument tests' synth, kit and audio output (instruments.h).
  target_include_directories(HeadlessTests PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../instruments)
  # pad_latency_tests.cpp: the measurement's own song.
  target_compile_definitions(HeadlessTests PRIVATE PAD_LATENCY_SONG="${CMAKE_CURRENT_LIST_DIR}/pad_latency/SONGS/PADTEST.XML")
  # known_start.cpp: a voice start that the machine held up isn't what one costs.
  # filled_memory.cpp: the blocks the firmware is given, filled with a byte of the test's choice, or refused.
  target_link_options(HeadlessTests PRIVATE -Wl,--gc-sections "LINKER:--wrap=_ZN11AudioEngine12voiceStartedEj"
    "LINKER:--wrap=_ZN12MemoryRegion5allocEjbPv" "LINKER:--wrap=_ZN12MemoryRegion7deallocEPv"
    "LINKER:--wrap=_ZN22GeneralMemoryAllocator5allocEjbbPv")
  set_target_properties(HeadlessTests PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
  # export_command_tests.cpp: one export with the exporter itself (../bounce), which is built first.
  add_dependencies(HeadlessTests deluq-bounce)
  target_compile_definitions(HeadlessTests PRIVATE DELUQ_BOUNCE="$<TARGET_FILE:deluq-bounce>")
  # deluq: the engine as a program of its own, which the engine service on the UNO Q runs (deluq-engine.service): one
  # DeluQ instance until SIGTERM (deluq_main.cpp). The same host profile and surface as HeadlessTests, and no tests. It
  # still links CppUTest's library, which the profile's allocator stand-in (../parameters/mocks/memory.cpp) calls on a
  # bad free; its runner never runs here.
  add_executable(deluq deluq_main.cpp ${deluq_SOURCES})
  target_link_libraries(deluq PRIVATE HostHeadlessProfile Surface Push2Surface DeluqVersion)
  target_link_options(deluq PRIVATE -Wl,--gc-sections)
  set_target_properties(deluq PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
  # Its divisions are its own: one from the shared libgcc would end the engine when it is by zero (host_divide.cpp).
  if (DELUGE_HOST_IS_A9)
    add_custom_command(TARGET deluq POST_BUILD VERBATIM
      COMMAND sh -c "if \"$1\" -D \"$2\" | grep '__aeabi_[a-z]*div'; then echo 'deluq divides with the shared libgcc'; exit 1; fi"
              sh ${CMAKE_NM} $<TARGET_FILE:deluq>)
  endif ()
endif ()
