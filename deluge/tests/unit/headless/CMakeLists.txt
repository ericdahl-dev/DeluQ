# The firmware run headless (the headless host profile, see ../firmware): start-up, scheduler, card and songs. Built
# when DELUGE_HOST_MAIN_LOOP turns it on.
if (DELUGE_HOST_MAIN_LOOP)
  # With the surface adapter (../surface: surface::Link and the Push 2 surface core), whose encoder turns the tests
  # also send to the firmware's encoders' pins.
  # patch_level_tests.cpp: the engine patch series is in the tree that is built (ADR 0006).
  # build_flags_tests.cpp: the engine is built with the firmware's -fsigned-char and (on ARM) -ffast-math.
  # param_edit_seam_tests.cpp: the parameter-edit seam (engine patch 0002).
  # more_sections_tests.cpp: 64 sections, saved past 23 as deluqSection (engine patch 0003).
  # next_section_tests.cpp: the grid layout's next section stays inside the sections array (engine patch 0004).
  # idle_tests.cpp: the main loop sleeps when nothing is due (engine patch 0006).
  # realtime_tests.cpp: the main loop's thread is real-time, with a guard against spinning (ADR 0009).
  # popup_text_tests.cpp, popup_display_tests.cpp: the firmware's popups as text in the snapshot (popup_text.h).
  # deluq_instance.cpp: the DeluQ instance (boot, song, sound card, surface, run, stop), which deluq below runs and
  # HeadlessPlayback tests; deluq_instance_tests.cpp: it, the sound card keeper and the status line.
  # surface_runner_replug_tests.cpp: the Push 2 plugged in late, or unplugged and plugged back (ThreadTests runs it too).
  # freeze_tests.cpp: a firmware freeze shows its error, waits for the select encoder and resumes (freeze_wait.h).
  # Listed before engine_status_tests.cpp, so it runs after it (CppUTest runs the last listed first): once the main loop
  # has run a while, a song loaded outside a task is billed to the task in the scheduler's first slot, there the status
  # task, which is then held off past what ASongLoadsWithTheTaskInstalled waits.
  # resizeable_array_tests.cpp: the firmware's ResizeableArray on the host's allocator, which never shortens a block.
  # scroll_command_tests.cpp: Page Left/Right and Left/Right scroll the views in the firmware (scroll_command.h).
  # scroll_command_threads_tests.cpp: a scroll taken in order with the PIC bytes around it, on two threads (ThreadTests
  # runs it too).
  # touch_strip_tests.cpp: the Push 2's touch strip bends in Note view and scrolls rows elsewhere (touch_strip_command.h).
  # mix_command_tests.cpp: the Mix page's encoders turn the tracks' volumes in the firmware (mix_command.h).
  # master_record_player_tests.cpp: the master recorder on the codec's player, with a card of the test's own.
  # player_late_tests.cpp: the codec's player counting the periods it plays before the engine rendered them.
  # engine_late_engine_tests.cpp: the engine-late counters collected from the engine's own state.
  # cull_counts_tests.cpp: the engine's culls counted by path (engine patch 0009).
  # usb_midi_link.cpp: USB MIDI out's rings connected to the engine's USB host port (deluq too);
  # usb_midi_out_engine_tests.cpp: a MIDI track's notes and the clock reaching fake USB MIDI ports, hot-plug.
  # sample_memory_tests.cpp: samples, delay and reverb on the firmware's own allocator, and its stealing (host_memory.cpp).
  # settings_menu_tests.cpp: the settings menu used from the front panel, its settings kept over a restart (host_flash.h).
  # share_sync_engine_tests.cpp: the share sync in the engine: saves exported, the start-up sync, the Push 2's ask.
  # usb_midi_in_engine_tests.cpp: a keyboard on a fake USB MIDI port played, recorded, learned and clocked from.
  add_executable(HeadlessTests deluq_instance.cpp deluq_instance_tests.cpp share_sync_engine_tests.cpp surface_runner_replug_tests.cpp headless_tests.cpp pic_link_tests.cpp pic_link_threads_tests.cpp surface_link_tests.cpp patch_level_tests.cpp
                 param_edit_seam_tests.cpp more_sections_tests.cpp next_section_tests.cpp
                 surface_runner_midi_tests.cpp surface_runner_display_tests.cpp clean_stop_tests.cpp freeze_tests.cpp idle_tests.cpp realtime_tests.cpp
                 output_meters_song_tests.cpp engine_status_tests.cpp note_repeat_tests.cpp popup_text_tests.cpp popup_display_tests.cpp
                 resizeable_array_tests.cpp scroll_command_tests.cpp scroll_command_threads_tests.cpp touch_strip_tests.cpp mix_command_tests.cpp
                 usb_midi_link.cpp usb_midi_out_engine_tests.cpp usb_midi_in_engine_tests.cpp master_record_player_tests.cpp
                 sample_memory_tests.cpp player_late_tests.cpp engine_late_engine_tests.cpp cull_counts_tests.cpp build_flags_tests.cpp
                 settings_menu_tests.cpp)
  # Push2Surface: the surface adapter on its own thread, driving the Push 2 display (HEADLESS_PUSH2_DISPLAY=1).
  target_link_libraries(HeadlessTests PRIVATE HostHeadlessProfile SurfaceLink Push2Surface)
  # Simulated time (../firmware/simulated_time.h), for idle_tests.cpp.
  target_sources(HeadlessTests PRIVATE ../firmware/simulated_time.cpp)
  # The card reader's tests (../firmware/card_reader.h; ThreadTests runs them too).
  target_sources(HeadlessTests PRIVATE ../firmware/card_reader_tests.cpp)
  # The settings' flash and its file (../firmware/host_flash.h; ThreadTests runs them too).
  target_sources(HeadlessTests PRIVATE ../firmware/host_flash_tests.cpp)
  # sample_streaming_tests.cpp: a long sample played to its end, its clusters streamed from the card.
  target_sources(HeadlessTests PRIVATE sample_streaming_tests.cpp)
  # sampled_synth_tests.cpp, audio_clip_tests.cpp: songs whose synths play samples from the card, and songs of audio
  # clips, rendered offline (sampled_song.h).
  target_sources(HeadlessTests PRIVATE sampled_synth_tests.cpp audio_clip_tests.cpp)
  # song_render_tests.cpp: the card's song rendered offline, the same to the bit every time (HEADLESS_RENDER_WAV), for
  # scripts/song-render-check.sh.
  target_sources(HeadlessTests PRIVATE song_render_tests.cpp)
  # wavetable_dx7_tests.cpp: a wavetable and a DX7 synth loaded from the card and played, and sample pitch detection;
  # dsp_known_answers_tests.cpp: the FFTs and the FM kernel they run on, against known answers.
  # usb_input_tests.cpp: an audio track set to a USB input, with no computer connected.
  target_sources(HeadlessTests PRIVATE wavetable_dx7_tests.cpp dsp_known_answers_tests.cpp usb_input_tests.cpp)
  # master_bus_tests.cpp: the master's glue compressor and limiter, and the stereo width; physical_exciter_tests.cpp: the
  # physical synth mode's noise, pitched and pulsed exciters. Both play presets loaded from the card
  # (preset_from_the_card.h), as wavetable_dx7_tests.cpp does.
  target_sources(HeadlessTests PRIVATE master_bus_tests.cpp physical_exciter_tests.cpp)
  # output_meters_song_tests.cpp: the instrument tests' synth, kit and audio output (instruments.h).
  target_include_directories(HeadlessTests PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../instruments)
  target_link_options(HeadlessTests PRIVATE -Wl,--gc-sections)
  set_target_properties(HeadlessTests PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
  # deluq: the engine as a program of its own, which the engine service on the UNO Q runs (deluq-engine.service): one
  # DeluQ instance until SIGTERM (deluq_main.cpp). The same host profile and surface as HeadlessTests, and no tests. It
  # still links CppUTest's library, which the profile's allocator stand-in (../parameters/mocks/memory.cpp) calls on a
  # bad free; its runner never runs here.
  add_executable(deluq deluq_main.cpp deluq_instance.cpp usb_midi_link.cpp)
  target_link_libraries(deluq PRIVATE HostHeadlessProfile SurfaceLink Push2Surface)
  target_link_options(deluq PRIVATE -Wl,--gc-sections)
  set_target_properties(deluq PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
endif ()
