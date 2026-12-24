// The Push 2's factory colors (push_palette.h) kept in a file over a restart: deluq's is DELUQ_PUSH_PALETTE
// (../headless/deluq_instance.h). Text: a first line saying what it is, a line for each entry 1 to 63 (its number, then
// red, green, blue and white, 0 to 255), and a last line, "end", so a file cut short shows.
#pragma once
#include "push_palette.h"
#include <optional>
#include <string>

namespace surface::push_palette_file {
struct Loaded {
	std::optional<PushPalette::Colors> colors; ///< None: no file, or one that isn't whole or holds a color of DeluQ's
	std::string line;                          ///< What was found, for the log
};
Loaded load(std::string const& file);

/// Writes the colors: a new file beside the old one, synced, then renamed over it, so the power going leaves the old file
/// or the new one, whole. Its folder must be there. Waits for the disk. What went wrong, or nothing.
std::string save(std::string const& file, PushPalette::Colors const& colors);
} // namespace surface::push_palette_file
