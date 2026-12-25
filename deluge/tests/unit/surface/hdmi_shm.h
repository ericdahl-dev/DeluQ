// The HDMI mirror's shared memory as a POSIX shared memory file, /dev/shm/deluq-hdmi-mirror-11, mapped by the engine's
// process (which creates it) and by the kiosk (which only opens it). Thin, checked on the board, not by unit tests.
// The file stays after the engine exits: the kiosk sees its heartbeat go stale and says the engine isn't running.
#pragma once
#include "hdmi_shared.h"
#include <memory>

namespace surface::hdmi {

class MappedMirror {
public:
	/// /dev/shm/deluq-hdmi-mirror-11: the layout's version is in the name (version 1 had none), so a new layout is a new
	/// file. Resizing the old one under a kiosk that has it mapped could kill that kiosk (SIGBUS past the new end).
	static constexpr char const* kName = "/deluq-hdmi-mirror-11";
	static_assert(SharedMirror::kVersion == 11, "a new layout version needs a new file name");

	/// The engine's side: the file, created (owner read and write only) or reused, at SharedMirror's size. Null, with
	/// one line on stderr saying why, if it can't be.
	static std::unique_ptr<MappedMirror> create();
	/// The kiosk's side: the file if an engine has made it and it's the right size, else null (quietly: the kiosk
	/// tries again).
	static std::unique_ptr<MappedMirror> open();
	~MappedMirror();
	MappedMirror(MappedMirror const&) = delete;
	MappedMirror& operator=(MappedMirror const&) = delete;

	SharedMirror& shared() { return *shared_; }

private:
	explicit MappedMirror(SharedMirror* shared) : shared_(shared) {}
	SharedMirror* shared_;
};

} // namespace surface::hdmi
