#include "push_load_question.h"
#include <algorithm>
#include <string_view>

namespace surface::load_view {
namespace {
namespace color = push_page::color;
using push_page::Canvas;

/// Cut to characters, keeping a number at the end (as the HDMI dashboard's shortened()).
std::string shortened(std::string_view name, size_t characters) {
	if (name.size() <= characters) {
		return std::string(name);
	}
	size_t digits = 0;
	while (digits < name.size() && name[name.size() - 1 - digits] >= '0' && name[name.size() - 1 - digits] <= '9') {
		digits++;
	}
	if (digits >= characters) {
		digits = 0;
	}
	return std::string(name.substr(0, characters - digits)) + std::string(name.substr(name.size() - digits));
}

std::string named(auto const& text, size_t characters) {
	return shortened(push_page::upper(text.data()), characters);
}
} // namespace

std::optional<Page> pageOf(load_question::State const& state, int chosen) {
	using load_question::Failed;
	using load_question::Phase;
	Page page;
	std::string const song = named(state.song, 24);
	std::string const toLoad = named(state.toLoad, 24);
	switch (state.phase) {
	case Phase::none: return std::nullopt;
	case Phase::asking:
		page.keys = true;
		page.chosen = std::clamp(chosen, 0, 2);
		page.title = state.failed == Failed::overdubsPending ? "NOT SAVED: OVERDUBS PENDING"
		             : state.failed == Failed::card          ? "NOT SAVED: CHECK THE CARD"
		             : state.failed == Failed::recording     ? "SAVED WITHOUT A RECORDING"
		             : state.neverSaved                      ? "THIS SONG ISN'T SAVED"
		                                                     : song + " ISN'T SAVED";
		page.line = state.neverSaved ? "IT HAS NO FILE YET" : "IT HAS CHANGED SINCE IT WAS LOADED OR SAVED";
		page.toLoad = state.newSong ? "FOR A NEW SONG" : "TO LOAD: " + toLoad;
		page.newSong = state.newSong;
		page.saveAs = state.saveAs[0] != 0 ? "AS " + named(state.saveAs, 16) : "";
		break;
	case Phase::saving:
		page.title = state.saveAs[0] != 0 ? "SAVING " + named(state.saveAs, 16) : "SAVING";
		page.line = state.newSong ? "THEN A NEW SONG" : "THEN LOADING " + toLoad;
		break;
	case Phase::loading:
		if (state.newSong) {
			page.title = "NEW SONG";
			break;
		}
		page.title = "LOADING " + toLoad;
		page.line = !state.playing ? "" : state.neverSaved ? "THE SONG PLAYS ON" : song + " PLAYS ON";
		break;
	case Phase::armed:
		page.title = toLoad;
		page.line = state.loops == 1 ? "STARTS IN 1 LOOP" : "STARTS IN " + std::to_string(state.loops) + " LOOPS";
		page.hint = "TURN MASTER: MORE OR FEWER";
		page.warning = "CHANGES FROM HERE ARE LOST";
		break;
	}
	return page;
}

void render(Page const& page, push_page::Pixels pixels) {
	Canvas const s{pixels};
	s.fill(0, 0, kDisplayWidth, kDisplayHeight, color::black);
	if (!page.keys) {
		s.center(0, 34, kDisplayWidth, page.title, 3, color::white);
		s.center(0, 74, kDisplayWidth, page.line, 2, color::text);
		s.center(0, 98, kDisplayWidth, page.hint, 2, color::dim);
		s.center(0, 122, kDisplayWidth, page.warning, 2, color::amber);
		return;
	}
	s.center(0, 14, kDisplayWidth, page.title, 3, color::white);
	s.center(0, 48, kDisplayWidth, page.line, 2, color::text);
	s.center(0, 70, kDisplayWidth, page.toLoad, 2, color::dim);
	s.center(2, 118, 236, page.saveAs, 2, color::text);
	s.center(362, 118, 236, "LOSES THE CHANGES", 2, color::red);
	for (int i = 0; i < 3; i++) {
		int const x = kChoiceColumns[i] * push_page::kColumnWidth + 2;
		if (i == page.chosen) {
			s.fill(x, 140, 236, 20, color::white);
		}
		else {
			s.frame(x, 140, 236, 20, color::dim);
		}
		s.center(x, 143, 236, (page.newSong ? kNewSongChoices : kChoices)[i], 2, i == page.chosen ? color::black : color::white);
	}
}

} // namespace surface::load_view
