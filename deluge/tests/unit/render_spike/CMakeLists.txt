# Spike: render one note of the firmware's own blank synth to a WAV, on the firmware built above its hardware
# (../firmware), and time the render; with RENDER_ENGINE set, play the firmware's own audio engine live through ALSA.
# Built on the engine host profile, when DELUGE_HOST_AUDIO_ENGINE turns it on.
if (DELUGE_HOST_AUDIO_ENGINE)
  add_executable(RenderSpike render_spike.cpp)
  target_include_directories(RenderSpike PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../instruments)
  target_link_libraries(RenderSpike PRIVATE HostEngineProfile)
  target_link_options(RenderSpike PRIVATE -Wl,--gc-sections)
  set_target_properties(RenderSpike PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
endif ()
