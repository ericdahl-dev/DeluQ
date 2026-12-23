// A rendered sound's spectrum, for the tests that check a sound's pitch and harmonics: a Hann-windowed Fourier sum
// in doubles at any one frequency, worked out here and not by the engine's FFT, which some of those tests are about.
#pragma once
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

class Spectrum {
public:
	explicit Spectrum(std::vector<double> samples, double rate = 44100) : samples_(std::move(samples)), rate_(rate) {
		for (double const sample : samples_) {
			peak_ = std::max(peak_, std::abs(sample));
		}
	}
	/// The loudest sample.
	[[nodiscard]] double peak() const { return peak_; }
	/// The amplitude of the sine at this frequency.
	[[nodiscard]] double at(double hz) const {
		double re = 0;
		double im = 0;
		double const n = static_cast<double>(samples_.size());
		for (size_t i = 0; i < samples_.size(); i++) {
			double const window = 1 - std::cos(2 * M_PI * i / n);
			double const phase = 2 * M_PI * hz * i / rate_;
			re += window * samples_[i] * std::cos(phase);
			im += window * samples_[i] * std::sin(phase);
		}
		return 2 * std::hypot(re, im) / n;
	}
	/// How far the peak nearest this frequency (within 50 cents) is from it, in cents.
	[[nodiscard]] double centsFrom(double hz) const {
		double best = 0;
		double bestAt = -1;
		for (double span = 50, middle = 0; span > 0.2; span /= 5, middle = best) {
			bestAt = -1;
			double const from = middle;
			for (int step = -5; step <= 5; step++) {
				double const cents = from + step * span / 5;
				double const level = at(hz * std::pow(2.0, cents / 1200));
				if (level > bestAt) {
					bestAt = level;
					best = cents;
				}
			}
		}
		return best;
	}
	/// How many dB below the fundamental its nth harmonic is.
	[[nodiscard]] double below(double fundamental, int n) const {
		return 20 * std::log10(at(fundamental) / std::max(at(n * fundamental), 1e-9));
	}

private:
	std::vector<double> samples_;
	double rate_;
	double peak_ = 0;
};
