// The WAV take (wav_take.h): docs/ux/master-record.md sections 3 and 4.
#include "wav_take.h"
#include "font5x7.h"
#include <algorithm>
#include <cstdio>

namespace surface::take {
namespace {
constexpr uint64_t kRate = 44100;
constexpr int W = 960, H = 160;
constexpr uint16_t kBlack = 0x0000, kWhite = 0xFFFF, kDim = 0x8C71, kAmber = 0xFD00, kRed = 0xFACA;
constexpr int kTagWidth = 152, kTagHeight = 20;

struct Canvas {
	Pixels pixels;
	void fill(int x, int y, int w, int h, uint16_t c) const {
		int const x0 = std::max(x, 0), x1 = std::min(x + w, W);
		for (int row = std::max(y, 0); row < std::min(y + h, H); row++) {
			std::fill(&pixels[size_t(row) * W + x0], &pixels[size_t(row) * W + std::max(x0, x1)], c);
		}
	}
	void text(int x, int y, std::string_view text, int scale, uint16_t c) const {
		font::draw(text, scale, x, y, [&](int px, int py) {
			if (px >= 0 && px < W && py >= 0 && py < H) {
				pixels[size_t(py) * W + px] = c;
			}
		});
	}
};

std::string stemOf(std::string name) {
	if (name.size() > 4 && name.ends_with(".WAV")) {
		name.resize(name.size() - 4);
	}
	return name;
}

/// Cut to characters, keeping a number at the end (as the HDMI dashboard's shortened()).
std::string shortened(std::string_view name, size_t characters) {
	if (name.size() <= characters) {
		return std::string(name);
	}
	size_t digits = 0;
	while (digits < name.size() && name[name.size() - 1 - digits] >= '0' && name[name.size() - 1 - digits] <= '9') {
		digits++;
	}
	if (digits >= characters) {
		digits = 0;
	}
	return std::string(name.substr(0, characters - digits)) + std::string(name.substr(name.size() - digits));
}

constexpr char const* kPushErrorTag[] = {"", "WAV FAILED", "WAV FULL", "WAV LIMIT"};
} // namespace

std::string elapsed(uint64_t frames) {
	uint64_t const seconds = frames / kRate;
	char text[24];
	if (seconds >= 3600) {
		std::snprintf(text, sizeof text, "%llu:%02llu:%02llu", (unsigned long long)(seconds / 3600),
		              (unsigned long long)(seconds / 60 % 60), (unsigned long long)(seconds % 60));
	}
	else {
		std::snprintf(text, sizeof text, "%llu:%02llu", (unsigned long long)(seconds / 60),
		              (unsigned long long)(seconds % 60));
	}
	return text;
}

Take::Take(Control& control, std::function<void(std::string const&)> log) : control_(control), log_(std::move(log)) {
}

void Take::say(std::string const& line) const {
	if (log_) {
		log_(line);
	}
}

void Take::show(std::string text, double seconds, double now) {
	banner_ = std::move(text);
	bannerUntil_ = now + seconds;
}

void Take::combo(double now) {
	switch (view_.state) {
	case State::idle:
	case State::error: {
		view_ = View{.state = State::starting};
		droppedSeen_ = 0;
		gapBannerAt_ = -1e9;
		say("master record: start");
		bool const opened = control_.start();
		view_.stem = stemOf(control_.name());
		if (!opened) {
			view_.state = State::error;
			view_.error = Error::cantCreate;
			view_.detail = "CAN'T MAKE THE FILE";
			errorAt_ = now;
			show("WAV FAILED: CAN'T MAKE THE FILE", 4, now);
			return;
		}
		view_.state = State::recording;
		startedAt_ = now;
		show("WAV STARTED: " + view_.stem + ".WAV", 1.5, now);
		return;
	}
	case State::recording:
		if (now - startedAt_ < kTooSoonSeconds) {
			say("master record: refused (too soon)");
			show("WAV JUST STARTED: PRESS AGAIN TO STOP", 1.5, now);
			return;
		}
		view_.state = State::stopping; // WAV SAVING, until update() sees the file finished
		say("master record: stop");
		control_.stop();
		return;
	case State::starting:
	case State::stopping:
		return; // ignored
	}
}

void Take::finished(uint64_t frames, Error error, double now) {
	view_.frames = frames;
	std::string const t = elapsed(frames);
	if (error == Error::none) {
		view_.state = State::idle;
		show("WAV SAVED: " + view_.stem + ".WAV " + t, 3, now);
		return;
	}
	view_.state = State::error;
	view_.error = error;
	view_.detail = "WAV SAVED " + t;
	errorAt_ = now;
	show(error == Error::sizeCap ? "4 GB WAV LIMIT: WAV SAVED " + t : "DISK FULL OR WRITE ERROR: WAV SAVED " + t, 4, now);
}

void Take::update(double now) {
	if (view_.state == State::error) {
		if (now - errorAt_ >= kErrorSeconds) {
			view_.state = State::idle;
		}
		return;
	}
	if (view_.state != State::recording && view_.state != State::stopping) {
		return;
	}
	Control::Status const status = control_.status();
	view_.frames = status.frames;
	if (status.dropped > droppedSeen_) {
		say("master record: gap, " + std::to_string(status.dropped - droppedSeen_) + " frames dropped");
		droppedSeen_ = status.dropped;
		view_.gap = true;
		if (now - gapBannerAt_ >= kGapBannerEverySeconds) {
			gapBannerAt_ = now;
			show("DISK TOO SLOW: WAV GAP AT " + elapsed(status.lastGapAt), 4, now);
		}
	}
	if (!status.recording) { // finished: the stop asked for, by itself (disk full, the 4 GB limit), or the engine's stop
		finished(status.frames, status.stopped, now);
	}
}

uint8_t idleSetupLed(bool held) {
	return held ? 127 : 16;
}

uint8_t Take::setupLed(double now, bool held) const {
	auto const ms = (uint64_t)(now * 1000);
	switch (view_.state) {
	case State::recording:
		if (view_.gap) {
			return ms % 500 < 250 ? 127 : 0;
		}
		return ms % 1000 < 500 ? 127 : 16;
	case State::error:
		return ms % 250 < 125 ? 127 : 0;
	case State::starting:
	case State::stopping:
		return 127; // was 16, which is idle now; the press that starts or stops a take is made with Setup held
	case State::idle:
		break;
	}
	return idleSetupLed(held);
}

void drawTag(Pixels pixels, View const& view) {
	Canvas const s{pixels};
	switch (view.state) {
	case State::idle:
		return;
	case State::error:
		s.fill(0, 0, kTagWidth, kTagHeight, kRed);
		s.text(8, 3, kPushErrorTag[(int)(view.error == Error::none ? Error::cantCreate : view.error)], 2, kBlack);
		return;
	case State::recording:
		if (view.gap) {
			s.fill(0, 0, kTagWidth, kTagHeight, kAmber);
			s.text(8, 3, "GAP", 2, kBlack);
			s.text(50, 3, elapsed(view.frames), 2, kBlack);
			return;
		}
		[[fallthrough]];
	case State::starting:
	case State::stopping: {
		bool const live = view.state == State::recording;
		uint16_t const edge = live ? kRed : kDim;
		s.fill(0, 0, kTagWidth, kTagHeight, kBlack);
		s.fill(0, 0, kTagWidth, 2, edge);
		s.fill(0, kTagHeight - 2, kTagWidth, 2, edge);
		s.fill(0, 0, 2, kTagHeight, edge);
		s.fill(kTagWidth - 2, 0, 2, kTagHeight, edge);
		if (view.state == State::stopping) {
			s.text(8, 3, "WAV SAVING", 2, kDim);
			return;
		}
		s.text(8, 3, "WAV", 2, live ? kRed : kDim);
		s.text(50, 3, live ? elapsed(view.frames) : "0:00", 2, live ? kWhite : kDim);
		return;
	}
	}
}

void drawSongBesideTag(Pixels pixels, std::string_view song) {
	Canvas const s{pixels};
	s.fill(0, 0, 340, 20, kBlack);
	std::string text = shortened(song, 15);
	while (!text.empty() && text.back() == ' ') {
		text.pop_back();
	}
	s.text(160, 3, text, 2, kWhite);
}

void drawBanner(Pixels pixels, std::string_view text) {
	Canvas const s{pixels};
	text = text.substr(0, 52);
	s.fill(0, 44, W, 28, kWhite);
	s.fill(2, 46, W - 4, 24, kBlack);
	s.text((W - font::width(text.size(), 3)) / 2, 48, text, 3, kWhite);
}

void drawOled(Pixels pixels, std::span<uint8_t const, 768> oled) {
	constexpr int kScale = 3, kLeft = (W - 128 * kScale) / 2, kTop = (H - 48 * kScale) / 2;
	std::fill(pixels.begin(), pixels.end(), kBlack);
	for (int y = 0; y < 48; y++) {
		for (int x = 0; x < 128; x++) {
			if (oled[(y / 8) * 128 + x] & (1 << (y % 8))) {
				for (int dy = 0; dy < kScale; dy++) {
					std::fill_n(&pixels[size_t(kTop + y * kScale + dy) * W + kLeft + x * kScale], kScale, kWhite);
				}
			}
		}
	}
}

} // namespace surface::take
