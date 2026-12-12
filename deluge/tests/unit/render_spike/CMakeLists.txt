# Spike: render one note of the firmware's own blank synth to a WAV, on the firmware built above its hardware
# (../firmware), and time the render. No audio engine, no surface: the song renders straight into a buffer.
add_executable(RenderSpike render_spike.cpp spike_host.cpp)
target_include_directories(RenderSpike PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../instruments)
target_link_libraries(RenderSpike PRIVATE FirmwareHost asound)
target_link_options(RenderSpike PRIVATE -Wl,--gc-sections)
set_target_properties(RenderSpike PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON)
