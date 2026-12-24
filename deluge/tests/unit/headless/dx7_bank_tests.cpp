// DX7 banks (.syx) opened in the Deluge's own browser for them (gui/ui/browser/dx_browser.h), from the card's DX7
// folder: a good bank's voices, and files that are too long, too short, cut off, random, or out of range. The share
// sync puts whatever is in the share's DX7 folder there (Dex zrpaae49), so none of them may end the engine or write
// outside its own memory: a bad one shows the Deluge's error popup and leaves the browser open. Engine patch 0013.
//
// Every bank here is made here: nothing of Yamaha's, or of the Deluge's factory card, is used.
#include "CppUTest/TestHarness.h"
#include "boot_once.h" // before the firmware's headers, whose printf.h it can't come after
#include "allocator_blocks.h"
#include "gui/menu_item/dx/cartridge.h"
#include "gui/ui/browser/dx_browser.h"
#include "gui/ui/sound_editor.h"
#include "gui/ui/ui.h"
#include "hid/display/display.h"
#include "popup_text.h"
#include "preset_from_the_card.h"
#include "spectrum.h"
#include "storage/DX7Cartridge.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <random>
#include <string>
#include <vector>
#undef printf

using deluge::gui::menu_item::dxCartridge;

namespace {
using Bytes = std::vector<uint8_t>;
constexpr char const* kBank = "DX7/DELUQTST/BANK.SYX";
constexpr size_t kBankBytes = 4104; ///< 32 voices
constexpr size_t kVoiceBytes = 163; ///< One voice

/// A sysex message as a DX7 sends it: its header, the data, the checksum and the end.
Bytes message(uint8_t format, Bytes const& data) {
	Bytes out{0xF0, 0x43, 0x00, format, uint8_t(data.size() >> 7), uint8_t(data.size() & 0x7F)};
	out.insert(out.end(), data.begin(), data.end());
	int sum = 0;
	for (uint8_t const byte : data) {
		sum -= byte;
	}
	out.push_back(sum & 0x7F);
	out.push_back(0xF7);
	return out;
}
/// A bank of 32 voices, each a steady sine at the note's pitch (its first operator alone), named VOICE 1 to VOICE 32.
Bytes goodBank() {
	Bytes data;
	for (int voice = 0; voice < 32; voice++) {
		std::array<uint8_t, 128> packed{};
		for (int op = 0; op < 6; op++) {
			std::fill_n(&packed[op * 17], 7, 99); // rates, and levels 1-3
			packed[op * 17 + 12] = 7 << 3;        // detune: none
			packed[op * 17 + 14] = op == 5 ? 99 : 0;
			packed[op * 17 + 15] = 1 << 1; // coarse: the note's pitch
		}
		std::fill_n(&packed[102], 4, 99); // the pitch envelope: no bend
		std::fill_n(&packed[106], 4, 50);
		packed[111] = 1 << 3; // the operators' phases start together
		packed[117] = 24;     // no transpose
		std::string name = "VOICE " + std::to_string(voice + 1);
		name.resize(10, ' ');
		std::copy(name.begin(), name.end(), &packed[118]);
		data.insert(data.end(), packed.begin(), packed.end());
	}
	return message(9, data);
}
/// The most a DX7 has for each byte of a voice (its own sysex documentation), the ten of the name last.
uint8_t mostOf(size_t byte) {
	static constexpr std::array<uint8_t, 21> kOperator{99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
	                                                   3,  3,  7,  3,  7,  99, 1,  31, 99, 14};
	static constexpr std::array<uint8_t, 19> kRest{99, 99, 99, 99, 99, 99, 99, 99, 31, 7,
	                                               1,  99, 99, 99, 99, 1,  5,  7,  48};
	return byte < 126 ? kOperator[byte % 21] : byte < 145 ? kRest[byte - 126] : 127;
}

/// A DX7 synth being edited, with the DX7 browser open on a folder that holds one file.
class Browsing {
public:
	explicit Browsing(Bytes const& file) : preset_((mountTheCard(), "DXBANK"), presetXml(kDx7Osc, "0x00000000")) {
		makeFolder("DX7");
		makeFolder("DX7/DELUQTST");
		writeToCard(kBank, file.data(), file.size());
		display->cancelPopup();
		currentSong->setCurrentClip(preset_.synth->getActiveClip());
		CHECK(soundEditor.setup(preset_.synth->getActiveClip(), &dxCartridge));
		soundEditor.currentSound = preset_.synth;
		soundEditor.currentSource = &preset_.synth->sources[0];
		CHECK(openUI(&dxBrowser));
		CHECK(dxBrowser.goIntoFolder("DELUQTST") == Error::NONE);
	}
	~Browsing() {
		if (getCurrentUI() == &dxBrowser) {
			dxBrowser.close();
		}
		soundEditor.currentSound = nullptr;
		soundEditor.currentSource = nullptr;
		display->cancelPopup();
		f_unlink(kBank);
	}
	Browsing(Browsing const&) = delete;
	Browsing& operator=(Browsing const&) = delete;

