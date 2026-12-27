// Samples and wavetables opened by their paths, as a song's are, while the last file read was a song in JSON (engine patch
// 0088). JSON files have a reader of their own, and the sample's place on the card was taken from that one, though the
// sample is opened in the other: it was refused as unsupported. Needs the card image (HEADLESS_CARD).
#include "sampled_song.h"
#include "storage/audio/audio_file.h"
#include "storage/audio/audio_file_manager.h"

using namespace sampled_song;

TEST_GROUP(SampleAfterJson) {
	/// Opens a song in JSON as the load does (openDelugeFile()), and closes it.
	void readAJsonSong() {
		std::string const text = "{\"song\": {\n\t\"firmwareVersion\": \"c1.4.0\"}}";
		writeCardFile("SONGS/ZZAFTER.Json", text.data(), text.size());
		FIL file;
		CHECK_EQUAL(FR_OK, f_open(&file, "SONGS/ZZAFTER.Json", FA_READ));
		FilePointer place{file.obj.sclust, file.obj.objsize};
		f_close(&file);
		CHECK(StorageManager::openJsonFile(&place, smJsonDeserializer, "song") == Error::NONE);
		activeDeserializer->closeWriter();
		POINTERS_EQUAL(&smJsonDeserializer, activeDeserializer);
	}
	void teardown() override {
		activeDeserializer = &smDeserializer;
		if (std::getenv("HEADLESS_CARD") != nullptr) {
			f_unlink("SONGS/ZZAFTER.Json");
		}
	}
	void opens(std::string const& path, AudioFileType type) {
		String firmwarePath;
		firmwarePath.set(path.c_str());
		Error error = Error::NONE;
		AudioFile* const file = audioFileManager.getAudioFileFromFilename(firmwarePath, true, &error, nullptr, type);
		CHECK(error == Error::NONE);
		CHECK(file != nullptr);
	}
};

TEST(SampleAfterJson, ASampleOpens) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	std::string const path = putWav("AFTERJS", 0.1, sine(441));
	readAJsonSong();
	opens(path, AudioFileType::SAMPLE);
}

// A wavetable is read through the reader's buffer too, and that was the other one's as well.
TEST(SampleAfterJson, AWavetableOpens) {
	if (std::getenv("HEADLESS_CARD") == nullptr) {
		return;
	}
	std::string const path = putWav("AFTERJW", 4096 / 44100.0, sine(441));
	readAJsonSong();
	opens(path, AudioFileType::WAVETABLE);
}
