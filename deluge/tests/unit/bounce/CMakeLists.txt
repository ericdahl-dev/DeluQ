# The offline bounce (Dex liw2iywv): a song rendered to a WAV faster than real time, by an engine of its own, on the
# bounce host profile (../firmware: the headless profile with the offline codec). Built with the headless profile,
# when DELUGE_HOST_MAIN_LOOP turns it on.
#   deluq-bounce  the program scripts/bounce.sh runs (bounce_main.cpp).
#   BounceTests   bounce.h through its interface: songs on a read-only card in, WAV files out.
if (DELUGE_HOST_MAIN_LOOP)
  add_library(BounceCore OBJECT bounce.cpp clip_loops.cpp clip_rounds.cpp export_folder.cpp export_progress.cpp live_set.cpp
    live_set_xml.cpp plugin_sound.cpp track_files.cpp track_notes.cpp track_tap.cpp track_wav.cpp ../firmware/master_record.cpp ../firmware/free_room.cpp)
  target_link_libraries(BounceCore PUBLIC HostCommon)
  set_target_properties(BounceCore PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)

  add_executable(deluq-bounce bounce_main.cpp $<TARGET_OBJECTS:BounceCore>)
  target_link_libraries(deluq-bounce PRIVATE HostBounceProfile)
  target_link_options(deluq-bounce PRIVATE -Wl,--gc-sections)
  set_target_properties(deluq-bounce PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)

  # Every *_tests.cpp in this folder.
  file(GLOB bounce_TESTS CONFIGURE_DEPENDS ${CMAKE_CURRENT_LIST_DIR}/*_tests.cpp)
  # The export job (../firmware/export_job.h) too, which runs the program itself: export_job_real_tests.cpp.
  add_executable(BounceTests ${bounce_TESTS} $<TARGET_OBJECTS:BounceCore>) # the profile has export_job.cpp
  add_dependencies(BounceTests deluq-bounce)
  target_compile_definitions(BounceTests PRIVATE BOUNCE_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    DELUQ_BOUNCE="$<TARGET_FILE:deluq-bounce>")
  target_link_libraries(BounceTests PRIVATE HostBounceProfile)
  # The mix that the tracks' files have to add up to, as the engine has it when the song's effects begin, and once the reverb is in it
  # (track_files_tests.cpp). And the reads of a file that becomes stereo, which can be short.
  target_link_options(BounceTests PRIVATE -Wl,--gc-sections "LINKER:--wrap=pread64"
    "LINKER:--wrap=_ZN16GlobalEffectable28processFXForGlobalEffectableESt4spanI12StereoSampleLj4294967295EEPiP12ParamManagerRKN5Delay5StateEbi"
    "LINKER:--wrap=_ZN20ModControllableAudio24processSRRAndBitcrushingESt4spanI12StereoSampleLj4294967295EEPiP12ParamManagerf")
  set_target_properties(BounceTests PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
endif ()
