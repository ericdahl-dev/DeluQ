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

constexpr char const* kPushErrorTag[] = {"", "WAV FAILED", "WAV FULL", "WAV LIMIT", "WAV PART", "DISK FULL"};
/// 8 MIN, or 42 S under a minute.
std::string amount(uint32_t seconds) {
	return seconds >= 60 ? std::to_string(seconds / 60) + " MIN" : std::to_string(seconds) + " S";
}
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
		view_ = View{.state = State::starting, .disk = view_.disk, .left = view_.left};
		droppedSeen_ = 0;
		gapBannerAt_ = -1e9;
		say("master record: start");
		bool const opened = control_.start();
		errorSeconds_ = kErrorSeconds;
		if (!opened && control_.status().stopped == Error::noRoom) {
			view_.state = State::error;
			view_.error = Error::noRoom;
			view_.detail = "NO WAV STARTED";
			errorAt_ = now;
			said_ = true;
			show("DISK FULL: DELETE OLD WAV TAKES ON A COMPUTER", 4, now);
			return;
		}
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
		if (view_.disk != free_room::Level::room) {
			said_ = true;
			show("WAV STARTED. DISK LOW: " + amount(view_.left) + " LEFT", 3, now);
			return;
		}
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
	if (error == Error::none) {
		view_.state = State::idle;
		show("WAV SAVED: " + view_.stem + ".WAV " + elapsed(frames), 3, now);
		return;
	}
	view_.state = State::error;
	view_.error = error;
	errorAt_ = now;
	errorSeconds_ = error == Error::noRoom ? kFullSeconds : kErrorSeconds;
	if (error == Error::cantFinish) {
		view_.detail = "NOT SAVED WHOLE";
		show("WAV NOT SAVED WHOLE", 4, now);
		return;
	}
	std::string const t = elapsed(frames);
	view_.detail = "WAV SAVED " + t;
	if (error == Error::noRoom) {
		return; // no banner: it was told of before, and the tag and the HDMI screen say it
	}
	show(error == Error::sizeCap ? "4 GB WAV LIMIT: WAV SAVED " + t : "DISK FULL OR WRITE ERROR: WAV SAVED " + t, 4, now);
}

void Take::look(Control::Status const& status) {
	// Not known: no warning
	free_room::Level const disk = status.left ? free_room::levelAfter(view_.disk, *status.left) : free_room::Level::room;
	view_.left = status.left.value_or(0);
	if (disk != free_room::Level::room && view_.disk == free_room::Level::room) {
		say("disk low: " + elapsed(view_.left * kRate) + " of WAV left");
	}
	else if (disk == free_room::Level::room && view_.disk != free_room::Level::room) {
		say(status.left ? "disk low: room again" : "disk low: the room left isn't known now");
	}
	view_.disk = disk;
}

// docs/ux/disk-low.md section 4
void Take::word(double now, bool calm) {
	if (view_.disk == free_room::Level::room) {
		said_ = false; // the next time counts as new
		view_.word = false;
		return;
	}
	bool const inTake = view_.state == State::recording;
	bool const waits = inTake ? now < gapBannerAt_ + kGapBannerSeconds
	                          : view_.state != State::idle || !calm || !banner(now).empty();
	if (!said_ && !waits) {
		said_ = true;
		view_.word = true;
		wordUntil_ = now + kWordSeconds;
	}
	view_.word = view_.word && now < wordUntil_;
}

void Take::update(double now, bool calm) {
	step(now);
	word(now, calm);
}

