#include "song_files.h"
#include "CppUTest/TestHarness.h"
#include "firmware_host.h"
#include "instruments.h"
#include <vector>

namespace {
// The buffer of the writer a song is saved through (GetSerializer()), which its class keeps to itself.
struct WriterBuffer : XMLSerializer {
	static char* FileWriter::* memory() { return &WriterBuffer::writeClusterBuffer; }
	static uint32_t FileWriter::* size() { return &WriterBuffer::bufferSize; }
	static bool FileWriter::* routines() { return &WriterBuffer::callRoutines; }
};

} // namespace

// Saves a song as saving one does, with the song's writer writing to memory, as the tests have no card. The writer's
// own buffer is one cluster, which the firmware writes to the card each time it fills: in memory, a song with every
// parameter set outgrows it, so the writer borrows one with room for the whole song.
<<<<<<< harness
namespace {
template <class Write>
std::string written(Write write) {
=======
std::string save(Song& song) {
	return saveWhile(song, nullptr);
}

std::string saveWhile(Song& song, std::function<void()> routine) {
>>>>>>> upstream 65351ac67461cd24e3d1851d2dde9fa07f88354d
	std::vector<char> buffer(1 << 20);
	char* const own_memory = smSerializer.*WriterBuffer::memory();
	const uint32_t own_size = smSerializer.*WriterBuffer::size();
	smSerializer.*WriterBuffer::memory() = buffer.data();
	smSerializer.*WriterBuffer::size() = buffer.size();
	smSerializer.setMemoryBased();
<<<<<<< harness
	write();
=======
	firmware_host::card_routine = std::move(routine);
	smSerializer.*WriterBuffer::routines() = static_cast<bool>(firmware_host::card_routine);
	song.writeToFile();
	smSerializer.*WriterBuffer::routines() = false;
	firmware_host::card_routine = nullptr;
>>>>>>> upstream 65351ac67461cd24e3d1851d2dde9fa07f88354d
	const auto written = static_cast<size_t>(smSerializer.bytesWritten());
	smSerializer.*WriterBuffer::memory() = own_memory;
	smSerializer.*WriterBuffer::size() = own_size;
	// Had the song filled the buffer, the rest would be lost.
	CHECK(written < buffer.size());
	return {buffer.data(), written};
}
} // namespace

std::string save(Song& song) {
	return written([&] { song.writeToFile(); });
}

std::string savePreset(Output& output, Clip* clip, Song& song) {
	return written([&] { output.writeToFile(clip, &song); });
}

// Loads a song as loading one does (LoadSongUI::performLoad()): a new song with its own parameters, then what the
// file has.
Error load(std::string& text, Song** loaded) {
	*loaded = nullptr;
	void* const memory = GeneralMemoryAllocator::get().allocMaxSpeed(sizeof(Song));
	if (memory == nullptr) {
		return Error::INSUFFICIENT_RAM;
	}
	Song* const song = new (memory) Song();
	Error error = song->paramManager.setupUnpatched();
	if (error == Error::NONE) {
		GlobalEffectable::initParams(&song->paramManager);
		XmlInMemory reader(text);
		error = reader.openXMLFile(nullptr, "song");
		if (error == Error::NONE) {
			error = song->readFromFile(reader);
		}
		if (Error const reported = reader.takeReportedError(); reported != Error::NONE) {
			error = reported;
		}
	}
	if (error != Error::NONE) {
		song->~Song();
		delugeDealloc(song);
		return error;
	}
	*loaded = song;
	return Error::NONE;
}
Song* load(std::string& text) {
	Song* song = nullptr;
	CHECK(load(text, &song) == Error::NONE);
	return song;
}

Error readPreset(std::string& text, SoundInstrument& synth) {
	try {
		XmlInMemory reader(text);
		Error const error = reader.openXMLFile(nullptr, "sound");
		if (error != Error::NONE) {
			return error;
		}
		Error const read = synth.readFromFile(reader, currentSong, nullptr, 0);
		Error const reported = reader.takeReportedError();
		return reported != Error::NONE ? reported : read;
	} catch (deluge::exception) { // as the loader does
		return Error::INSUFFICIENT_RAM;
	}
}
