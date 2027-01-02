# The firmware's instruments: synths, kits with their drums, audio outputs, their clips, the song, and the MIDI input
# which reaches them, built on the firmware above its hardware (../firmware), on the instrument host profile. The
# classes are the firmware's, so what's tested includes how each passes MIDI input on.
add_executable(InstrumentTests
  RunAllTests.cpp
  arp_freeze_tests.cpp
  arp_note_off_tests.cpp
  arranger_view_tests.cpp
  automation_editor.cpp
  automation_region_tests.cpp
  automation_view_tests.cpp
  dx7_patch_limits_tests.cpp
  dx7_vibrato_tests.cpp
  decimation_tail_tests.cpp
  menu_hierarchy_tests.cpp
  compressor_tail_tests.cpp
  midi_follow_tests.cpp
  mod_fx_level_tests.cpp
  instrument_input_tests.cpp
  knob_value_tests.cpp
  note_recording_tests.cpp
  patcher_tests.cpp
  oled_popup_tests.cpp
  song_files.cpp
  song_round_trip_tests.cpp
  sidechain_ramp_tests.cpp
  sound_render_tests.cpp
  filter_lengths_tests.cpp
  float_range_tests.cpp
  specific_midi_device_tests.cpp
  voice_note_off_tests.cpp
  warper_controls_tests.cpp
  new_synth_type_tests.cpp
  warble_load_tests.cpp
  # A song saved while warbles had version 2.
  warble_version_tests.cpp
  # The host's time, on the stepped host clock this profile runs on.
  ../firmware/host_time_tests.cpp
  # The real host clock's arithmetic: counter counts to ticks without a division, and which counter it reads.
  ../firmware/host_clock_scale_tests.cpp
  # The sound card's levels as another thread reads them.
  ../firmware/host_audio_levels_tests.cpp
  # The codec's place in the TX ring as the engine sees it.
  ../firmware/ring_position_tests.cpp
  # When the sound card plays which frame.
  ../firmware/card_clock_tests.cpp
  ../firmware/card_pace_tests.cpp
  ../firmware/rate_converter_tests.cpp
  ../firmware/paced_takes_tests.cpp
  # The engine-late counters' store, as another thread reads it.
  ../firmware/engine_late_tests.cpp
  odd_meter_grid_tests.cpp
  eq_tail_tests.cpp
  # Each output's level in the song's mix (engine patch 0007).
  output_meters_tests.cpp)
target_compile_options(InstrumentTests PRIVATE -ffunction-sections -fdata-sections)
target_link_libraries(InstrumentTests PRIVATE HostInstrumentProfile)
# The values the value tests check against, recorded from the firmware (recording.h). Re-record a deliberate change by
# running the tests with DELUGE_RECORD=1. INSTRUMENT_RECORDED_DIR is where the executable looks for them: a cross build
# run on the board names the board's copy (suites-run.sh). INSTRUMENT_OLD_FILES_DIR likewise, for the files old firmware saved.
set(INSTRUMENT_RECORDED_DIR "${CMAKE_CURRENT_LIST_DIR}/recorded" CACHE PATH "Where InstrumentTests finds its recorded values")
set(INSTRUMENT_OLD_FILES_DIR "${CMAKE_CURRENT_LIST_DIR}/old_files" CACHE PATH "Where InstrumentTests finds the files old firmware saved")
target_compile_definitions(InstrumentTests PRIVATE RECORDED_DIR="${INSTRUMENT_RECORDED_DIR}"
                           OLD_FILES_DIR="${INSTRUMENT_OLD_FILES_DIR}")
target_link_options(InstrumentTests PRIVATE -Wl,--gc-sections)
set_target_properties(InstrumentTests PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
add_test(NAME InstrumentTests COMMAND InstrumentTests)
set_tests_properties(InstrumentTests PROPERTIES LABELS "instruments" TIMEOUT 60)
