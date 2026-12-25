// WAV files as other programs write them, through the firmware's own loader (AudioFile::loadFile()) and played by a synth
// from the card: which play, at what pitch and level, and which are refused. A file that is refused as a song loads leaves
// its synth silent, with nothing on the screen.
#include "sampled_song.h"
#include "storage/audio/audio_file_manager.h"

using namespace sampled_song;

namespace {
/// A WAV file, put together a chunk at a time. Its sound is half a second of 441 Hz at half scale, on every channel.
struct Wav {
	std::string name;
	int rate = 44100;
	int bits = 16; ///< A sample's size in the file
	int channels = 1;
	uint16_t format = 1;          ///< 1 PCM, 3 float, 0xFFFE extensible
	uint16_t extensibleFormat = 1; ///< Extensible: what is really in it, and how many of the bits
	int validBits = 0;
	std::vector<std::pair<std::string, size_t>> before; ///< Chunks before the data: name, and length without padding
	std::vector<std::pair<std::string, size_t>> between; ///< The same before the format
	int64_t dataLengthSaid = -1;  ///< The data chunk's length, if not the true one
	double seconds = 0.5;

	[[nodiscard]] std::vector<uint8_t> bytes() const {
		std::vector<uint8_t> wav;
		auto const put = [&wav](uint64_t number, int size) {
			for (int i = 0; i < size; i++) {
				wav.push_back((number >> (8 * i)) & 0xFF);
			}
		};
		auto const tag = [&wav](std::string const& four) { wav.insert(wav.end(), four.begin(), four.end()); };
		auto const chunks = [&](auto const& list) {
			for (auto const& [name, size] : list) {
				tag(name);
				put(size, 4);
				wav.insert(wav.end(), size + size % 2, uint8_t{0x55});
			}
		};
		int const frameBytes = channels * bits / 8;
		auto const frames = static_cast<uint32_t>(std::lround(seconds * rate));
		tag("RIFF");
		put(0, 4);
		tag("WAVE");
		chunks(between);
		tag("fmt ");
		put(format == 0xFFFE ? 40 : 16, 4);
		put(format, 2);
		put(channels, 2);
		put(rate, 4);
		put(rate * frameBytes, 4);
		put(frameBytes, 2);
		put(bits, 2);
		if (format == 0xFFFE) {
			put(22, 2);
			put(validBits != 0 ? validBits : bits, 2);
			put(channels == 2 ? 3 : 4, 4); // which speakers
			put(extensibleFormat, 2);       // the subformat, a GUID that begins with the old kind of format
			for (uint8_t const byte : {0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71}) {
				put(byte, 1);
			}
		}
		chunks(before);
		tag("data");
		put(dataLengthSaid >= 0 ? dataLengthSaid : int64_t(frames) * frameBytes, 4);
		bool const isFloat = format == 3 || (format == 0xFFFE && extensibleFormat == 3);
		for (uint32_t i = 0; i < frames; i++) {
			double const value = 0.5 * std::sin(2 * M_PI * 441 * i / rate);
			for (int channel = 0; channel < channels; channel++) {
				if (isFloat && bits == 32) {
					auto const number = static_cast<float>(value);
					uint32_t raw = 0;
					std::memcpy(&raw, &number, 4);
					put(raw, 4);
				}
				else if (isFloat) {
					uint64_t raw = 0;
					std::memcpy(&raw, &value, 8);
					put(raw, 8);
				}
				else if (bits == 8) {
					put(static_cast<uint8_t>(std::lround(127 * value) + 128), 1);
				}
				else {
					put(static_cast<uint64_t>(std::llround((std::pow(2.0, bits - 1) - 1) * value)), bits / 8);
				}
			}
		}
		uint32_t const riff = wav.size() - 8;
		std::memcpy(&wav[4], &riff, 4);
		return wav;
	}
};

constexpr uint16_t kExtensible = 0xFFFE;

/// This file on the card, its synth's song playing: what is heard. Whether the loader takes it.
Heard played(Wav const& wav, bool& loads) {
	mountTheCard();
	auto const bytes = wav.bytes();
	std::string const path = std::string(kSamples) + "/W" + wav.name + ".WAV";
	writeCardFile(path, bytes.data(), bytes.size());
	Error error = Error::NONE;
	String firmwarePath;
	firmwarePath.set(path.c_str());
	loads = audioFileManager.getAudioFileFromFilename(firmwarePath, true, &error, nullptr, AudioFileType::SAMPLE) != nullptr;
	CHECK(loads == (error == Error::NONE));
	CHECK(loads || error == Error::FILE_UNSUPPORTED);
	loadSong(SongFile(120).synth("type=\"sample\" loopMode=\"0\" fileName=\"" + path + "\"",
	                             "<zone startSamplePos=\"0\" endSamplePos=\"" + std::to_string(wav.rate / 2) + "\" />\n",
	                             SongFile::row(60, {{0, 288}})));
	Playing song;
	song.render(0.8);
	return song.heard;
}
/// Fails unless it plays as the plain 16-bit file does: its pitch, its level, its length, and no click.
void playsWell(Wav const& wav) {
	bool loads = false;
	Heard const heard = played(wav, loads);
	CHECK_TEXT(loads, wav.name.c_str());
	SOUNDS_AS(441, heard, 0.02, 0.48);
	DOUBLES_EQUAL_TEXT(0.106, heard.rms(0.02, 0.48), 0.002, wav.name.c_str());
	CHECK_TEXT(heard.biggestStep(0.02, 0.48) < 0.01, wav.name.c_str());
	IS_SILENT(heard, 0.55, 0.8);
}
} // namespace

