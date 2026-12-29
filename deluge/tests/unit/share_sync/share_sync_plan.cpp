#include "share_sync_plan.h"
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <map>

namespace share_sync {
namespace {
constexpr std::string_view kHeader = "deluq-sync 1";

/// Reads one number from the front of text, then the tab after it.
template <typename T>
bool take(std::string_view& text, T& value, int base = 10) {
	auto const [end, error] = std::from_chars(text.data(), text.data() + text.size(), value, base);
	if (error != std::errc{} || end == text.data() + text.size() || *end != '\t') {
		return false;
	}
	text.remove_prefix(end - text.data() + 1);
	return true;
}

bool hiddenOrJunk(std::string_view part) {
	if (part.starts_with('.')) { // .DS_Store, ._ files, .Trashes, our own
		return true;
	}
	std::string const upper = key(part);
	return upper == "THUMBS.DB" || upper == "DESKTOP.INI";
}

/// What the planner knows of one path.
struct Path {
	std::vector<ShareFile const*> share; ///< More than one: names that clash but for case
	CardFile const* card = nullptr;
	Known const* known = nullptr;
};

/// A card image the last sync didn't see: the manifest's serial isn't this card's. No manifest is no new card.
bool newCardOf(Input const& input) {
	return input.manifest.cardSerial.has_value() && *input.manifest.cardSerial != input.cardSerial;
}

bool shareStampChanged(ShareFile const& s, Known const& k) {
	return s.size != k.shareSize || s.mtimeNs != k.shareMtimeNs;
}
bool cardStampChanged(CardFile const& c, Known const& k, bool newCard) {
	return newCard || c.written || c.size != k.cardSize || c.fatTime != k.cardFatTime;
}
} // namespace

std::string Manifest::header() const {
	std::string out(kHeader);
	if (cardSerial) {
		char serial[16];
		std::snprintf(serial, sizeof(serial), " %08X", *cardSerial);
		out += serial;
	}
	return out + "\n";
}

std::string Manifest::line(Known const& k) {
	char line[128];
	std::snprintf(line, sizeof(line), "%016llX\t%llu\t%lld\t%llu\t%08X\t", (unsigned long long)k.hash,
	              (unsigned long long)k.shareSize, (long long)k.shareMtimeNs, (unsigned long long)k.cardSize,
	              k.cardFatTime);
	return line + k.path + "\n";
}

std::string Manifest::text() const {
	std::string out = header();
	for (auto const& k : files) {
		out += line(k);
	}
	return out;
}

bool Manifest::readLine(std::string_view line, bool first) {
	if (first) {
		if (!line.starts_with(kHeader)) {
			return false; // not ours, or another version
		}
		std::string_view serial = line.substr(kHeader.size());
		uint32_t value = 0;
		if (serial.size() == 9 && serial[0] == ' '
		    && std::from_chars(serial.data() + 1, serial.data() + 9, value, 16).ec == std::errc{}) {
			cardSerial = value;
		}
		return true;
	}
	Known k;
	if (take(line, k.hash, 16) && take(line, k.shareSize) && take(line, k.shareMtimeNs) && take(line, k.cardSize)
	    && take(line, k.cardFatTime, 16) && !line.empty()) {
		k.path = std::string(line);
		put(std::move(k));
	}
	return true;
}

Manifest Manifest::parse(std::string_view text) {
	Manifest m;
	bool first = true;
	while (!text.empty()) {
		size_t const end = text.find('\n');
		std::string_view const line = text.substr(0, end);
		text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
		if (!m.readLine(line, first)) {
			return {};
		}
		first = false;
	}
	return m;
}

Known const* Manifest::find(std::string_view path) const {
	auto const at = byKey.find(key(path));
	return at == byKey.end() ? nullptr : &files[at->second];
}

Known* Manifest::find(std::string_view path) {
	auto const at = byKey.find(key(path));
	return at == byKey.end() ? nullptr : &files[at->second];
}

void Manifest::put(Known known) {
	auto const [at, added] = byKey.try_emplace(key(known.path), files.size());
	if (added) {
		files.push_back(std::move(known));
	}
	else {
		files[at->second] = std::move(known);
	}
}

std::string key(std::string_view path) {
	std::string out(path);
	for (char& c : out) {
		if (c >= 'a' && c <= 'z') {
			c = char(c - 'a' + 'A');
		}
	}
	return out;
}

bool fatName(std::string_view path) {
	if (path.empty() || path.size() > 255) {
		return false;
	}
	size_t start = 0;
	while (start <= path.size()) {
		size_t end = path.find('/', start);
		if (end == std::string_view::npos) {
			end = path.size();
		}
		std::string_view const part = path.substr(start, end - start);
		if (part.empty() || part.back() == '.' || part.back() == ' ' || hiddenOrJunk(part)) {
			return false;
		}
		for (unsigned char const c : part) {
			if (c < 0x20 || c >= 0x7F || std::string_view("\"*:<>?\\|").find(char(c)) != std::string_view::npos) {
				return false;
			}
		}
		start = end + 1;
	}
	return true;
}

namespace {
std::map<std::string, Path> gather(Input const& input) {
	std::map<std::string, Path> paths;
	for (auto const& s : input.share) {
		paths[key(s.path)].share.push_back(&s);
	}
	for (auto const& c : input.card) {
		paths[key(c.path)].card = &c;
	}
	for (auto& [k, p] : paths) {
		p.known = input.noLastSync ? nullptr : input.manifest.find(k);
		std::sort(p.share.begin(), p.share.end(), [](auto* a, auto* b) { return a->path < b->path; });
	}
	return paths;
}
} // namespace

Needed hashesNeeded(Input const& input) {
	bool const newCard = newCardOf(input);
	Needed needed;
	for (auto const& [k, p] : gather(input)) {
		if (p.share.size() != 1 || p.card == nullptr) {
			continue; // one side only (or a clash): copied without comparing
		}
		ShareFile const& s = *p.share[0];
		CardFile const& c = *p.card;
		if (p.known == nullptr || shareStampChanged(s, *p.known)) {
			needed.share.push_back(s.path);
		}
		if (p.known == nullptr || cardStampChanged(c, *p.known, newCard)) {
			needed.card.push_back(c.path);
		}
	}
	return needed;
}

std::vector<Action> plan(Input const& input) {
	bool const newCard = newCardOf(input);
	std::vector<Action> actions;
	for (auto const& [k, p] : gather(input)) {
		if (p.share.size() > 1) { // FAT would take them for one file
			for (auto const* s : p.share) {
				actions.push_back({.op = Op::skip, .path = s->path, .why = Skip::badName});
			}
			continue;
		}
		ShareFile const* s = p.share.empty() ? nullptr : p.share[0];
		CardFile const* c = p.card;
		std::string const& path = s != nullptr ? s->path : c->path;
		auto skip = [&](Skip why) { actions.push_back({.op = Op::skip, .path = path, .why = why}); };
		if (!fatName(path) || (c != nullptr && !fatName(c->path))) {
			skip(Skip::badName);
			continue;
		}
		// Still being copied in: changed in the last few seconds (a file the last sync left as it is, isn't).
		// (A time in the future, a clock set late at boot, isn't: the copy checks again that it hasn't changed.)
		int64_t const age = s != nullptr ? input.nowNs - s->mtimeNs : 0;
		if (s != nullptr && age >= 0 && age < kSettleNs && (p.known == nullptr || shareStampChanged(*s, *p.known))) {
			skip(Skip::busy);
			continue;
		}
		Op op = Op::same;
		bool keepBak = false;
		if (c == nullptr) {
			op = Op::toCard;
		}
		else if (s == nullptr) {
			op = Op::toShare;
		}
		else if (s->hash && c->hash && *s->hash == *c->hash) {
			op = Op::same;
		}
		else {
			Known const* known = p.known;
			bool const shareChanged =
			    known == nullptr || (shareStampChanged(*s, *known) && (!s->hash || *s->hash != known->hash));
			// A card file hashed is changed by its content (an export hashes what it saved: FAT's time is to 2 s).
			bool const cardChanged = known == nullptr
			                         || (c->hash ? *c->hash != known->hash : cardStampChanged(*c, *known, newCard));
			bool const waits = known != nullptr && known->cardFatTime == kStartSongWaits;
			if ((newCard || waits) && cardChanged) {
				bool const startSong = k == kStartSong;
				op = startSong ? Op::toShare : Op::toCard;
				keepBak = startSong;
				if (newCard && input.cardStarted && !startSong) { // perhaps the player's
					keepBak = true;
					if (c->fatTime >= *input.cardStarted) {
						op = s->mtimeNs >= c->mtimeNs ? Op::toCard : Op::toShare;
					}
				}
			}
			else if (shareChanged && !cardChanged) {
				op = Op::toCard;
			}
			else if (cardChanged && !shareChanged) {
				op = Op::toShare;
			}
			else if (shareChanged && cardChanged) {
				op = s->mtimeNs >= c->mtimeNs ? Op::toCard : Op::toShare;
				keepBak = true;
			}
		}
		if (op == Op::toCard && input.inUse.contains(k)) {
			skip(Skip::inUse);
			continue;
		}
		actions.push_back({.op = op, .path = path, .keepBak = keepBak});
	}
	return actions;
}

} // namespace share_sync
