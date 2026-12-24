// The file the Push 2's factory colors are kept in (push_palette_file.h).
#include "CppUTest/TestHarness.h"
#include "pretend_push.h"
#include "push_palette_file.h"
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace surface;

TEST_GROUP(PushPaletteFile) {
	void setup() override {
		char name[] = "/tmp/push-palette-XXXXXX";
		CHECK(mkdtemp(name) != nullptr);
		folder = name;
		file = folder + "/push-palette.txt";
	}
	void teardown() override {
		std::filesystem::remove(file);
		std::filesystem::remove(folder);
	}
	std::string text() const {
		std::ostringstream all;
		all << std::ifstream(file).rdbuf();
		return all.str();
	}
	void write(std::string const& all) const { std::ofstream(file) << all; }
	std::string folder;
	std::string file;
};

TEST(PushPaletteFile, WhatIsSavedIsLoadedBack) {
	STRCMP_EQUAL("", push_palette_file::save(file, pretend::kFactory).c_str());
	auto const loaded = push_palette_file::load(file);
	CHECK(loaded.colors == std::optional<PushPalette::Colors>(pretend::kFactory));
	CHECK_FALSE(std::filesystem::exists(file + ".new"));
	// Entry 1 is the pretend Push's first, 255 64 50 with white 2, after the line that says what the file is
	CHECK(text().find("\n1 255 64 50 2\n") != std::string::npos);
}

TEST(PushPaletteFile, WithNoFileThereAreNoColors) {
	auto const loaded = push_palette_file::load(file);
	CHECK_FALSE(loaded.colors.has_value());
	STRCMP_EQUAL(("no file " + file + " yet").c_str(), loaded.line.c_str());
}

// Cut short anywhere, or with a level out of range or a line missing, it is not used.
TEST(PushPaletteFile, ADamagedFileIsNotUsed) {
	push_palette_file::save(file, pretend::kFactory);
	std::string const whole = text();
	for (size_t size = 0; size < whole.size(); size++) {
		write(whole.substr(0, size));
		CHECK_FALSE(push_palette_file::load(file).colors.has_value());
	}
	std::string outOfRange = whole;
	outOfRange.replace(outOfRange.find("1 255 64"), 8, "1 256 64");
	write(outOfRange);
	CHECK_FALSE(push_palette_file::load(file).colors.has_value());
	std::string lineMissing = whole;
	lineMissing.erase(lineMissing.find("1 255 64 50 2\n"), 14);
	write(lineMissing);
	CHECK_FALSE(push_palette_file::load(file).colors.has_value());
}

// Entry 48 is (255, 0, 0) in DeluQ's palette (surface_mapping.h: 16 r + 4 g + b by level).
TEST(PushPaletteFile, AFileWithOneOfDeluQsColorsIsNotUsed) {
	auto colors = pretend::kFactory;
	colors[47] = {255, 0, 0, 84};
	push_palette_file::save(file, colors);
	auto const loaded = push_palette_file::load(file);
	CHECK_FALSE(loaded.colors.has_value());
	STRCMP_EQUAL((file + " holds DeluQ's own colors: not used").c_str(), loaded.line.c_str());
}

TEST(PushPaletteFile, ASaveThatCannotBeMadeSaysWhy) {
	STRCMP_EQUAL("No such file or directory", push_palette_file::save(folder + "/gone/file", pretend::kFactory).c_str());
}
