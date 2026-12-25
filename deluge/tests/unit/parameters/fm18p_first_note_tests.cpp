// What the first note of a loaded FM1-8P tone sounds like against the same note later, and how long that lasts:
// a measurement, not a gate. It prints a table and checks only that the tones play. Run it alone with
//   ParameterTests -g Fm18pFirstNote -v
// Note 60, velocity 100, every tone of the factory bank. A level is the loudest sample of a window, in dB under the
// engine's own full scale (int16 times 2^kOutputShift, as Fm18p::renderAdd gives it).
//   first50   the first 50 ms of the note;  rest   the same note from 50 ms to 1.05 s;
//   later     the same note struck again after its release and 12 s of rest (loudest sample of its first 1.05 s).
// A case's figures are first50 over `later` and first50 over `rest`, in dB; a case is "over" a tone when either is
// above 3 dB. The cases, each on a new engine:
//   0 ms .. 100 ms  load the record (Slot::loadRecordText, as a file load does), render that long, then the note
//   100 ms          the same, kept as a case of its own: "load, render 100 ms and throw it away, then the note"
//   glide off       fm1-8p's way around: setting_glide 0, every param, one block of silence, setting_glide to the
//                   record's value, then the note at once (a raw engine, no Fm18p)
#include "CppUTest/TestHarness.h"
#include "fm18p_hosted.h"
#include "hosted_slot.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <vector>

namespace {
constexpr int kNote = 60;
constexpr int kVelocity = 100;
constexpr size_t kFirst = 2205;  // 50 ms
constexpr size_t kRest = 44100;  // to 1.05 s
constexpr int kTones = 32;

double peakOfSlot(hosted::Slot& slot, size_t frames) {
	double most = 0;
	std::vector<int32_t> out(2 * 128);
	for (size_t done = 0; done < frames; done += 128) {
		std::fill(out.begin(), out.end(), 0);
		slot.renderAdd(out.data(), std::min<size_t>(128, frames - done));
		for (int32_t v : out) {
			most = std::max(most, std::fabs(static_cast<double>(v)));
		}
	}
	return most;
}

double db(double peak) {
	return peak <= 0 ? -999 : 20 * std::log10(peak / (32768.0 * (1 << hosted::Fm18p::kOutputShift)));
}

void load(hosted::Slot& slot, int tone) {
	CHECK(slot.loadRecordText(hosted::Fm18p::factoryToneHex(tone)));
}

struct Note {
	double first50;
	double rest;
};

Note playNote(hosted::Slot& slot) {
	slot->noteOn(kNote, kVelocity);
	Note n;
	n.first50 = peakOfSlot(slot, kFirst);
	n.rest = peakOfSlot(slot, kRest);
	return n;
}

// The same, on a raw engine (fm1-8p's own calls, none of ours).
Note playRaw(fm_engine& engine) {
	int16_t buffer[2 * 64];
	auto peak = [&](size_t frames) {
		double most = 0;
		for (size_t done = 0; done < frames; done += 64) {
			size_t n = std::min<size_t>(64, frames - done);
			fm_engine_render(&engine, buffer, static_cast<uint32_t>(n));
			for (size_t i = 0; i < 2 * n; i++) {
				most = std::max(most, std::fabs(static_cast<double>(buffer[i])) * (1 << hosted::Fm18p::kOutputShift));
			}
		}
		return most;
	};
	fm_engine_note_on(&engine, kNote, kVelocity);
	Note n;
	n.first50 = peak(kFirst);
	n.rest = peak(kRest);
	return n;
}

struct Result {
	double overLater[kTones];
	double overRest[kTones];
};

void report(const char* name, const Result& r, int worstTones[5]) {
	int count = 0;
	for (int t = 0; t < kTones; t++) {
		if (r.overLater[t] > 3 || r.overRest[t] > 3) {
			count++;
		}
	}
	printf("case %-10s tones over 3 dB: %2d of 32 (over later: %2d, over rest: %2d)\n", name, count,
	       static_cast<int>(std::count_if(r.overLater, r.overLater + kTones, [](double v) { return v > 3; })),
	       static_cast<int>(std::count_if(r.overRest, r.overRest + kTones, [](double v) { return v > 3; })));
	(void)worstTones;
}
} // namespace

TEST_GROUP(Fm18pFirstNote){};

