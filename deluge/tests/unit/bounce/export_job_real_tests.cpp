// The export job (firmware/export_job.h) with the exporter itself, deluq-bounce, as a process of its own: what the stand-in in
// export_job_tests.cpp takes for granted.
#include "CppUTest/TestHarness.h"
#include "../headless/song_content.h"
#include "bounce_test_card.h"
#include "export_job.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <thread>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace export_job;
using sampled_song::SongFile;

TEST_GROUP(ExportJobReal) {
	fs::path root, exports;
	State state;
	void setup() override {
		char name[] = "/tmp/export-job-real-XXXXXX";
		root = mkdtemp(name);
		exports = root / "EXPORTS";
		fs::create_directory(root / "temp");
	}
	void teardown() override { fs::remove_all(root); }
	Order order(int bars) {
		std::ofstream(root / "SONG.XML", std::ios::binary) << SongFile(120).synth("type=\"sine\"", "", SongFile::row(69, {{0, 24}}), 384 * bars).text();
		return {.song = "REAL", .songFile = (root / "SONG.XML").string(), .stamp = "20261231-143005", .tracksOf = Of::songView, .tracksSeconds = 2. * bars + 60, .loopsSeconds = 4. * bars + 5};
	}
	Places places() { return {.exporter = DELUQ_BOUNCE, .card = bounceTestCard(), .exports = exports.string(), .temp = (root / "temp").string()}; }
	/// Looks until this is so. An emulated exporter takes its time.
	bool until(ExportJob& job, std::function<bool()> const& so) {
		for (auto const start = std::chrono::steady_clock::now(); std::chrono::steady_clock::now() - start < std::chrono::seconds(120);) {
			job.look(state);
			if (so()) {
				return true;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		return false;
	}
	bool ended() const { return state.phase >= Phase::canceled; }
};

TEST(ExportJobReal, AnExportIsMadeAndItsProgressRises) {
	ExportJob job(places());
	CHECK(job.start(order(2)));
	double most = 0;
	CHECK(until(job, [&] {
		CHECK(state.done >= most);
		most = state.done;
		return ended();
	}));
	CHECK(state.phase == Phase::done);
	STRCMP_EQUAL("REAL-20261231-143005", state.folder.c_str());
	CHECK(state.trackFiles >= 1); // the reverb may have one too
	CHECK(state.loopFiles >= 1);
	CHECK(state.check.empty());
	CHECK(fs::exists(exports / state.folder / "REPORT.TXT"));
	CHECK(fs::is_empty(root / "temp"));
	LONGS_EQUAL(1, std::distance(fs::directory_iterator(exports), {}));
}

TEST(ExportJobReal, TheLoopsAloneAndAnArrangementThatIsntThere) {
	ExportJob job(places());
	Order wanted = order(1);
	wanted.tracksOf = Of::nothing;
	job.start(wanted);
	CHECK(until(job, [&] { return ended(); }));
	CHECK(state.phase == Phase::done);
	LONGS_EQUAL(0, state.trackFiles);
	CHECK(state.loopFiles >= 1);
	wanted.tracksOf = Of::arrangement;
	job.start(wanted);
	CHECK(until(job, [&] { return state.run == 2 && ended(); }));
	CHECK(state.phase == Phase::failed);
	LONGS_EQUAL(1, std::distance(fs::directory_iterator(exports), {}));
}

TEST(ExportJobReal, CanceledWhileItRendersItLeavesNothing) {
	ExportJob job(places());
	job.start(order(64));
	CHECK(until(job, [&] { return ended() || state.at.step == Step::tracks; }));
	job.cancel();
	CHECK(until(job, [&] { return ended(); }));
	CHECK(state.phase == Phase::canceled);
	CHECK(fs::is_empty(exports));
	CHECK(fs::is_empty(root / "temp"));
}

TEST(ExportJobReal, ASongThatCantBeReadIsTheCards) {
	ExportJob job(places());
	Order wanted = order(1);
	std::ofstream(wanted.songFile) << "this is no song";
	job.start(wanted);
	CHECK(until(job, [&] { return ended(); }));
	CHECK(state.phase == Phase::failed);
	CHECK(state.why == Why::card);
	CHECK(fs::is_empty(exports));
}
