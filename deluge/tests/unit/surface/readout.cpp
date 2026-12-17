#include "readout.h"
#include <algorithm>
#include <cctype>
#include <cmath>

namespace readout {

double decibels(int32_t magnitude, double fullScale) {
	return magnitude <= 0 ? kSilent : 20 * std::log10(magnitude / fullScale);
}

std::string fitName(std::string_view name, size_t characters) {
	std::string out;
	if (name.size() <= characters) {
		out = name;
	}
	else {
		size_t digits = 0;
		while (digits < name.size() && std::isdigit(static_cast<unsigned char>(name[name.size() - 1 - digits]))) {
			digits++;
		}
		if (digits >= characters) {
			digits = 0;
		}
		out = std::string(name.substr(0, characters - digits)) + std::string(name.substr(name.size() - digits));
	}
	while (!out.empty() && out.back() == ' ') {
		out.pop_back();
	}
	return out;
}

Ballistics::Shown const& Ballistics::update(double db, double now, bool covered) {
	double const dt = started_ ? std::max(0.0, now - at_) : 0;
	started_ = true;
	at_ = now;
	Shown& s = shown_;
	s.level = std::max(db, s.level - kFallDbPerSecond * dt);
	if (db >= s.peak) {
		s.peak = db;
		heldAt_ = now;
	}
	else if (now - heldAt_ > kHoldSeconds) {
		s.peak = std::max(db, s.peak - kFallDbPerSecond * std::min(dt, now - heldAt_ - kHoldSeconds));
	}
	s.level = std::max(s.level, kSilent);
	s.peak = std::max(s.peak, kSilent);
	std::optional<int> const number = s.peak <= kSilent ? std::nullopt : std::optional<int>(int(std::nearbyint(s.peak)));
	bool const rises = number && (!s.number || *number > *s.number);
	bool const falls = !rises && number != s.number && now - numberAt_ >= kNumberSeconds;
	if (rises || falls) {
		s.number = number;
		numberAt_ = now;
	}
	if (!covered && overLeft_ > 0) {
		overLeft_ -= dt;
	}
	if (db > 0) {
		over_ = overLeft_ > 0 ? std::max(over_, db) : db;
		overLeft_ = kOverSeconds;
	}
	s.over = overLeft_ > 0 ? std::optional<int>(std::max(0, int(std::nearbyint(over_)))) : std::nullopt;
	return s;
}

Alert LoadAlert::update(int percent) {
	if (percent >= 90 || (alert_ == Alert::alarm && percent >= 85)) {
		alert_ = Alert::alarm;
	}
	else if (percent >= 70 || (alert_ != Alert::quiet && percent >= 65)) {
		alert_ = Alert::warning;
	}
	else {
		alert_ = Alert::quiet;
	}
	return alert_;
}

Alert UnderrunWatch::update(uint64_t underruns, double now) {
	if (count_ && underruns > *count_) {
		rose_ = now;
	}
	else if (count_ && underruns < *count_) {
		rose_.reset();
	}
	count_ = underruns;
	if (rose_ && now - *rose_ < alarmSeconds_) {
		return Alert::alarm;
	}
	if (rose_ && now - *rose_ < pastSeconds_) {
		return Alert::past;
	}
	return Alert::quiet;
}

bool ClipWatch::update(int32_t peak, double now) {
	if (peak >= kClippedPeak) {
		at_ = now;
	}
	return at_ && now - *at_ < holdSeconds_;
}

} // namespace readout