TEST(Fm18pFirstNote, theFirstNoteAfterALoadAgainstTheSameNoteLaterWithAndWithoutRenderingFirst) {
	const double delaysMs[] = {0, 5, 16, 50, 100};
	const size_t cases = 5 + 1; // the delays, then glide off
	std::vector<Result> results(cases);
	double laterPeak[kTones];
	double firstOfCase0[kTones];
	double restOfCase0[kTones];
	int glideValue[kTones];

	for (int t = 0; t < kTones; t++) {
		// the reference: case 0's engine, its note released, 12 s of rest, the note again
		{
			hosted::Slot slot;
			slot.set(hosted::Kind::FM1_8P);
			load(slot, t);
			glideValue[t] = slot->param(FM_PARAM_SETTING_GLIDE);
			Note first = playNote(slot);
			slot->noteOff(kNote);
			for (int i = 0; i < 12; i++) {
				peakOfSlot(slot, 44100);
			}
			Note again = playNote(slot);
			laterPeak[t] = std::max(again.first50, again.rest);
			firstOfCase0[t] = first.first50;
			restOfCase0[t] = first.rest;
		}
		for (size_t c = 0; c < 5; c++) {
			hosted::Slot slot;
			slot.set(hosted::Kind::FM1_8P);
			load(slot, t);
			peakOfSlot(slot, static_cast<size_t>(delaysMs[c] * 44.1));
			Note n = playNote(slot);
			results[c].overLater[t] = db(n.first50) - db(laterPeak[t]);
			results[c].overRest[t] = db(n.first50) - db(n.rest);
		}
		{
			alignas(fm_engine) static unsigned char storage[sizeof(fm_engine)];
			fm_engine* engine = new (storage) fm_engine;
			fm_engine_init(engine, 44100, hosted::Fm18p::kVoices);
			uint8_t record[PATCH_REC_BYTES];
			store_patch patch;
			size_t n = hosted::hexToRecord(hosted::Fm18p::factoryToneHex(t), std::span<uint8_t>(record, PATCH_REC_BYTES));
			CHECK(store_decode(record, static_cast<uint32_t>(n), &patch) == 0);
			fm_engine_set_param(engine, FM_PARAM_SETTING_GLIDE, 0);
			for (uint16_t id = 0; id < FM_PARAM_COUNT; id++) {
				if (id != FM_PARAM_SETTING_GLIDE) {
					fm_engine_set_param(engine, id, patch.v[id]);
				}
			}
			int16_t block[2 * 128];
			fm_engine_render(engine, block, 128);
			fm_engine_set_param(engine, FM_PARAM_SETTING_GLIDE, patch.v[FM_PARAM_SETTING_GLIDE]);
			Note note = playRaw(*engine);
			results[5].overLater[t] = db(note.first50) - db(laterPeak[t]);
			results[5].overRest[t] = db(note.first50) - db(note.rest);
		}
	}

	int glideOn = 0;
	for (int t = 0; t < kTones; t++) {
		glideOn += glideValue[t] != 0;
	}
	printf("tones with setting_glide on in their record: %d of 32\n", glideOn);
	const char* names[] = {"0 ms", "5 ms", "16 ms", "50 ms", "100 ms", "glide off"};
	// the five tones worst in case 0 (the control), and what each case gives them
	std::vector<int> order(kTones);
	for (int t = 0; t < kTones; t++) {
		order[t] = t;
	}
	std::sort(order.begin(), order.end(), [&](int a, int b) {
		return std::max(results[0].overLater[a], results[0].overRest[a]) > std::max(results[0].overLater[b], results[0].overRest[b]);
	});
	printf("worst 5 tones in case 0: first50 over later / over rest, dB\n%-6s", "tone");
	for (const char* name : names) {
		printf(" %16s", name);
	}
	printf("\n");
	for (int i = 0; i < 5; i++) {
		int t = order[i];
		printf("%-6d", t + 1);
		for (size_t c = 0; c < cases; c++) {
			printf("   %+6.1f /%+6.1f", results[c].overLater[t], results[c].overRest[t]);
		}
		printf("\n");
	}
	for (size_t c = 0; c < cases; c++) {
		report(names[c], results[c], nullptr);
	}
	int differs = 0;
	for (int t = 0; t < kTones; t++) {
		differs += std::fabs(results[5].overLater[t] - results[4].overLater[t]) > 0.1
		           || std::fabs(results[5].overRest[t] - results[4].overRest[t]) > 0.1;
	}
	printf("glide off (case 3 of the brief) differs from 100 ms (case 2) by more than 0.1 dB in %d tones\n", differs);
	(void)firstOfCase0;
	(void)restOfCase0;
}
