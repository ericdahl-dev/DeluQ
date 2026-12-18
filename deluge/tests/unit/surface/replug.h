// A device that comes and goes while the engine runs (Dex drxaap06): the Push 2's display, or its MIDI port. It says
// when to look for the device (at once, then every period while it isn't there) and when to let it go (it was open and
// is gone: unplugged, or switched off). Pure: no clock, no USB. Whoever owns the device (the surface runner, on its own
// thread) asks what to do at each pump, does it, and says how it went.
#pragma once

namespace surface {

class Replug {
public:
	/// lookEverySeconds: how long after a look that found nothing, or after the device left, it is looked for again;
	/// 0 or less: never, it is looked for once.
	explicit Replug(double lookEverySeconds) : lookEvery_(lookEverySeconds) {}

	enum class Step {
		none,  ///< Nothing to do
		open,  ///< Look for the device and open it; then opened()
		close, ///< The device is gone: close it; then closed()
	};
	/// What to do at this time, in seconds. gone: whether the open device has stopped answering. A device looked for
	/// once is never closed: with no second look, one that fails for a moment is better kept.
	Step step(double now, bool gone) const {
		if (present_) {
			return gone && lookEvery_ > 0 ? Step::close : Step::none;
		}
		if (!looked_) {
			return Step::open;
		}
		return lookEvery_ > 0 && now >= lookAt_ ? Step::open : Step::none;
	}
	/// How the look step() asked for went, and when.
	void opened(bool found, double now) {
		looked_ = true;
		present_ = found;
		opens_ += found ? 1 : 0;
		lookAt_ = now + lookEvery_;
	}
	/// The close step() asked for is done, at this time: the next look is a period later, not at once.
	void closed(double now) {
		present_ = false;
		lookAt_ = now + lookEvery_;
	}

	/// Whether the device is open.
	bool present() const { return present_; }
	/// How many times it has been found and opened.
	unsigned opens() const { return opens_; }

private:
	double lookEvery_;
	bool looked_ = false;  ///< Whether it has been looked for at all
	bool present_ = false;
	double lookAt_ = 0;    ///< When it is next looked for, while it isn't there
	unsigned opens_ = 0;
};

} // namespace surface
