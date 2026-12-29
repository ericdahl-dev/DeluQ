#include "song_files.h"
#include "CppUTest/TestHarness.h"
#include "instruments.h"
#include <vector>

namespace {
// The firmware's XML reader, reading a song's text from memory, whole, rather than from a card a cluster at a time.
class XmlInMemory final : public XMLDeserializer {
public:
	explicit XmlInMemory(std::string& text) : text_(&text) { XmlInMemory::reset(); }
	void reset() override {
		XMLDeserializer::reset();
		fileClusterBuffer = text_->data();
		fileReadBufferCurrentPos = 0;
		currentReadBufferEndPos = text_->size();
		memoryBased = true;
		callRoutines = false;
	}

private:
	std::string* text_;
};

// The buffer of the writer a song is saved through (GetSerializer()), which its class keeps to itself.
struct WriterBuffer : XMLSerializer {
	static char* FileWriter::* memory() { return &WriterBuffer::writeClusterBuffer; }
	static uint32_t FileWriter::* size() { return &WriterBuffer::bufferSize; }
};

} // namespace

// Saves a song as saving one does, with the song's writer writing to memory, as the tests have no card. The writer's
// own buffer is one cluster, which the firmware writes to the card each time it fills: in memory, a song with every
// parameter set outgrows it, so the writer borrows one with room for the whole song.
namespace {
template <class Write>
std::string written(Write write) {
	std::vector<char> buffer(1 << 20);
	char* const own_memory = smSerializer.*WriterBuffer::memory();
	const uint32_t own_size = smSerializer.*WriterBuffer::size();
	smSerializer.*WriterBuffer::memory() = buffer.data();
	smSerializer.*WriterBuffer::size() = buffer.size();
	smSerializer.setMemoryBased();
	write();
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
		if (error == Error::NONE) {
			error = reader.takeReportedError();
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
		return error != Error::NONE ? error : synth.readFromFile(reader, currentSong, nullptr, 0);
	} catch (deluge::exception) { // as the loader does
		return Error::INSUFFICIENT_RAM;
	}
}
