// What the render spike needs beyond the instrument tests: Song::renderAudio reads the audio engine's recorders
// (audio_engine.cpp is not built), and the firmware's printf writes through putchar_.
#include "processing/engines/audio_engine.h"
#include <cstdio>

#if !defined(DELUGE_HOST_AUDIO_ENGINE) // else the real audio_engine.cpp defines it
namespace AudioEngine {
SampleRecorder* firstRecorder = nullptr;
}
#endif

extern "C" void putchar_(char c) {
	std::putchar(c);
}
