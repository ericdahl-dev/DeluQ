#include "share_sync_popup.h"
#include <algorithm>

namespace share_sync {
namespace {
/// A count as shown: never so long that its line no longer fits (9999 is as many as the card ever holds).
std::string count(unsigned n) {
	return std::to_string(std::min(n, 9999u));
}
} // namespace

std::string popupText(Result const& r) {
	if (r.noShare) {
		return "No share folder";
	}
	if (r.failed) {
		return "Share: sync failed,\nsee log";
	}
	if (r.cardFull > 0) {
		unsigned const total = std::max(r.toCopy, 1u);
		std::string const of = count(std::min(r.copied, 999u)) + " of " + count(std::min(total, 999u));
		return "Share: card full,\n" + of + " copied";
	}
	std::string const copied = "Share: " + count(r.copied) + " copied";
	if (r.skipped() > 0) {
		unsigned const n = r.skipped();
		bool const onlyInUse = n == r.skippedInUse;
		bool const onlyBadName = n == r.skippedBadName;
		bool const onlyCutOff = n == r.skippedCutOff;
		bool const onlyDamaged = n == r.skippedDamaged;
		std::string reason = onlyInUse     ? "in use"
		                     : onlyBadName ? "bad name"
		                     : onlyCutOff  ? "cut off"
		                     : onlyDamaged ? "damaged"
		                                   : "see log";
		if (onlyBadName && n > 9) {
			reason = "see log"; // "10 skipped: bad name" would be a character too many
		}
		std::string const line = n > 99 ? std::string("Skipped: see log") : count(n) + " skipped: " + reason;
		return copied + ",\n" + line;
	}
	if (r.baks > 0) {
		return copied + ",\n" + count(std::min(r.baks, 99u)) + " old kept as .bak";
	}
	return r.copied > 0 ? copied : "Share: nothing new";
}

bool popupAtStart(Result const& r) {
	return !r.noShare && (r.failed || r.copied > 0 || r.cardFull > 0 || r.skipped() > 0 || r.baks > 0);
}

} // namespace share_sync
