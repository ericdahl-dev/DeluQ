#include "song_loads.h"
#include "load_question.h"
#include "command_path_engine.h"
#include "hid/encoders.h"
#include "host_encoder_pins.h"
#include "serial_ports.h"

class Song;

namespace song_loads {

namespace {
void (*forgetToo)() = nullptr; // forgetTooWith()'s
} // namespace

void forgetTooWith(void (*forget)()) {
	forgetToo = forget;
}

void forgetInput() {
	namespace encoders = deluge::hid::encoders;
	serial_ports::forgetPresses();
	host_encoder_pins::forget();
	for (size_t i = 0; i < encoders::kNumFunctionEncoders; i++) {
		encoders::functionEncoderAt(i).take();
	}
	for (size_t i = 0; i < encoders::kNumModEncoders; i++) {
		encoders::modEncoderAt(i).take();
	}
	if (forgetToo != nullptr) {
		forgetToo();
	}
	command_path::songIsUp();
}

} // namespace song_loads

// setUIForLoadedSong(Song*) (deluge.cpp), by the compiler's name for it. Were it to change, the SongLoads tests would fail.
// NOLINTBEGIN(bugprone-reserved-identifier,readability-identifier-naming)
extern "C" {
void __real__Z18setUIForLoadedSongP4Song(Song* song);
void __wrap__Z18setUIForLoadedSongP4Song(Song* song);
void __wrap__Z18setUIForLoadedSongP4Song(Song* song) {
	__real__Z18setUIForLoadedSongP4Song(song);
	song_loads::forgetInput();
	load_question::songIsAsItsFile(); // What is asked about before the next load is what changes from here
}
}
// NOLINTEND(bugprone-reserved-identifier,readability-identifier-naming)