	/// The file opened, as the select knob's push does. Whether the voices' menu is there: else the browser still is.
	bool open() {
		dxBrowser.enterKeyPress();
		return getCurrentUI() != &dxBrowser;
	}
	/// Every voice of the open bank chosen and played. How many there were.
	int playEveryVoice() {
		dxCartridge.loadPatch();
		int const voices = dxCartridge.pd->numPatches();
		for (int voice = 0; voice < voices; voice++) {
			checkRanges();
			preset_.play(57, 1024);
			dxCartridge.selectEncoderAction(1);
		}
		return voices;
	}
	void checkRanges() {
		for (size_t i = 0; i < 155; i++) {
			// A bank's bytes are masked to the bits they have there, which can hold more than a DX7 uses: no harm, but
			// for the algorithm, which picks a row of a table.
			bool const masked = dxCartridge.pd->isCartridge() && i != 134;
			uint8_t const most = masked ? 127 : mostOf(i);
			CHECK_TEXT(params()[i] <= most, ("byte " + std::to_string(i)).c_str());
		}
	}
	uint8_t const* params() { return preset_.synth->sources[0].dxPatch->params; }
	PresetFromTheCard& preset() { return preset_; }

private:
	static constexpr char const* kDx7Osc = "type=\"dx7\" transpose=\"0\" cents=\"0\" retrigPhase=\"0\"";
	PresetFromTheCard preset_;
};

/// The Deluge's memory around where a bank is read to: blocks of a bank's buffer's size with one like it free between
/// each two, so that what is written past a buffer's end lands in one of these.
class Neighbors {
public:
	Neighbors() {
		for (int i = 0; i < 100; i++) {
			void* const block = GeneralMemoryAllocator::get().allocLowSpeed(kBuffer);
			CHECK(block != nullptr);
			(i % 2 == 0 ? kept_ : freed_).push_back(block);
			std::fill_n(static_cast<uint8_t*>(block), kBuffer, 0xA5);
		}
		freed_.release();
	}
	[[nodiscard]] bool untouched() const {
		return std::all_of(kept_.begin(), kept_.end(), [](void* block) {
			auto const* const bytes = static_cast<uint8_t const*>(block);
			return std::all_of(bytes, bytes + kBuffer, [](uint8_t byte) { return byte == 0xA5; });
		});
	}

private:
	static constexpr size_t kBuffer = 8192;
	Blocks kept_;
	Blocks freed_;
};

std::string popupShown() {
	return popup_text::slot().read().text.data();
}
/// The file is refused, with this popup, and the browser is still open.
void refused(Bytes const& file, char const* why) {
	Browsing browsing(file);
	CHECK_FALSE(browsing.open());
	STRCMP_CONTAINS(why, popupShown().c_str());
}
} // namespace

TEST_GROUP(Dx7Bank){};

