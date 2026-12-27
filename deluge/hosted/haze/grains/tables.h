/* SPDX-License-Identifier: GPL-3.0-or-later */
// The tables of the grains, worked out while it compiles so that every machine has the same bits: the source's window
// (clouds/resources/lookup_tables.py there), here in 512 steps for its 4096, and what its one-poles are at our rate.
#pragma once
#include <array>

namespace hazelib {
namespace tables {

constexpr double kPi = 3.14159265358979323846;

constexpr double cosine(double x) { // 0 to pi
	double sum = 1;
	double term = 1;
	for (int n = 1; n < 20; n++) {
		term *= -x * x / ((2 * n - 1) * (2 * n));
		sum += term;
	}
	return sum;
}
constexpr double naturalLog(double x) { // x > 0
	double const z = (x - 1) / (x + 1);
	double sum = 0;
	double power = z;
	for (int n = 1; n < 2000; n += 2) {
		sum += power / n;
		power *= z * z;
	}
	return 2 * sum;
}
constexpr double exponential(double x) {
	double sum = 1;
	double term = 1;
	for (int n = 1; n < 60; n++) {
		term *= x / n;
		sum += term;
	}
	return sum;
}

constexpr int kWindowSteps = 512;
/// Two more than the steps: the last value is read between two.
constexpr auto kWindow = [] {
	std::array<float, kWindowSteps + 2> t{};
	for (int i = 0; i < kWindowSteps + 1; i++) {
		t[i] = static_cast<float>(0.5 - 0.5 * cosine(kPi * i / kWindowSteps));
	}
	t[kWindowSteps + 1] = t[kWindowSteps];
	return t;
}();

/// A one-pole's coefficient for each sample at 32 kHz, 0.6 + 0.37 x, as it has to be at 44.1 kHz to sound the same.
constexpr int kDampingSteps = 32;
constexpr auto kDamping = [] {
	std::array<float, kDampingSteps + 2> t{};
	for (int i = 0; i < kDampingSteps + 1; i++) {
		double const pole = 1 - (0.6 + 0.37 * i / kDampingSteps);
		t[i] = static_cast<float>(1 - exponential(naturalLog(pole) * 320 / 441));
	}
	t[kDampingSteps + 1] = t[kDampingSteps];
	return t;
}();

template <size_t n>
constexpr float between(const std::array<float, n>& table, float index) {
	int const at = static_cast<int>(index);
	return table[at] + (table[at + 1] - table[at]) * (index - static_cast<float>(at));
}
} // namespace tables

/// x: 0 to 1.
inline float Window(float x) {
	return tables::between(tables::kWindow, x * tables::kWindowSteps);
}
inline float Damping(float x) {
	return tables::between(tables::kDamping, x * tables::kDampingSteps);
}

} // namespace hazelib
