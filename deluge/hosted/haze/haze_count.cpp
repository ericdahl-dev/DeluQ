/* SPDX-License-Identifier: GPL-3.0-or-later */
// What HAZE costs. haze_count <granular|delay> <DENSITY or BLUR> <blocks> [frozen]: a second of sound sent first, then so many
// blocks of 32 frames, each between two calls of haze_mark(). count.sh counts the instructions from one to the next.
#include "haze/haze_texture.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

extern "C" __attribute__((noinline)) void haze_mark() {
	__asm__ volatile("");
}

int main(int argc, char** argv) {
	using namespace hosted::haze;
	bool const delay = argc > 1 && std::strcmp(argv[1], "delay") == 0;
	Settings settings;
	settings.mode = delay ? Mode::delay : Mode::granular;
	settings.set(settings.mode, Control::density, argc > 2 ? std::atoi(argv[2]) : 50);
	int const blocks = argc > 3 ? std::atoi(argv[3]) : 100;
	auto const texture = std::make_unique<Texture>();
	hazelib::FloatFrame io[32];
	uint32_t random = 1;
	for (int i = -1378; i < blocks; i++) {
		for (auto& f : io) {
			random = random * 1664525u + 1013904223u;
			f.l = static_cast<float>(static_cast<int32_t>(random)) / 8.0e9f;
			f.r = 0.5f * f.l;
		}
		if (i == 0 && argc > 4) {
			texture->freeze(true);
		}
		if (i >= 0) {
			haze_mark();
		}
		texture->set(soundOf(settings, 5250, 0));
		texture->render(io, io, 32);
	}
	haze_mark();
	std::printf("%d grains\n", int(texture->grains()));
	return 0;
}
