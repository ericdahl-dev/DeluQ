// The Push 2's MIDI port over ALSA rawmidi (../unit/surface/push2_rawmidi.cpp) isn't built here: the image has no
// 64-bit ALSA, and every test gives the runner a port of its own (Runner::Options::openPush2Midi).
#include "push2_rawmidi.h"

namespace surface {

std::unique_ptr<MidiPort> openPush2UserPort(bool /*quiet*/) {
	return nullptr;
}

} // namespace surface
