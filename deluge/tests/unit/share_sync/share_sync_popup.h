// The share sync's popups (Dex xdxkitf0, the UI Designer's strings): what the firmware's display shows, on the OLED, the
// Push 2's banner and the HDMI screen's. One popup a sync, the most important thing first: failed, card full, skipped,
// .bak, copied. At most 19 characters a line, two lines. File names go to the share's log (SYNC-LOG.TXT), never here.
#pragma once
#include "share_sync.h"
#include <string>

namespace share_sync {

constexpr char const* kSyncing = "Syncing";                 ///< While a sync asked for from the Push 2 runs
constexpr char const* kStopToSync = "Stop to sync share";   ///< Asked for while playing, recording or in a browser
constexpr char const* kNotExported = "Not copied to share"; ///< A save the engine made that didn't reach the share
constexpr char const* kComboHint = "Setup+Rec: WAV take\nSetup+Browse: sync"; ///< Setup tapped alone: both of its combos

/// The popup for a sync that is done.
std::string popupText(Result const& result);
/// Whether a start-up sync is worth a popup: something copied, kept, skipped or failed.
bool popupAtStart(Result const& result);

} // namespace share_sync
