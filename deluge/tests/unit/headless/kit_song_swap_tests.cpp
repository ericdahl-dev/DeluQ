// Drums of a kit that are let go, or deleted, while they are still in use: as a song is loaded while another plays (engine
// patch 0057), and as one is saved (engine patch 0058).
// Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "gui/ui/save/save_song_ui.h"
#include "gui/views/instrument_clip_view.h"
#include "gui/views/session_view.h"
#include "host_audio.h"
#include "model/clip/instrument_clip.h"
#include "model/drum/drum.h"
#include "model/instrument/kit.h"
#include "model/note/note_row.h"
#include "playback/playback_handler.h"
#include "processing/sound/sound_drum.h"
#include "serial_test_peer.h"
#include <array>

using namespace sampled_song;

namespace {
/// A synth that plays, and a kit of two drums without notes, its clip off: short ones, or as long as they are held.
std::string withAKit(bool lasting) {
	std::string text = SongFile(200).synth("type=\"sine\"", "", SongFile::row(60, {{0, 90}, {96, 90}})).text();
	std::string drums;
	std::string rows;
	for (int i = 0; i < 2; i++) {
		std::string const n = std::to_string(i);
		drums += "<sound name=\"DRUM" + n + "\" polyphonic=\"poly\" voicePriority=\"1\" mode=\"subtractive\" lpfMode=\"24dB\" "
		         "modFXType=\"none\">\n<osc1 type=\"sine\" />\n<osc2 type=\"sine\" />\n</sound>\n";
		rows += "<noteRow drumIndex=\"" + n
		        + "\">\n<soundParams oscAVolume=\"0x7FFFFFFF\" oscBVolume=\"0x80000000\" volume=\"0x4CCCCCA8\" "
		          "lpfFrequency=\"0x7FFFFFFF\">\n<envelope1 attack=\"0x80000000\" decay=\"0x90000000\" sustain=\""
		        + (lasting ? "0x7FFFFFFF" : "0x80000000") + "\" release=\"0x80000000\" />\n</soundParams>\n</noteRow>\n";
	}
	std::string const kit = "<kit presetName=\"TWO\" presetFolder=\"KITS\">\n<soundSources>\n" + drums
	                        + "</soundSources>\n<selectedDrumIndex>0</selectedDrumIndex>\n</kit>\n";
	std::string const clip =
	    "<instrumentClip inKeyMode=\"0\" yScroll=\"0\" instrumentPresetName=\"TWO\" instrumentPresetFolder=\"KITS\" "
	    "isPlaying=\"0\" isSoloing=\"0\" length=\"384\" section=\"0\" affectEntire=\"0\">\n"
	    "<kitParams volume=\"0x00000000\" pan=\"0x00000000\" />\n<noteRows>\n"
	    + rows + "</noteRows>\n</instrumentClip>\n";
	text.insert(text.find("</instruments>"), kit);
	text.insert(text.find("</sessionClips>"), clip);
	return text;
}
/// That song, playing, with the kit's clip up.
class KitUp {
public:
	explicit KitUp(bool lasting) {
		mountTheCard();
		std::string const text = withAKit(lasting);
		writeCardFile("SONGS/KITSWAP.XML", text.data(), text.size());
		loadSong("SONGS/KITSWAP.XML");
		clip = static_cast<InstrumentClip*>(currentSong->sessionClips.getClipAtIndex(1));
		CHECK(clip->output->type == OutputType::KIT);
		kit = static_cast<Kit*>(clip->output);
		currentSong->setCurrentClip(clip);
		changeRootUI(&instrumentClipView);
		CHECK(host_audio::start("null"));
		playbackHandler.setupPlaybackUsingInternalClock();
		run(20);
	}
	void run(int hundredths) {
		for (int i = 0; i < hundredths; i++) {
			serial_test_peer::drainAll(pic_, UART_ITEM_PIC);
			serial_test_peer::drainAll(pic_, UART_ITEM_PIC_PADS);
			host_main::run(0.01);
		}
	}
	Kit* kit = nullptr;
	InstrumentClip* clip = nullptr;

private:
	serial_ports::Plug pic_{serial_ports::Item::pic};
};
} // namespace

TEST_GROUP(KitSongSwap) {
	void teardown() override {
		if (playbackHandler.isEitherClockActive()) {
			playbackHandler.endPlayback();
		}
		host_audio::stop();
	}
};

// To make room for the song that loads, what won't sound any more of the one that plays is deleted, a kit's rows among it,
// but not its drums; which are let go as the songs swap. Two pads held: the second's drum is the one the gold knobs turn, which is kept with its row; the first's isn't.
TEST(KitSongSwap, ADrumHeldThatHasDiedAwayIsLetGo) {
	if (noRealCard()) {
		return;
	}
	KitUp up(false);
	auto* const drum = static_cast<SoundDrum*>(up.kit->firstDrum);
	instrumentClipView.padAction(kDisplayWidth + 1, 0, 127); // their audition pads, held to the end
	up.run(2);
	instrumentClipView.padAction(kDisplayWidth + 1, 1, 127);
	CHECK(drum->auditioned);
	POINTERS_EQUAL(drum->next, up.kit->selectedDrum);
	for (int i = 0; i < 1500 && !drum->skippingRendering; i++) {
		up.run(1);
	}
	CHECK(drum->skippingRendering); // it has died away
	CHECK(drum->auditioned);
	CHECK(playbackHandler.isEitherClockActive());
	std::string const next = SongFile(200).synth("type=\"sine\"", "", SongFile::row(62, {{0, 90}})).text();
	writeCardFile("SONGS/NEXT.XML", next.data(), next.size());
	loadSong("SONGS/NEXT.XML"); // and returns once it plays
	STRCMP_EQUAL("NEXT", currentSong->name.get());
	up.run(5);
	changeRootUI(&sessionView);
}

// A drum that sounds, and its row deleted: it is no more heard, but stayed on the kit's list of drums to render. The song
// saved deletes it, as no clip has it (engine patch 0058).
TEST(KitSongSwap, ASaveDeletesADrumWhoseRowWentWhileItSounded) {
	if (noRealCard()) {
		return;
	}
	KitUp up(true);
	Drum* const drum = up.kit->firstDrum;
	Drum* const other = drum->next;
	instrumentClipView.padAction(kDisplayWidth + 1, 0, 127);
	up.run(5);
	CHECK(up.kit->drumsWithRenderingActive.searchExact((int32_t)drum) != -1);
	alignas(8) std::array<char, MODEL_STACK_MAX_SIZE> memory{};
	up.clip->deleteNoteRow(setupModelStackWithSong(memory.data(), currentSong)->addTimelineCounter(up.clip), 0);
	up.run(5);
	CHECK(openUI(&saveSongUI));
	saveSongUI.enteredText.set("ROWGONE");
	CHECK(saveSongUI.performSave(true));
	POINTERS_EQUAL(other, up.kit->firstDrum);
	POINTERS_EQUAL(nullptr, other->next);
	up.run(5);
	instrumentClipView.padAction(kDisplayWidth + 1, 0, 0);
	changeRootUI(&sessionView);
}
