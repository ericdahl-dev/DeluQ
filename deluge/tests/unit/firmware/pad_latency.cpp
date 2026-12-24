#include "pad_latency.h"
#include "pic_protocol.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <numeric>

namespace pad_latency {
namespace {
constexpr uint8_t kPadBytes = 144; ///< The PIC's bytes below this are pads' (hid/matrix/pad.h); then the buttons'
constexpr double kFrameNanos = 1e9 / 44100;

struct Step {
	char const* name;
	Nanos Hit::*from;
	Nanos Hit::*to;
};
constexpr std::array kSteps{
    Step{"read by the surface runner", &Hit::arrived, &Hit::read},
    Step{"taken by the firmware", &Hit::read, &Hit::firmware},
    Step{"rendered into the ring", &Hit::firmware, &Hit::rendered},
    Step{"taken by the sound card", &Hit::rendered, &Hit::taken},
    Step{"out of the card's buffer", &Hit::taken, &Hit::heard},
};
constexpr Step kWhole{"pad to sound", &Hit::arrived, &Hit::heard};

std::vector<Nanos> times(std::vector<Hit> const& hits, Step const& step) {
	std::vector<Nanos> all;
	all.reserve(hits.size());
	for (Hit const& hit : hits) {
		all.push_back(hit.*step.to - hit.*step.from);
	}
	return all;
}
template <typename... Args>
void add(std::string& text, char const* format, Args... args) {
	char line[256];
	std::snprintf(line, sizeof line, format, args...);
	text += line;
}
} // namespace

Figures figuresOf(std::vector<Nanos> times) {
	if (times.empty()) {
		return {};
	}
	std::sort(times.begin(), times.end());
	auto const rank = [&](double share) {
		auto const n = size_t(std::ceil(share * double(times.size()) - 1e-9));
		return times[std::clamp<size_t>(n, 1, times.size()) - 1];
	};
	return {.mean = std::accumulate(times.begin(), times.end(), 0.0) / double(times.size()),
	        .least = times.front(),
	        .median = rank(0.5),
	        .p95 = rank(0.95),
	        .p99 = rank(0.99),
	        .p999 = rank(0.999),
	        .worst = times.back()};
}

std::string Result::text() const {
	std::string text;
	add(text, "pad latency: %u hits heard, %u lost (%u never reached the firmware), %u unclean, %u put off\n",
	    unsigned(hits.size()), lost, neverTaken, unclean, postponed);
	if (neverSilent) {
		add(text, "pad latency: ended early, the right channel is never silent (a sample there: %d): is this the "
		          "measurement's own song?\n", int(restSample));
	}
	if (hits.empty()) {
		return text;
	}
	add(text, "%-28s %7s %7s %7s %7s %7s %7s %7s\n", "ms", "mean", "least", "50 %", "95 %", "99 %", "99.9 %", "worst");
	auto const row = [&](Step const& step) {
		Figures const f = figuresOf(times(hits, step));
		add(text, "%-28s %7.2f %7.2f %7.2f %7.2f %7.2f %7.2f %7.2f\n", step.name, f.mean / 1e6, double(f.least) / 1e6,
		    double(f.median) / 1e6, double(f.p95) / 1e6, double(f.p99) / 1e6, double(f.p999) / 1e6,
		    double(f.worst) / 1e6);
	};
	for (Step const& step : kSteps) {
		row(step);
	}
	row(kWhole);

	constexpr Nanos kBin = 1'000'000;
	std::vector<unsigned> bins;
	for (Nanos const time : times(hits, kWhole)) {
		auto const bin = size_t(std::max<Nanos>(time, 0) / kBin);
		bins.resize(std::max(bins.size(), bin + 1));
		bins[bin]++;
	}
	unsigned const most = *std::max_element(bins.begin(), bins.end());
	size_t i = 0;
	while (bins[i] == 0) {
		i++;
	}
	for (bool gap = false; i < bins.size(); i++) {
		if (bins[i] == 0) { // a stall far out would otherwise be hundreds of empty lines away
			gap = true;
			continue;
		}
		if (gap) {
			text += "      ...\n";
			gap = false;
		}
		std::string const bar((bins[i] * 50 + most - 1) / most, '#');
		add(text, "%3u-%-3u ms %6u %s\n", unsigned(i), unsigned(i + 1), bins[i], bar.c_str());
	}
	return text;
}

std::string Result::csv() const {
	std::string text = "arrived_us,read_us,firmware_us,rendered_us,taken_us,heard_us,pad_to_sound_us\n";
	for (Hit const& hit : hits) {
		add(text, "%lld", (long long)((hit.arrived - hits.front().arrived) / 1000));
		for (Step const& step : kSteps) {
			add(text, ",%.1f", double(hit.*step.to - hit.*step.from) / 1e3);
		}
		add(text, ",%.1f\n", double(hit.heard - hit.arrived) / 1e3);
	}
	return text;
}

Probe::Probe(unsigned hits, Nanos (*now)(), uint32_t seed) : wanted_(hits), now_(now), random_(seed) {
	result_.hits.reserve(hits);
	if (hits == 0) {
		done_ = true;
	}
}

void Probe::next(Nanos from) {
	pressAt_ = from + std::uniform_int_distribution<Nanos>(kLeastRest, kLongestRest)(random_);
	waiting_ = true;
}

size_t Probe::read(std::span<uint8_t> into) {
	if (into.size() < 3 || !begun_.load(std::memory_order_acquire) || (done() && !down_)) {
		return 0;
	}
	Nanos const now = now_();
	if (!down_) {
		if (!waiting_) {
			next(now);
		}
		if (now < pressAt_) {
			return 0;
		}
		if (silentPeriods_.load(std::memory_order_relaxed) < kSilentPeriods) {
			result_.postponed++;
			result_.restSample = lastLoud_.load(std::memory_order_relaxed);
			next(now);
			if (++putOff_ == kMostPutOff) {
				result_.neverSilent = true;
				done_.store(true, std::memory_order_release);
			}
			return 0;
		}
		putOff_ = 0;
		unclean_.store(false, std::memory_order_relaxed);
		read_.store(now, std::memory_order_relaxed);
		stage_.store(Stage::read, std::memory_order_release);
		down_ = true;
		into[0] = 0x90;
		into[1] = kPadNote;
		into[2] = 100;
		return 3;
	}
	bool const heard = stage_.load(std::memory_order_acquire) == Stage::heard;
	if (heard ? now < pressAt_ + kHeldFor : now < pressAt_ + kGiveUp) {
		return 0;
	}
	if (!heard) {
		result_.lost++;
		result_.neverTaken += stage_.load(std::memory_order_acquire) == Stage::read ? 1 : 0;
	}
	else if (unclean_.load(std::memory_order_relaxed)) {
		result_.unclean++;
	}
	else {
		Nanos const taken = taken_.load(std::memory_order_relaxed);
		result_.hits.push_back({.arrived = pressAt_,
		                        .read = read_.load(std::memory_order_relaxed),
		                        .firmware = firmware_.load(std::memory_order_relaxed),
		                        // The card may take a late period while the routine that rendered it is still ending
		                        .rendered = std::min(rendered_.load(std::memory_order_relaxed), taken),
		                        .taken = taken,
		                        .heard = heard_.load(std::memory_order_relaxed)});
	}
	stage_.store(Stage::resting, std::memory_order_release);
	silentPeriods_.store(0, std::memory_order_relaxed);
	down_ = false;
	next(now);
	if (++pressed_ == wanted_) {
		done_.store(true, std::memory_order_release);
	}
	into[0] = 0x80;
	into[1] = kPadNote;
	into[2] = 0;
	return 3;
}

Nanos Probe::untilBytes() const {
	if (!begun_.load(std::memory_order_acquire) || (done() && !down_)) {
		return 1'000'000'000;
	}
	Nanos at = 0; // not set yet: the next read() sets it
	if (down_) {
		at = pressAt_ + (stage_.load(std::memory_order_acquire) == Stage::heard ? kHeldFor : kGiveUp);
	}
	else if (waiting_) {
		at = pressAt_;
	}
	return std::max<Nanos>(at - now_(), 0);
}

void Probe::picByte(uint8_t byte) {
	bool const release = nextIsRelease_;
	nextIsRelease_ = byte == pic_protocol::kNextPadOff;
	if (release || byte >= kPadBytes) {
		return;
	}
	press();
}

void Probe::press() {
	Stage stage = stage_.load(std::memory_order_acquire);
	// Again while it waits to be rendered: the firmware puts a press back while the card is being read, and takes it once
	// more when it can play it.
	if (stage == Stage::read || stage == Stage::firmware) {
		firmware_.store(now_(), std::memory_order_relaxed);
		stage_.compare_exchange_strong(stage, Stage::firmware, std::memory_order_acq_rel);
	}
}

void Probe::inRing() {
	rendered_.store(now_(), std::memory_order_relaxed);
	Stage stage = Stage::firmware;
	stage_.compare_exchange_strong(stage, Stage::rendered, std::memory_order_acq_rel);
}

void Probe::period(int32_t const* frames, size_t count, size_t channels, long queued) {
	size_t first = 0;
	while (first < count && !isSound(frames[first * channels + 1])) {
		first++;
	}
	if (first == count) {
		silentPeriods_.fetch_add(1, std::memory_order_relaxed);
		return;
	}
	silentPeriods_.store(0, std::memory_order_relaxed);
	lastLoud_.store(frames[first * channels + 1], std::memory_order_relaxed);
	Stage const stage = stage_.load(std::memory_order_acquire);
	if (stage == Stage::read) {
		unclean_.store(true, std::memory_order_relaxed); // still sounding from before
	}
	if (stage != Stage::firmware && stage != Stage::rendered) {
		return;
	}
	Nanos const now = now_();
	if (stage == Stage::firmware) { // late: taken before the routine that rendered it had ended
		rendered_.store(now, std::memory_order_relaxed);
	}
	auto const ahead = (queued < 0 ? 0 : queued - long(count)) + long(first);
	taken_.store(now, std::memory_order_relaxed);
	heard_.store(now + Nanos(double(std::max(ahead, 0L)) * kFrameNanos), std::memory_order_relaxed);
	stage_.store(Stage::heard, std::memory_order_release);
}

} // namespace pad_latency
