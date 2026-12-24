// The two pieces of signal processing which the wavetables and the DX7 are built on, against known answers: NE10's
// int32 real FFTs (dsp/fft/fft_config_manager.h, src/NE10) against a Fourier sum in doubles, and the DX7 operators'
// kernel (dsp/dx/fm_op_kernel.h) against sine in doubles. The same tests on every host: on ARM what runs is the
// engine's own NEON, elsewhere the engine's C (../firmware/host_dsp_c.cpp).
#include "CppUTest/TestHarness.h"
#include "boot_once.h"
#include "dsp/dx/engine.h"
#include "dsp/dx/fm_core.h"
#include "dsp/fft/fft_config_manager.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

namespace {
/// Aligned as the firmware's buffers are, to a cache line, with room to spare for what NEON writes in fours.
template <typename T>
struct Aligned {
	T* data;
	explicit Aligned(size_t n) : data(static_cast<T*>(std::aligned_alloc(64, ((n + 16) * sizeof(T) + 63) & ~63U))) {
		std::fill_n(data, n + 16, T{});
	}
	~Aligned() { std::free(data); }
	Aligned(Aligned const&) = delete;
	Aligned& operator=(Aligned const&) = delete;
	T& operator[](size_t i) { return data[i]; }
};

/// Bin k of the Fourier sum of n real samples.
std::complex<double> bin(int32_t const* in, int n, int k) {
	std::complex<double> sum = 0;
	for (int i = 0; i < n; i++) {
		// The product reduced first, so that the angle is exact for a long sum.
		sum += static_cast<double>(in[i]) * std::polar(1.0, -2 * M_PI * ((static_cast<int64_t>(k) * i) % n) / n);
	}
	return sum;
}

/// Noise as loud as a wavetable's cycle is when it's transformed (16 bits, up 4).
void fillWithNoise(int32_t* out, int n, int32_t loudest) {
	std::mt19937 random(n);
	std::uniform_int_distribution<int32_t> level(-loudest, loudest);
	std::generate_n(out, n, [&] { return level(random); });
}
} // namespace

TEST_GROUP(FftKnownAnswers) {
	void setup() override { bootOnce(); }
};

// Every size the firmware uses, 8 (a wavetable's smallest band) to 8192 (pitch detection): a wavetable's noise in, and
// every bin (a few dozen of the big ones') as the Fourier sum has it.
TEST(FftKnownAnswers, TheForwardFftIsTheFourierSum) {
	for (int magnitude = 3; magnitude <= 13; magnitude++) {
		int const n = 1 << magnitude;
		auto* const config = FFTConfigManager::getConfig(magnitude);
		CHECK(config != nullptr);
		Aligned<int32_t> in(n);
		Aligned<int32_t> scratch(n);
		Aligned<ne10_fft_cpx_int32_t> out(n / 2 + 1);
		fillWithNoise(in.data, n, 1 << 18);
		std::copy_n(in.data, n, scratch.data);
		ne10_fft_r2c_1d_int32_neon(out.data, scratch.data, config, false);
		double worst = 0;
		double loudest = 0;
		for (int k = 0; k <= n / 2; k += std::max(1, n / 128)) {
			auto const expected = bin(in.data, n, k);
			worst = std::max(worst, std::abs(expected - std::complex<double>(out[k].r, out[k].i)));
			loudest = std::max(loudest, std::abs(expected));
		}
		printf("\nr2c %d: worst error %.1f of %.0f", n, worst, loudest);
		CHECK_TEXT(worst < loudest * 1e-4, "a bin is wrong");
	}
}

// A pure tone is one bin, with its phase; the others are empty.
TEST(FftKnownAnswers, APureToneIsOneBin) {
	constexpr int kSize = 2048;
	constexpr int kBin = 37;
	Aligned<int32_t> in(kSize);
	Aligned<ne10_fft_cpx_int32_t> out(kSize / 2 + 1);
	for (int i = 0; i < kSize; i++) {
		in[i] = std::lround((1 << 19) * std::sin(2 * M_PI * kBin * i / kSize));
	}
	ne10_fft_r2c_1d_int32_neon(out.data, in.data, FFTConfigManager::getConfig(11), false);
	double const full = (1 << 19) * (kSize / 2.0); // a sine: minus i times half the length
	for (int k = 0; k <= kSize / 2; k++) {
		DOUBLES_EQUAL(0, out[k].r / full, 1e-4);
		DOUBLES_EQUAL(k == kBin ? -1 : 0, out[k].i / full, 1e-4);
	}
}

