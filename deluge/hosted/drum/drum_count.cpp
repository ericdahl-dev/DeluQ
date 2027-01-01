/* SPDX-License-Identifier: GPL-3.0-or-later */
// What a second of a preset's sound costs: drum_count <preset 0..17> <seconds> [slope] [EQ gain] [width] hits it, and
// again each time it has rung out, so the voice sounds all the time. Run under an instruction counter (PIN.md); 0 seconds is the program's
// own cost, to take off.
#include "drum_hosted.h"
#include <cstdlib>
#include <vector>
int main(int argc, char** argv) {
	const int preset = argc > 1 ? std::atoi(argv[1]) : 0;
	const int seconds = argc > 2 ? std::atoi(argv[2]) : 0;
	hosted::Drum e;
	e.loadPreset(preset);
	e.setParam(hosted::Drum::kNoiseSlope, argc > 3 ? std::atoi(argv[3]) : 0);
	e.setParam(hosted::Drum::kEqGain, argc > 4 ? std::atoi(argv[4]) : 64);
	e.setParam(hosted::Drum::kNoiseWidth, argc > 5 ? std::atoi(argv[5]) : 0);
	std::vector<int32_t> buf(2 * 128);
	long sum = 0;
	for (int i = 0; i < seconds * 44100 / 128; i++) {
		if (!e.sounding()) {
			e.noteOn(60, 127);
		}
		for (auto& v : buf) {
			v = 0;
		}
		e.renderAdd(buf.data(), 128);
		sum += buf[0];
	}
	return static_cast<int>(sum & 1);
}
