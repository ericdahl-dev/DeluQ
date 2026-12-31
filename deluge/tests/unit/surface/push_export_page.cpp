#include "push_export_page.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string_view>
#include <utility>

namespace surface::export_page {
namespace {
namespace color = push_page::color;
using export_job::Phase;
using export_job::Why;
using push_page::Canvas;

constexpr std::array<int, 4> kCells{10, 250, 490, 730};
constexpr std::array<int, 3> kKeys{2, 362, 722};
constexpr int kSayY = 121, kKeyY = 140, kKeyWidth = 236;
constexpr size_t kLines = 3; ///< Of the things to check

int width(std::string_view text, int scale) {
	return text.empty() ? 0 : int(text.size()) * 6 * scale - scale;
}

/// Cut to characters, keeping a number at the end, with no space where it was cut.
std::string shortened(std::string_view name, size_t characters) {
	std::string text(name);
	if (name.size() > characters) {
		size_t const last = name.find_last_not_of("0123456789");
		size_t digits = last == std::string_view::npos ? 0 : name.size() - 1 - last;
		digits = digits >= characters ? 0 : digits;
		text = std::string(name.substr(0, characters - digits)) + std::string(name.substr(name.size() - digits));
	}
	text.erase(text.find_last_not_of(' ') + 1);
	return text;
}

template <typename... Args>
std::string printed(char const* format, Args... args) {
	char text[96];
	std::snprintf(text, sizeof text, format, args...);
	return text;
}
std::string counted(int n, char const* word) {
	return std::to_string(n) + " " + word + (n == 1 ? "" : "S");
}

constexpr uint64_t kMega = 1'000'000;
uint64_t up(uint64_t bytes, uint64_t unit) {
	return (bytes + unit - 1) / unit;
}
std::string tenths(uint64_t n) {
	return std::to_string(n / 10) + "." + std::to_string(n % 10);
}
/// Never rounded to look smaller. In GB with one decimal once the larger is 1000 MB.
std::string megabytes(export_job::Need const& need) {
	bool const giga = need.high >= 1000 * kMega;
	uint64_t const unit = giga ? 100 * kMega : kMega;
	auto const say = [&](uint64_t bytes) { return giga ? tenths(up(bytes, unit)) : std::to_string(up(bytes, unit)); };
	return (need.low != need.high ? say(need.low) + "-" : "") + say(need.high) + (giga ? " GB" : " MB");
}
std::string freeRoom(uint64_t bytes) {
	return "OF " + (bytes >= 1000 * kMega ? tenths(bytes / (100 * kMega)) + " GB" : std::to_string(bytes / kMega) + " MB") + " FREE";
}

std::string bars(double n) {
	return printed("%g BAR%s", n, n == 1 ? "" : "S");
}
std::string arranged(double n, int seconds) {
	std::string const time = seconds >= 3600 ? printed("%d:%02d:%02d", seconds / 3600, seconds / 60 % 60, seconds % 60) : printed("%d:%02d", seconds / 60, seconds % 60);
	std::string const both = bars(n) + ", " + time;
	return both.size() <= 18 ? both : bars(n);
}
/// 25 s for each minute that is rendered, and 10 s for the card's copy, until the board has been measured.
std::string takes(double rendered) {
	return printed("TAKES %d MIN", std::max(1, int(std::ceil((rendered * 25 / 60 + 10) / 60))));
}

std::string named(std::string const& song) {
	return song.empty() ? "THIS SONG" : shortened(push_page::upper(song), 24);
}
/// The folder's, with the song's part cut and its date and time whole.
std::string folderName(std::string const& folder) {
	constexpr std::string_view kStamp = "-dddddddd-dddddd";
	for (size_t at = folder.size() < kStamp.size() ? 0 : folder.size() - kStamp.size() + 1; at-- > 0;) {
		if (std::equal(kStamp.begin(), kStamp.end(), folder.begin() + ptrdiff_t(at), [](char wanted, char c) { return wanted == 'd' ? c >= '0' && c <= '9' : c == wanted; })) {
			return shortened(push_page::upper(folder.substr(0, at)), 36) + folder.substr(at);
		}
	}
	return shortened(push_page::upper(folder), 52);
}

Words centered(int y, int scale, uint16_t ink, std::string text, int x = 0, int w = kDisplayWidth) {
	return {x, y, w, scale, ink, std::move(text)};
}
Words notice(std::string text, uint16_t ink) {
	return centered(kSayY, 2, ink, std::move(text), 242, 476);
}

struct Told {
	char const* kind;
	char const* why;
};
Told told(export_job::Kind kind) {
	switch (kind) {
	case export_job::Kind::missing: return {"MISSING", ": COULDN'T BE WRITTEN"};
	case export_job::Kind::silent: return {"SILENT", " ISN'T ON THE CARD, OR CAN'T BE PLAYED"};
	case export_job::Kind::clipped: return {"CLIPPED", ": TOO LOUD. TURN IT DOWN AND EXPORT AGAIN"};
	case export_job::Kind::cutOff: break;
	}
	return {"CUT OFF", ": STILL SOUNDS AFTER A MINUTE"};
}
} // namespace

// --- What it says ---

Choice const* ExportPage::choice(Tracks tracks) const {
	auto const found = std::ranges::find(song_.choices, tracks, &Choice::tracks);
	return found == song_.choices.end() ? nullptr : &*found;
}

bool ExportPage::fits(Choice const* choice) const {
	return choice != nullptr && choice->cost && job_.spare && choice->cost->need.low <= *job_.spare;
}

char const* ExportPage::blocked() const {
	return song_.recording                       ? "STOP RECORDING FIRST"
	       : song_.take                          ? "STOP THE WAV TAKE FIRST: SETUP + RECORD"
	       : job_.another || song_.engineExports ? "ANOTHER EXPORT IS RUNNING. WAIT FOR IT"
	       : job_.shareFailed                    ? "THE SHARED FOLDER CAN'T BE WRITTEN"
	       : song_.loading                       ? "WAIT UNTIL THE SONG IS LOADED"
	                                             : nullptr;
}

Page ExportPage::ready() const {
	Page page;
	Choice const* const now = choice(tracks_);
	page.keys[2] = {.words = "CLOSE"};
	if (now == nullptr) {
		char const* const why = song_.loading ? blocked() : nullptr;
		page.title = "NOTHING TO EXPORT";
		page.words.push_back(why != nullptr ? notice(why, color::amber)
		                                    : centered(56, 2, color::text, song_.loaded ? named(song_.name) + " HAS NO CLIPS WITH A SOUND" : "NO SONG IS LOADED"));
		return page;
	}
	page.title = "EXPORT " + named(song_.name);
	int const choices = int(song_.choices.size());
	Cell tracks{.name = "TRACKS", .choices = choices > 1 ? choices : 0, .at = int(now - song_.choices.data()), .touched = touched_};
	switch (tracks_) {
	case Tracks::arrangement:
		tracks.value = "ARRANGEMENT";
		tracks.line = arranged(now->bars, now->seconds);
		break;
	case Tracks::songView:
		tracks.value = "SONG VIEW";
		tracks.line = "CLIPS ON, " + bars(now->bars);
		break;
	case Tracks::none:
		tracks.value = "NONE";
		tracks.line = choices > 1 ? "LOOPS ONLY" : "NO CLIP IS ON";
		break;
	}
	bool const known = now->cost && job_.spare && !job_.shareFailed;
	bool const fit = known && fits(now);
	bool const tight = fit && now->cost->need.high > *job_.spare;
	Cell room{.name = "ROOM"};
	if (known) {
		room.value = megabytes(now->cost->need);
		room.line = freeRoom(*job_.spare);
		room.alarm = !fit;
		room.lineColor = tight ? color::amber : color::text;
	}
	else {
		room.value = "--";
		room.line = job_.shareFailed ? "NOT KNOWN" : "WORKING IT OUT";
		room.valueColor = room.lineColor = color::dim;
	}
	page.cells = {std::move(tracks),
	              {.name = "LOOPS", .value = song_.clips > 0 ? counted(song_.clips, "CLIP") : "NONE", .line = song_.clips > 0 ? "ALL OF SONG VIEW" : "NOT IN SONG VIEW"},
	              std::move(room)};
	if (char const* const why = blocked(); why != nullptr) {
		page.words.push_back(notice(why, color::amber));
	}
	else if (known && !fit) {
		page.words.push_back(centered(kSayY, 2, color::red, "NO ROOM FOR IT", kKeys[0], kKeyWidth));
		if (Choice const* const loops = choice(Tracks::none); tracks_ != Tracks::none && song_.clips > 0 && fits(loops)) {
			page.keys[1] = {.words = "LOOPS ONLY", .over = megabytes(loops->cost->need) + ": FITS"};
		}
		else {
			page.words.push_back(notice("DELETE OLD EXPORTS ON A COMPUTER", color::text));
		}
	}
	else if (known) {
		page.right = takes(now->cost->rendered);
		page.keys[0] = {.words = song_.playing ? "STOP AND EXPORT" : "EXPORT",
		                .over = song_.playing ? "STOPS THE SONG" : tight || notice_ != Notice::none ? "" : "INTO SHARED FOLDER",
		                .overColor = song_.playing ? color::amber : color::text};
		if (tight) {
			page.words.push_back(notice("IT MAY NOT FIT. IF NOT, NOTHING IS KEPT", color::amber));
		}
		else if (notice_ != Notice::none) {
			page.words.push_back(notice(notice_ == Notice::canceled ? "CANCELED. NOTHING WAS KEPT" : "THE LAST EXPORT WAS CUT OFF AND CLEARED", color::text));
		}
	}
	return page;
}

Page ExportPage::atWork() const {
	Page page;
	bool const begun = job_.run != runBefore_; // until then the song is being written aside
	export_job::State const none;
	export_job::State const& job = begun ? job_ : none;
	bool const canceling = job.phase == Phase::canceling;
	page.title = (canceling ? "CANCELING " : "EXPORTING ") + named(song_.name);
	page.done = std::clamp(job.done, 0.0, 0.99);
	page.barDim = canceling;
	size_t const now = size_t(job.at.step);
	std::string const line = job.still                                    ? "STILL AT IT"
	                         : job.at.step == export_job::Step::song      ? "COPYING"
	                         : job.at.step == export_job::Step::set       ? "WRITING"
	                         : job.at.step == export_job::Step::loops     ? printed("SECTION %u OF %u", job.at.at, job.at.of)
	                         : job.at.at > job.at.of                      ? "ENDING"
	                                                                      : printed("BAR %u OF %u", job.at.at, job.at.of);
	for (size_t i = 0; i < export_lines::kSteps.size(); i++) {
		bool const out = (i == size_t(export_job::Step::tracks) && tracks_ == Tracks::none) || (i == size_t(export_job::Step::loops) && song_.clips == 0);
		bool const isNow = i == now && !canceling;
		page.steps.push_back({.line = out ? "LEFT OUT" : i < now ? "DONE" : isNow ? line : "", .now = isNow});
	}
	if (canceling) {
		return page;
	}
	page.right = printed("%d %%", int(page.done * 100 + 1e-9));
	page.rightScale = 3;
	if (job.secondsLeft) {
		page.words.push_back({10, kSayY, 0, 2, color::text, *job.secondsLeft < 60 ? "UNDER 1 MIN LEFT" : printed("ABOUT %d MIN LEFT", (*job.secondsLeft + 59) / 60)});
	}
	page.words.push_back({10, kKeyY + 3, 0, 2, color::dim, "THE SONG IS STOPPED. ONLY CANCEL WORKS NOW"});
	page.keys[2] = {.words = "CANCEL", .over = "KEEPS NOTHING"};
	return page;
}

Page ExportPage::done() const {
	Page page;
	page.keys[2] = {.words = "CLOSE"};
	std::string const folder = folderName(job_.folder);
	if (job_.check.empty()) {
		page.title = named(song_.name) + " IS EXPORTED";
		std::string made = job_.trackFiles > 0 ? counted(job_.trackFiles, "TRACK FILE") + ", " : "";
		made += job_.loopFiles > 0 ? counted(job_.loopFiles, "LOOP") + ", " : "";
		made += std::to_string(up(job_.bytes, kMega)) + " MB";
		made += job_.loopFiles > 0 ? ", AND THE SET " + named(song_.name) + ".ALS" : "";
		page.words = {centered(36, 2, color::text, "ON YOUR COMPUTER, IN THE SHARED FOLDER UNDER EXPORTS:"), centered(57, 3, color::white, folder),
		              centered(88, 2, color::text, made)};
		return page;
	}
	size_t const n = job_.check.size();
	page.title = "EXPORTED, BUT CHECK " + counted(int(n), "THING");
	page.titleColor = color::amber;
	page.words.push_back(centered(33, 2, color::text, "EXPORTS/" + folder));
	size_t const last = std::min(n, first_ + kLines);
	for (size_t i = first_; i < last; i++) {
		auto const [kind, why] = told(job_.check[i].kind);
		int const y = 56 + int(i - first_) * 20;
		page.words.push_back({10, y, 0, 2, color::amber, kind});
		page.words.push_back({118, y, 0, 2, color::white, shortened(push_page::upper(job_.check[i].name), 69 - std::string_view(why).size()) + why});
	}
	if (n > kLines) {
		page.words.push_back({10, kSayY, 0, 2, color::text, printed("%zu-%zu OF %zu. TURN MASTER FOR MORE", first_ + 1, last, n)});
	}
	if (!job_.incomplete) { // else the report may be what is missing
		page.words.push_back({10, kKeyY + 3, 0, 2, color::dim, "THE FOLDER'S REPORT.TXT HAS IT ALL"});
	}
	return page;
}

Page ExportPage::failed() const {
	Page page;
	page.title = "EXPORT FAILED";
	page.titleColor = color::black;
	page.titleOnRed = true;
	std::pair<char const*, char const*> says{"THE EXPORT ENDED BY ITSELF", "TRY AGAIN"};
	switch (job_.why) {
	case Why::full:
		says = {"THERE IS NO ROOM LEFT", tracks_ == Tracks::none || song_.clips == 0 ? "DELETE OLD EXPORTS ON A COMPUTER"
		                                                                              : "DELETE OLD EXPORTS ON A COMPUTER, OR TURN TRACKS TO NONE"};
		break;
	case Why::card: says = {"THE CARD CAN'T BE READ", "SAVE YOUR SONG, THEN TRY AGAIN"}; break;
	case Why::share: says = {"THE SHARED FOLDER CAN'T BE WRITTEN", "TRY AGAIN. IF IT FAILS AGAIN, SAVE YOUR SONG AND RESTART DELUQ"}; break;
	case Why::memory: says = {"THERE ISN'T ENOUGH MEMORY", "SAVE YOUR SONG AND RESTART DELUQ, THEN TRY AGAIN"}; break;
	case Why::none:
	case Why::ended: break;
	}
	page.words = {centered(42, 3, color::white, says.first), centered(74, 2, color::text, says.second),
	              centered(95, 2, color::dim, "NOTHING WAS KEPT. YOUR SONG IS AS IT WAS")};
	page.keys[0] = {.words = "BACK TO EXPORT"};
	page.keys[2] = {.words = "CLOSE"};
	return page;
}

Page ExportPage::page() const {
	Page page = at_ == At::ready ? ready() : at_ == At::working ? atWork() : at_ == At::done ? done() : failed();
	if (at_ != At::working && page.keys[size_t(chosen_)]) {
		page.keys[size_t(chosen_)]->chosen = true;
	}
	return page;
}

std::array<uint8_t, 8> ExportPage::lights() const {
	constexpr uint8_t kDark = 0, kBright = 122, kDim = 123;
	constexpr std::array<int, 8> kKeyOver{0, 0, -1, 1, 1, -1, 2, 2};
	std::array<uint8_t, 8> lights{};
	Page const now = page();
	for (size_t i = 0; i < lights.size(); i++) {
		auto const& key = kKeyOver[i] < 0 ? std::nullopt : now.keys[size_t(kKeyOver[i])];
		lights[i] = !open_ || !key ? kDark : key->chosen ? kBright : kDim;
	}
	return lights;
}

// --- What it does ---

/// Master's place, when the page opens and once the room is known: on EXPORT only if that disturbs nothing.
void ExportPage::settle() {
	Page const now = ready();
	chosen_ = now.keys[0] && !song_.playing && notice_ == Notice::none ? 0 : 2;
	Choice const* const at = choice(tracks_);
	settled_ = settled_ || (at != nullptr && at->cost && job_.spare);
}

/// Something may have changed what the keys say: then they rest a moment, and Master doesn't stay on one that has gone.
void ExportPage::changed(double now) {
	Page const page = this->page();
	std::array<std::string, 3> says;
	for (size_t i = 0; i < says.size(); i++) {
		says[i] = page.keys[i] ? page.keys[i]->words : "";
	}
	if (!page.keys[size_t(chosen_)]) {
		chosen_ = 2;
	}
	if (says != said_) {
		said_ = says;
		guardUntil_ = now + kGuardSeconds;
	}
}

void ExportPage::go(At at, double now) {
	at_ = at;
	chosen_ = 2;
	first_ = 0;
	settled_ = false;
	if (at == At::ready) {
		settle();
	}
	guardUntil_ = now + kGuardSeconds;
	changed(now);
}

void ExportPage::open(double now) {
	open_ = true;
	rested_ = false;
	touched_ = false;
	turnedAt_ = now;
	command_.reset();
	tracks_ = song_.choices.empty() ? Tracks::none : song_.choices.front().tracks;
	notice_ = job_.cleared && !cutOffTold_ ? Notice::cutOff : Notice::none;
	cutOffTold_ = cutOffTold_ || job_.cleared;
	bool const underWay = job_.phase == Phase::working || job_.phase == Phase::canceling;
	runBefore_ = underWay ? job_.run - 1 : job_.run;
	go(underWay ? At::working : At::ready, now);
}

void ExportPage::see(Song const& song, export_job::State const& job, double now) {
	bool const began = song.playing && !song_.playing;
	settled_ = settled_ || (song_.playing && !song.playing); // a song that stops puts no start under the hand
	song_ = song;
	job_ = job;
	if (!open_) {
		return;
	}
	if (at_ == At::working) {
		if (job.run == runBefore_) {
			if (now - startedAt_ >= kBeginSeconds) {
				refused(now);
			}
			return;
		}
		switch (job.phase) {
		case Phase::done: go(At::done, now); break;
		case Phase::failed: go(At::failed, now); break;
		case Phase::canceled:
			notice_ = Notice::canceled;
			go(At::ready, now);
			break;
		default: changed(now); // canceling: its key goes
		}
		return;
	}
	if (at_ == At::ready && job.run != runBefore_ && (job.phase == Phase::working || job.phase == Phase::canceling)) {
		go(At::working, now); // one that began later than was waited for
		return;
	}
	if (at_ == At::ready) {
		if (choice(tracks_) == nullptr) {
			tracks_ = song_.choices.empty() ? Tracks::none : song_.choices.front().tracks;
		}
		if (!settled_) {
			settle();
		}
		if (began) {
			chosen_ = 2;
		}
		changed(now);
	}
}

void ExportPage::press(int key, double now) {
	if (!open_ || now < guardUntil_) {
		return;
	}
	Page const page = this->page();
	if (!page.keys[size_t(key)]) {
		return;
	}
	if (at_ == At::working) {
		command_ = {.kind = Command::Kind::cancel};
	}
	else if (key == 2) {
		leave();
	}
	else if (at_ == At::failed) {
		notice_ = Notice::none;
		go(At::ready, now);
	}
	else if (key == 1) {
		tracks_ = Tracks::none;
		notice_ = Notice::none;
		changed(now);
	}
	else {
		command_ = {.kind = Command::Kind::start, .tracks = tracks_, .saidStop = song_.playing};
		runBefore_ = job_.run;
		startedAt_ = now;
		notice_ = Notice::none;
		go(At::working, now);
	}
}

void ExportPage::lowerButton(int button, double now) {
	constexpr std::array<int, 8> kKeyOver{0, 0, -1, 1, 1, -1, 2, 2};
	if (int const key = kKeyOver[size_t(button)]; key >= 0) {
		press(key, now);
	}
}

void ExportPage::master(double now) {
	if (at_ != At::working) {
		press(chosen_, now);
	}
}

void ExportPage::turnMaster(int steps, double now) {
	rested_ = rested_ || now - turnedAt_ >= kRestSeconds;
	turnedAt_ = now;
	if (!open_ || !rested_ || at_ == At::working) {
		return;
	}
	if (at_ == At::done) {
		size_t const most = job_.check.size() > kLines ? job_.check.size() - kLines : 0;
		first_ = size_t(std::clamp<ptrdiff_t>(ptrdiff_t(first_) + steps, 0, ptrdiff_t(most)));
		return;
	}
	Page const page = this->page();
	settled_ = true;
	std::vector<int> there;
	for (int key = 0; key < 3; key++) {
		if (page.keys[size_t(key)]) {
			there.push_back(key);
		}
	}
	int const at = int(std::ranges::find(there, chosen_) - there.begin());
	chosen_ = there[size_t(std::clamp(at + steps, 0, int(there.size()) - 1))];
}

void ExportPage::undo(double) {
	leave();
}

void ExportPage::turn(int encoder, int steps, double now) {
	Choice const* const at = choice(tracks_);
	if (!open_ || encoder != 0 || at_ != At::ready || at == nullptr) {
		return;
	}
	int const next = std::clamp(int(at - song_.choices.data()) + steps, 0, int(song_.choices.size()) - 1);
	if (song_.choices[size_t(next)].tracks != tracks_) {
		tracks_ = song_.choices[size_t(next)].tracks;
		notice_ = Notice::none;
		changed(now);
	}
}

void ExportPage::touch(int encoder, bool touched) {
	if (encoder == 0) {
		touched_ = touched && song_.choices.size() > 1;
	}
}

bool ExportPage::leave() {
	if (!open_ || at_ == At::working) {
		return false;
	}
	open_ = false;
	notice_ = Notice::none;
	command_ = {.kind = Command::Kind::close};
	return true;
}

void ExportPage::refused(double now) {
	if (open_ && at_ == At::working && job_.run == runBefore_) {
		go(At::ready, now);
		chosen_ = 2;
	}
}

std::optional<Command> ExportPage::take() {
	return std::exchange(command_, std::nullopt);
}

// --- Drawing ---

void render(Page const& page, push_page::Pixels pixels) {
	Canvas const s{pixels};
	s.fill(0, 0, kDisplayWidth, kDisplayHeight, color::black);
	if (page.titleOnRed) {
		int const w = width(page.title, 3);
		s.fill((kDisplayWidth - w) / 2 - 8, 0, w + 16, 29, color::red);
	}
	s.center(0, 4, kDisplayWidth, page.title, 3, page.titleColor);
	s.right(950, page.rightScale == 3 ? 4 : 7, page.right, page.rightScale, page.rightScale == 3 ? color::white : color::text);
	for (size_t i = 0; i < page.cells.size(); i++) {
		Cell const& cell = page.cells[i];
		int const x = kCells[i];
		if (cell.touched) {
			s.fill(x - 8, 30, width(cell.name, 2) + 16, 21, color::white);
		}
		s.text(x, 34, cell.name, 2, cell.touched ? color::black : cell.choices > 0 ? color::white : color::dim);
		if (cell.alarm) {
			s.fill(x - 4, 53, width(cell.value, 3) + 8, 27, color::red);
		}
		s.text(x, 56, cell.value, 3, cell.alarm ? color::black : cell.valueColor);
		s.text(x, 84, cell.line, 2, cell.lineColor);
		int const w = cell.choices > 0 ? 204 / cell.choices - 4 : 0;
		for (int n = 0; n < cell.choices; n++) {
			if (n == cell.at) {
				s.fill(x + n * (w + 4), 103, w, 8, color::text);
			}
			else {
				s.frame(x + n * (w + 4), 103, w, 8, color::dim);
			}
		}
	}
	if (!page.steps.empty()) {
		s.fill(10, 34, 940, 14, color::trough);
		s.frame(10, 34, 940, 14, color::dim);
		s.fill(12, 36, int(936 * page.done), 10, page.barDim ? color::dim : color::white);
	}
	for (size_t i = 0; i < page.steps.size(); i++) {
		Step const& step = page.steps[i];
		std::string_view const name = export_lines::kSteps[i];
		int const x = kCells[i];
		if (step.now) {
			s.fill(x - 8, 58, width(name, 2) + 16, 21, color::white);
		}
		s.text(x, 62, name, 2, step.now ? color::black : color::dim);
		s.text(x, 84, step.line, 2, step.now ? color::white : color::dim);
	}
	for (Words const& words : page.words) {
		if (words.w > 0) {
			s.center(words.x, words.y, words.w, words.text, words.scale, words.color);
		}
		else {
			s.text(words.x, words.y, words.text, words.scale, words.color);
		}
	}
	for (size_t i = 0; i < page.keys.size(); i++) {
		if (!page.keys[i]) {
			continue;
		}
		Key const& key = *page.keys[i];
		if (key.chosen) {
			s.fill(kKeys[i], kKeyY, kKeyWidth, 20, color::white);
		}
		else {
			s.frame(kKeys[i], kKeyY, kKeyWidth, 20, color::dim);
		}
		s.center(kKeys[i], kKeyY + 3, kKeyWidth, key.words, 2, key.chosen ? color::black : color::white);
		s.center(kKeys[i], kSayY, kKeyWidth, key.over, 2, key.overColor);
	}
}

} // namespace surface::export_page
