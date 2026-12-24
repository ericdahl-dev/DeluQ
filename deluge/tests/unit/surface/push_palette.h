// The Push 2's LED palette over a run (Dex 1ju3sf73): its entries 1 to 63 read, set to the Deluge's colors
// (mapping::delugeEntryColor()), and put back at the stop. Pure: messages in, messages out.
//
// What is put back is the Push 2's factory colors, whenever they are known: given (the copy the runner keeps in a file,
// push_palette_file.h), or read in this run. The Push 2 has no command that brings them back or says whether it holds
// them, and it keeps DeluQ's colors when a run is killed. So a read is taken for the factory's only if not one entry
// holds DeluQ's color for it. One is enough to refuse it: the factory colors have none (the pretend Push 2's, which are
// a real one's), and a set or a restore that was cut short, or lost messages, leave some anywhere in the palette.
#pragma once
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace surface {

class PushPalette {
public:
	/// The entries DeluQ changes, 1 to 63, at index entry - 1: r, g, b and w, 0 to 255.
	static constexpr int kEntries = 63;
	using Colors = std::array<std::array<uint8_t, 4>, kEntries>;
	using Messages = std::vector<std::vector<uint8_t>>;

	/// How many of the entries hold DeluQ's color, in r, g and b (DeluQ leaves w as it is).
	static int delugeEntries(Colors const& colors);

	/// factory: the Push 2's factory colors, if they are known. Ones with a color of DeluQ's in them are not taken.
	explicit PushPalette(std::optional<Colors> factory = std::nullopt);

	/// A port opened: nothing is known of what this Push 2 holds (it may have been switched off and on), so its entries
	/// are read afresh, one at a time.
	void start(Messages& out);
	/// A sysex message from the Push 2. Whether it ended the read: DeluQ's colors are then set.
	bool fromPush(std::span<uint8_t const> message, Messages& out);
	/// No reply for a while: asks for the entry again, at most kRetries times an entry, then gives the read up, and the
	/// palette is left as it is. Whether it gave up now.
	bool retry(Messages& out);
	static constexpr int kRetries = 3;
	/// The clean stop: the factory colors put back, wherever the start had got to. With none known, what DeluQ changed
	/// is put back as it was read, from the read with the fewest of DeluQ's colors; if every read was all DeluQ's, there
	/// is nothing to put back.
	void stop(Messages& out);

	/// The entry whose reply is awaited, or 0 for none.
	uint8_t awaited() const { return awaited_; }
	bool gaveUp() const { return gaveUp_; }
	/// Whether DeluQ's colors are in the Push 2, on this port.
	bool set() const { return set_; }
	/// The Push 2's factory colors, given or read; none if they aren't known yet.
	std::optional<Colors> const& factory() const { return factory_; }
	/// How many entries of the last whole read held DeluQ's colors.
	int delugeEntriesRead() const { return delugeEntriesRead_; }

private:
	void ask(Messages& out) const;

	std::optional<Colors> factory_;
	std::optional<Colors> found_; ///< With no factory colors known: the read with the fewest of DeluQ's colors
	Colors read_{};               ///< The read under way, or the last one
	uint8_t awaited_ = 0;
	int retries_ = 0; ///< Times the awaited entry has been asked for again
	bool gaveUp_ = false;
	bool set_ = false;
	int delugeEntriesRead_ = 0;
};

} // namespace surface