void Take::step(double now) {
	Control::Status const status = control_.status();
	look(status);
	if (view_.state == State::error) {
		if (now - errorAt_ >= errorSeconds_) {
			view_.state = State::idle;
		}
		view_.saved = errorSeconds_ == kFullSeconds && now - errorAt_ >= kErrorSeconds;
		return;
	}
	if (view_.state != State::recording && view_.state != State::stopping) {
		return;
	}
	view_.frames = status.frames;
	if (status.dropped > droppedSeen_) {
		say("master record: gap, " + std::to_string(status.dropped - droppedSeen_) + " frames dropped");
		droppedSeen_ = status.dropped;
		view_.gap = true;
		if (now - gapBannerAt_ >= kGapBannerEverySeconds) {
			gapBannerAt_ = now;
			show("DISK TOO SLOW: WAV GAP AT " + elapsed(status.lastGapAt), kGapBannerSeconds, now);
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
		if (now - errorAt_ >= kErrorSeconds) {
			break; // the second half of a full disk's
		}
		return ms % 250 < 125 ? 127 : 0;
	case State::starting:
	case State::stopping:
		return 127; // was 16, which is idle now; the press that starts or stops a take is made with Setup held
	case State::idle:
		break;
	}
	return idleSetupLed(held);
}

namespace {
void filled(Canvas const& s, std::string_view text, uint16_t color) {
	s.fill(0, 0, kTagWidth, kTagHeight, color);
	s.text(8, 3, text, 2, kBlack);
}
void outlined(Canvas const& s, uint16_t edge) {
	s.fill(0, 0, kTagWidth, kTagHeight, edge);
	s.fill(2, 2, kTagWidth - 4, kTagHeight - 4, kBlack);
}
/// LEFT and the time left. edge: the outline's color; none: the tag is filled.
void drawLeft(Canvas const& s, uint32_t left, std::optional<uint16_t> edge) {
	if (edge) {
		outlined(s, *edge);
	}
	else {
		s.fill(0, 0, kTagWidth, kTagHeight, kAmber);
	}
	s.text(8, 3, "LEFT", 2, edge ? kAmber : kBlack);
	s.text(62, 3, elapsed(left * kRate), 2, edge ? kWhite : kBlack);
}
/// SAVED 22:34, or SAVED 1H22 from an hour on: 11 characters at most.
std::string savedText(uint64_t frames) {
	uint64_t const minutes = frames / kRate / 60;
	if (minutes < 60) {
		return "SAVED " + elapsed(frames);
	}
	char text[24];
	std::snprintf(text, sizeof text, "SAVED %lluH%02llu", (unsigned long long)(minutes / 60), (unsigned long long)(minutes % 60));
	return text;
}
} // namespace

bool tagShown(View const& view, bool setupHeld) {
	return view.state != State::idle || (view.disk != free_room::Level::room && (view.word || setupHeld));
}

void drawTag(Pixels pixels, View const& view, bool setupHeld) {
	if (!tagShown(view, setupHeld)) {
		return;
	}
	Canvas const s{pixels};
	bool const low = view.disk != free_room::Level::room;
	switch (view.state) {
	case State::idle:
		if (view.left < free_room::kFullSeconds) {
			filled(s, "DISK FULL", kAmber);
		}
		else if (setupHeld) {
			drawLeft(s, view.left, kDim);
		}
		else {
			filled(s, "DISK LOW", kAmber);
		}
		return;
	case State::error:
		if (view.saved) {
			filled(s, savedText(view.frames), kRed);
			return;
		}
		s.fill(0, 0, kTagWidth, kTagHeight, kRed);
		s.text(8, 3, kPushErrorTag[(int)(view.error == Error::none ? Error::cantCreate : view.error)], 2, kBlack);
		return;
	case State::recording:
		if (low && view.word) {
			filled(s, "DISK LOW", kAmber);
			return;
		}
		if (low) {
			bool const warn = view.gap || view.left < free_room::kLastMinuteSeconds;
			drawLeft(s, view.left, warn ? std::nullopt : std::optional(kRed));
			return;
		}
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
		outlined(s, edge);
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

void drawBanner(Pixels pixels, std::string_view text) {
	Canvas const s{pixels};
	text = text.substr(0, 52);
	s.fill(0, 44, W, 28, kWhite);
	s.fill(2, 46, W - 4, 24, kBlack);
	s.text((W - font::width(text.size(), 3)) / 2, 48, text, 3, kWhite);
}

} // namespace surface::take