TEST_GROUP(WavFiles){};

TEST(WavFiles, PlainOnesPlayAtEveryDepthAndUpTo96KHz) {
	if (noRealCard()) {
		return;
	}
	for (Wav const& wav : {Wav{.name = "PCM8", .bits = 8}, Wav{.name = "PCM16"}, Wav{.name = "PCM24", .bits = 24},
	                       Wav{.name = "PCM32", .bits = 32}, Wav{.name = "FLOAT32", .bits = 32, .format = 3},
	                       Wav{.name = "PCM16R48", .rate = 48000},
	                       Wav{.name = "PCM24R96", .rate = 96000, .bits = 24, .channels = 2}}) {
		playsWell(wav);
	}
}

// The header that ffmpeg and many editors give a file of more than 16 bits (WAVE_FORMAT_EXTENSIBLE), which says at its end
// what is in the file. Engine patch 0039: without it none of these load.
TEST(WavFiles, OnesWithTheExtensibleHeaderPlayToo) {
	if (noRealCard()) {
		return;
	}
	for (Wav const& wav :
	     {Wav{.name = "EXT8", .bits = 8, .format = kExtensible}, Wav{.name = "EXT16", .format = kExtensible},
	      Wav{.name = "EXT24", .bits = 24, .format = kExtensible},
	      Wav{.name = "EXT24S", .bits = 24, .channels = 2, .format = kExtensible},
	      Wav{.name = "EXT24S96", .rate = 96000, .bits = 24, .channels = 2, .format = kExtensible},
	      Wav{.name = "EXT32", .bits = 32, .format = kExtensible},
	      Wav{.name = "EXT24IN32", .bits = 32, .format = kExtensible, .validBits = 24},
	      Wav{.name = "EXTFLOAT", .bits = 32, .format = kExtensible, .extensibleFormat = 3},
	      Wav{.name = "EXTLIST", .bits = 24, .format = kExtensible, .before = {{"LIST", 27}}}}) {
		playsWell(wav);
	}
}

// Other chunks around the format, one of an odd length (a byte of padding follows it), and a data chunk that says it is
// longer than the file, as a file whose writer was cut off, or wrote to a pipe, does.
TEST(WavFiles, OtherChunksAndAWrongLengthDoNoHarm) {
	if (noRealCard()) {
		return;
	}
	for (Wav const& wav :
	     {Wav{.name = "LIST", .before = {{"LIST", 26}}}, Wav{.name = "ODD", .bits = 24, .before = {{"LIST", 27}}},
	      Wav{.name = "BEXTJUNK", .bits = 24, .before = {{"fact", 4}}, .between = {{"JUNK", 28}, {"bext", 602}}},
	      Wav{.name = "PAST", .dataLengthSaid = 4000000},
	      Wav{.name = "PIPED", .bits = 24, .dataLengthSaid = 0xFFFFFFFF}}) {
		playsWell(wav);
	}
}

// What the engine can't play it refuses, and the song plays on without it.
TEST(WavFiles, OnesItCantPlayAreRefused) {
	if (noRealCard()) {
		return;
	}
	for (Wav const& wav : {Wav{.name = "R192", .rate = 192000, .bits = 24}, Wav{.name = "FLOAT64", .bits = 64, .format = 3},
	                       Wav{.name = "ADPCM", .format = 2}, Wav{.name = "SURROUND", .channels = 6, .format = kExtensible},
	                       Wav{.name = "EXTMULAW", .bits = 8, .format = kExtensible, .extensibleFormat = 7}}) {
		bool loads = true;
		Heard const heard = played(wav, loads);
		CHECK_FALSE_TEXT(loads, wav.name.c_str());
		IS_SILENT(heard, 0, 0.8);
	}
}