TEST(Dx7Bank, AGoodBanksVoicesAreListedAndPlay) {
	if (noCard()) {
		return;
	}
	Browsing browsing(goodBank());
	CHECK(browsing.open());
	STRCMP_EQUAL("", popupShown().c_str());
	char name[11];
	dxCartridge.pd->getProgramName(31, name);
	STRCMP_EQUAL("VOICE 32", name);
	CHECK_EQUAL(32, browsing.playEveryVoice());
	Spectrum const spectrum(browsing.preset().play(57));
	CHECK(spectrum.peak() > 1 << 20);
	DOUBLES_EQUAL(0, spectrum.centsFrom(frequencyOf(57)), 2);
}

// Longer than the 8 KiB a bank is read into: the rest of the file is left unread, not written over other memory.
TEST(Dx7Bank, AFileOver8KiBWritesOverNothing) {
	if (noCard()) {
		return;
	}
	Bytes file = goodBank();
	file.resize(20000, 0x55);
	{
		Browsing browsing(file);
		Neighbors const neighbors;
		CHECK(browsing.open()); // a bank with more after it still opens
		CHECK(neighbors.untouched());
		CHECK_EQUAL(32, dxCartridge.pd->numPatches());
	}
	refused(Bytes(300000, 0xF0), "no sysex end");
}

TEST(Dx7Bank, AFileTooShortForAVoiceIsRefused) {
	if (noCard()) {
		return;
	}
	Bytes const voice = message(0, Bytes(155, 1));
	for (size_t const size : {0, 1, 6, 162}) {
		refused(Bytes(voice.begin(), voice.begin() + size), "too small");
	}
}

TEST(Dx7Bank, ATruncatedBankIsRefused) {
	if (noCard()) {
		return;
	}
	Bytes const bank = goodBank();
	refused(Bytes(bank.begin(), bank.begin() + 2000), "no sysex end");
	refused(Bytes(bank.begin(), bank.end() - 1), "no sysex end");
	refused(Bytes(bank.begin() + 1, bank.begin() + 300), "no sysex start");
	Bytes cut(bank.begin(), bank.begin() + 2000);
	cut.push_back(0xF7);
	refused(cut, "invalid length");
	// One voice's worth of bytes that says it is a bank of 32.
	refused(message(9, Bytes(155, 1)), "invalid length");
}

TEST(Dx7Bank, AVoiceWithEveryByteOutOfRangeIsBroughtIntoRangeAndPlays) {
	if (noCard()) {
		return;
	}
	for (uint8_t const byte : {0x7F, 0x80, 0xFF}) {
		Browsing browsing(message(0, Bytes(155, byte)));
		CHECK(browsing.open());
		CHECK_EQUAL(1, browsing.playEveryVoice());
	}
	// And one in range is taken as it is.
	Bytes good;
	for (size_t i = 0; i < 155; i++) {
		good.push_back(i < 145 ? mostOf(i) : 'A');
	}
	Browsing browsing(message(0, good));
	CHECK(browsing.open());
	dxCartridge.loadPatch();
	CHECK(std::equal(good.begin(), good.end(), browsing.params()));
}

TEST(Dx7Bank, RandomBytesNeverEndTheEngine) {
	if (noCard()) {
		return;
	}
	std::minstd_rand random(1983);
	int opened = 0;
	for (int i = 0; i < 60; i++) {
		// Bare noise of any length, or noise inside a bank's or a voice's own header and end, which gets further.
		size_t const size = i % 3 == 0 ? random() % 12000 : i % 3 == 1 ? kBankBytes : kVoiceBytes;
		Bytes file(size);
		std::generate(file.begin(), file.end(), [&random] { return uint8_t(random() >> 8); });
		if (i % 3 != 0) {
			std::replace(file.begin(), file.end(), uint8_t(0xF7), uint8_t(0xF6));
			std::copy_n((i % 3 == 1 ? goodBank() : message(0, Bytes(155))).begin(), 6, file.begin());
			file.back() = 0xF7;
		}
		Browsing browsing(file);
		if (browsing.open()) {
			opened++;
			browsing.playEveryVoice();
		}
		else {
			CHECK(!popupShown().empty());
		}
	}
	CHECK(opened >= 40); // a wrong checksum alone doesn't stop one: many old banks have one
}
