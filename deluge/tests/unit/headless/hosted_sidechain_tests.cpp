// A hit of a sound played by a hosted engine (DRUM and the rest, engine patch 0019) ducks what the sidechain ducks, by its
// SEND TO SIDECHAIN, as any other sound's does (engine patch 0067). A silent kick on one track, a held note on another.
#include "sampled_song.h"

using namespace sampled_song;

namespace {
constexpr char const* kPlain = "mode=\"subtractive\"";
constexpr char const* kDrum = "mode=\"fm\" hostedEngine=\"drum\"";
constexpr char const* kSend = " sideChainSend=\"2147483647\"";

/// How loud the held note is just after the kick, against just before it: 1 is no ducking. The kick is on the second beat.
double afterTheKick(std::string const& kick, bool cable) {
	std::string text = SongFile(120)
	                       .synth("type=\"sine\"", "", SongFile::row(36, {{96, 24}}), 384, kick)
	                       .synth("type=\"sine\"", "", SongFile::row(69, {{0, 384}}))
	                       .text();
	std::string const volume = "volume=\"0x4CCCCCA8\"";
	text.replace(text.find(volume), volume.size(), "volume=\"0x80000000\""); // the kick's own sound isn't to be heard
	if (cable) {
		std::string const end = "</soundParams>";
		text.insert(text.rfind(end), "<patchCables>\n<patchCable source=\"compressor\" destination=\"volumePostReverbSend\" "
		                             "amount=\"0x3FFFFFE8\" />\n</patchCables>\n");
	}
	mountTheCard();
	writeCardFile("SONGS/DELUQTST.XML", text.data(), text.size());
	loadSong(std::string("SONGS/DELUQTST.XML"));
	Playing playing;
	playing.render(0.7);
	double const before = playing.heard.rms(0.3, 0.48);
	CHECK(before > 0.001);
	return playing.heard.rms(0.505, 0.53) / before;
}
bool noCard() {
	return std::getenv("HEADLESS_CARD") == nullptr;
}
} // namespace

TEST_GROUP(HostedSidechain) {};

TEST(HostedSidechain, ADrumsHitDucksASoundThatHasTheCable) {
	if (noCard()) {
		return;
	}
	double const plain = afterTheKick(std::string(kPlain) + kSend, true);
	double const drum = afterTheKick(std::string(kDrum) + kSend, true);
	CHECK_TEXT(plain < 0.7, ("a plain kick: " + std::to_string(plain)).c_str());
	DOUBLES_EQUAL_TEXT(plain, drum, 0.02, "a DRUM kick ducks as much as a plain one");
}

TEST(HostedSidechain, NotWithoutTheCableOrWithoutASend) {
	if (noCard()) {
		return;
	}
	for (char const* const kick : {kPlain, kDrum}) {
		DOUBLES_EQUAL_TEXT(1, afterTheKick(std::string(kick) + kSend, false), 0.02, kick);
		DOUBLES_EQUAL_TEXT(1, afterTheKick(kick, true), 0.02, kick);
	}
}
