// An audio track set to a USB input, with no computer connected over USB, as on DeluQ: what it monitors is silence
// (../firmware/host_engine_io.cpp, unbuilt_drivers.cpp's resolveInput()).
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "instruments.h"
#include "processing/audio_output.h"
#include "processing/engines/audio_engine.h"
#include <algorithm>
#include <array>

namespace AudioEngine {
extern StereoSample* renderingBufferOutputPos;
extern StereoSample* renderingBufferOutputEnd;
} // namespace AudioEngine

TEST_GROUP(UsbInput){};

TEST(UsbInput, AnAudioTrackMonitoringOneIsSilent) {
	bootOnce();
	Song* const booted = currentSong;
	AudioEngine::audioRoutineLocked = true;
	bool const warmedUp = AudioEngine::inputMonitoringWarmedUp;
	AudioEngine::inputMonitoringWarmedUp = true; // Half a second after power-on: until then no input is monitored
	{
		Instruments world;
		world.audio->mode = AudioOutputMode::looper;
		for (auto const input : {AudioInputChannel::USB, AudioInputChannel::USB_2}) {
			world.audio->inputChannel = input;
			alignas(CACHE_LINE_SIZE) std::array<StereoSample, 128> mix{};
			alignas(CACHE_LINE_SIZE) std::array<int32_t, 256> reverb{};
			AudioEngine::usbInputsMonitoredByTrack = 0;
			currentSong->renderAudio(mix, reverb.data(), 0);
			CHECK_EQUAL(1, AudioEngine::usbInputsMonitoredByTrack); // it did monitor: the first input, the only one
			CHECK(std::ranges::all_of(mix, [](StereoSample const& frame) { return frame.l == 0 && frame.r == 0; }));
		}
	}
	currentSong = booted;
	AudioEngine::usbInputsMonitoredByTrack = 0;
	AudioEngine::inputMonitoringWarmedUp = warmedUp;
	AudioEngine::renderingBufferOutputPos = AudioEngine::renderingBufferOutputEnd;
	AudioEngine::audioRoutineLocked = false;
}
