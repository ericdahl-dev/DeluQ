// The share sync in the engine (Dex xdxkitf0): the share folder (DELUQ_SHARE, a Samba share on the UNO Q) and the card
// kept in step at their boundaries, all on the firmware's thread, through the firmware's own FatFs (the card image is
// opened once, by host_card.cpp, and FatFs caches it: nothing outside the engine may write it while it runs).
// - At start (atStart()): after the card is mounted, before the card's song loads, the card's side, all at once, so a
//   new SONGS/HEADLESS.XML from the share is the one that loads. Then, from the first tick, the share's side (the
//   card's files copied into the share, which after a deploy may be many) in steps while the song plays. Logged; one
//   popup when both are done, only if something happened.
// - Asked for from the Push 2 (share_sync_request.h): refused while playing, recording or in a browser ("Stop to sync
//   share"); else run in steps between the main loop's slices, with "Syncing" showing, then one popup of what it did.
//   Play pressed while it runs: it waits until the song stops.
// - Each save the engine makes (a song, a preset, a recording moved into place) is copied into the share once the card
//   has been quiet for a moment: the firmware's f_open, f_close and f_rename are wrapped at link time (ld --wrap, in the
//   headless profile), which note the paths written in the synced folders. No popup unless it doesn't get there: if a
//   computer is writing the share's file it is tried again first.
// What the engine has loaded is never written over: the audio file manager's samples, and the song open.
#pragma once
#include "share_sync.h"
#include <functional>
#include <string>

namespace share_sync_engine {

constexpr unsigned kRetries = 3;

struct Settings {
	std::string shareRoot; ///< Empty: the share sync is off
	std::function<void(std::string const&)> log;
	/// How long the card must have had no new save before an export starts.
	double quietSeconds = 1.0;
	/// The most a step of a sync between two slices takes. The codec's ring is 2.9 ms.
	double stepSeconds = 0.001;
	/// An export that found the share's file being written, or just changed, is tried again after this long, then after twice
	/// as long, and so on, kRetries times; then the player is told.
	double retrySeconds = 10.0;
	/// As the engine stops, a share that doesn't answer one call for this long is given up, and exports that take longer than
	/// this in all: takes and settings are saved after them, and systemd ends the engine after 90 s.
	double stopCallSeconds = 10.0;
	double stopSeconds = 45.0;
};

/// The firmware's thread, before atStart(). Settings with no share root turn it off.
void configure(Settings settings);
bool configured();

/// The firmware's thread, the card mounted, before the song loads: the card's side of a whole sync, at once.
share_sync::Result atStart();

/// The firmware's thread, between two slices of the main loop: a sync asked for, exports due, the next step of the one
/// running, a popup that waited for the display.
void tick();

/// Whether a sync is running or asked for: the main loop then runs in short slices, so its steps come often. (Saves
/// waiting to be exported wait for the next tick as it comes.)
bool busy();
/// Whether saves wait to be exported.
bool savesWaiting();
/// The engine stopping (the firmware's thread, the card still open): an export under way is finished and saves
/// waiting are exported, at once, unless the share hangs (Settings::stopCallSeconds; the next start's sync takes them); a whole sync running is dropped (the next one does its work again).
void finishWaiting();

/// The last sync that finished (start-up, asked for or an export).
share_sync::Result const& lastResult();

} // namespace share_sync_engine
