/* SPDX-License-Identifier: GPL-3.0-or-later */
// What M24 costs. m24_count <preset 0..31> <notes 1..8> <seconds>: that preset with so many keys struck every half second.
// Run under an instruction counter (PIN.md); 0 seconds is the program's own cost, to take off.
#include "m24_hosted.h"
#include <cstdlib>
#include <vector>
int main(int argc, char** argv) {
	const int preset = argc > 1 ? std::atoi(argv[1]) : 0;
	const int notes = argc > 2 ? std::atoi(argv[2]) : 1;
	const int seconds = argc > 3 ? std::atoi(argv[3]) : 0;
	static hosted::M24 e;
	e.loadPreset(preset);
	e.setSetting(0, 4, notes - 1);
	std::vector<int32_t> buf(2 * 128);
	long sum = 0;
	for (int i = 0; i < seconds * 44100 / 128; i++) {
		if (i % 172 == 0) {
			for (int k = 0; k < notes; k++) {
				e.noteOff(48 + 4 * k);
				e.noteOn(48 + 4 * k, 100);
			}
		}
		for (auto& v : buf) {
			v = 0;
		}
		e.renderAdd(buf.data(), 128);
		sum += buf[0];
	}
	return static_cast<int>(sum & 1);
}