// There and back is the signal again, times the length (neither way is scaled): what WaveTable::setup() shifts out.
TEST(FftKnownAnswers, ForwardAndBackIsTheSignalTimesItsLength) {
	for (int magnitude = 3; magnitude <= 11; magnitude++) {
		int const n = 1 << magnitude;
		auto* const config = FFTConfigManager::getConfig(magnitude);
		Aligned<int32_t> in(n);
		Aligned<int32_t> scratch(n);
		Aligned<int32_t> back(n);
		Aligned<ne10_fft_cpx_int32_t> middle(n / 2 + 1);
		fillWithNoise(in.data, n, 1 << 18);
		std::copy_n(in.data, n, scratch.data);
		ne10_fft_r2c_1d_int32_neon(middle.data, scratch.data, config, false);
		ne10_fft_c2r_1d_int32_neon(back.data, middle.data, config, false);
		double worst = 0;
		for (int i = 0; i < n; i++) {
			worst = std::max(worst, std::abs(static_cast<double>(back[i]) / n - in[i]));
		}
		printf("\nround trip %d: worst error %.2f of %d", n, worst, 1 << 18);
		CHECK_TEXT(worst < (1 << 18) * 1e-4, "a sample came back wrong");
	}
}

// The bands above a wavetable's first are the same spectrum through a shorter inverse FFT: a 2048-sample cycle's first
// harmonics, taken back in 64 samples, are those harmonics' sum there.
TEST(FftKnownAnswers, AShorterInverseGivesTheLowHarmonicsAlone) {
	constexpr int kLong = 2048;
	constexpr int kShort = 64;
	auto const wave = [](double turn, int harmonics) {
		double sum = 0;
		for (int h = 1; h <= harmonics; h++) {
			sum += std::sin(2 * M_PI * h * turn + h) / h;
		}
		return sum * (1 << 17);
	};
	Aligned<int32_t> in(kLong);
	Aligned<ne10_fft_cpx_int32_t> middle(kLong / 2 + 1);
	Aligned<int32_t> out(kShort);
	for (int i = 0; i < kLong; i++) { // harmonics 1 to 20, and one far above
		in[i] = std::lround(wave(i / double{kLong}, 20) + (1 << 16) * std::sin(2 * M_PI * 300 * i / kLong));
	}
	ne10_fft_r2c_1d_int32_neon(middle.data, in.data, FFTConfigManager::getConfig(11), false);
	ne10_fft_c2r_1d_int32_neon(out.data, middle.data, FFTConfigManager::getConfig(6), false);
	for (int i = 0; i < kShort; i++) {
		DOUBLES_EQUAL(wave(i / double{kShort}, 20), static_cast<double>(out[i]) / kLong, (1 << 17) * 1e-3);
	}
}

namespace {
/// The kernel's arithmetic in doubles: phase is 24 bits a turn, gain 24 bits for 1, and it starts at the first gain.
double operatorAt(int i, int32_t input, int32_t phase, int32_t freq, int32_t gain, int32_t dgain) {
	auto const turn = static_cast<uint32_t>(phase) + static_cast<uint32_t>(freq) * i + static_cast<uint32_t>(input);
	return std::sin(2 * M_PI * (turn & 0xFFFFFF) / (1 << 24)) * (gain + static_cast<double>(dgain) * i);
}
constexpr int32_t kGain = 1 << 24;
constexpr double kClose = kGain * 3e-4; // -70 dB: the kernels' own approximations of a sine
} // namespace

TEST_GROUP(FmKernelKnownAnswers) {
	void setup() override {
		bootOnce();
		CHECK(getDxEngine() != nullptr); // makes the sine table the C uses
	}
};

// An operator, modulated or not, replacing what's in its output or added to it, is the sine it should be, by the engine's
// kernel (neon: what DX7 synths render with) and by its C. The lengths are those FmCore::render() gives it.
TEST(FmKernelKnownAnswers, AnOperatorIsASineOfItsPhaseAndInput) {
	constexpr int32_t kPhase = 0x345678;
	constexpr int32_t kFreq = 167421; // 440 Hz
	constexpr int32_t kStep = -kGain / 200;
	for (bool const neon : {true, false}) {
		double worst = 0;
		for (int const n : {12, 16, 24, 28, 64, 120, 124, 132}) {
			for (bool const add : {false, true}) {
				for (bool const modulated : {false, true}) {
					Aligned<int32_t> in(DX_MAX_N);
					Aligned<int32_t> out(DX_MAX_N);
					for (int i = 0; i < n; i++) {
						in[i] = modulated ? std::lround(9e6 * std::sin(i * 0.11)) : 0; // over half a turn each way
						out[i] = 1000 * i;
					}
					if (modulated) {
						FmOpKernel::compute(out.data, n, in.data, kPhase, kFreq, kGain, 0, kStep, add, neon);
					}
					else {
						FmOpKernel::compute_pure(out.data, n, kPhase, kFreq, kGain, 0, kStep, add, neon);
					}
					for (int i = 0; i < n; i++) {
						// The engine's C steps the gain before its first sample, the kernel after.
						double const expected = operatorAt(i, in[i], kPhase, kFreq, kGain + (neon ? 0 : kStep), kStep)
						                        + (add ? 1000 * i : 0);
						worst = std::max(worst, std::abs(out[i] - expected));
					}
				}
			}
		}
		printf("\n%s: worst error %.0f of %d", neon ? "kernel" : "C", worst, kGain);
		CHECK_TEXT(worst < kClose, neon ? "the kernel" : "the C");
	}
}
