// The sound card kept open while the engine runs (Dex drxaap06). With no EVO 4 plugged in, the engine service's
// program used to end, and systemd started it again every 5 s, song load and all. Now the engine runs on without
// sound, and the keeper tries the card again every few seconds: at the start, and again if the card goes away while it
// plays. It says so in the log when the card isn't there, when it is found, when the reason changes, and now and then
// while it waits, not at every try. Pure: the card is three functions (host_audio's, or a test's) and the time is given to it.
// Used from one thread: the firmware's, between two slices of its main loop (deluq_instance.cpp).
#pragma once
#include <cstdio>
#include <functional>
#include <string>
#include <utility>

class SoundCardKeeper {
public:
	struct Card {
		/// Opens the card and starts playing: whether it did; if not, why not (ALSA's words).
		std::function<bool(std::string& whyNot)> open;
		/// Whether the open card has stopped playing for good (unplugged).
		std::function<bool()> lost;
		/// Stops playing and closes the card.
		std::function<void()> close;
		/// Whether the open card is to be closed and opened again at once, and why, for the log. May be left out: never.
		std::function<bool(std::string& why)> again{};
	};
	/// name: the card's, for the log ("hw:EVO4", or "(any USB interface)"). retrySeconds: how long after a try that failed the next one is.
	SoundCardKeeper(std::string name, Card card, double retrySeconds, std::function<void(std::string const&)> log)
	    : name_(std::move(name)), card_(std::move(card)), retrySeconds_(retrySeconds), log_(std::move(log)) {}

	/// At this time, in seconds: closes a card that is lost, and opens the card if it isn't open and a try is due (the
	/// first is, at once). Returns whether the card is playing.
	bool tick(double now) {
		if (playing_ && card_.lost()) {
			card_.close();
			playing_ = false;
			waitingSince_ = now;
			nextTryAt_ = now + retrySeconds_;
			tries_ = 0;
			said_ = true;
			saidWhy_.clear();
			log_("sound card " + name_ + " gone: trying again every " + seconds(retrySeconds_)
			     + " s; the engine runs on without sound");
		}
		if (std::string why; playing_ && card_.again && card_.again(why)) {
			log_("sound card: " + why + "; opened again");
			card_.close();
			playing_ = false;
			waitingSince_ = nextTryAt_ = now;
			tries_ = 0;
			saidWhy_.clear();
		}
		if (playing_ || (tried_ && now < nextTryAt_)) {
			return playing_;
		}
		if (!tried_) {
			tried_ = true;
			waitingSince_ = now;
		}
		std::string whyNot;
		if (card_.open(whyNot)) {
			playing_ = true;
			opens_++;
			if (said_) {
				log_("sound card " + name_ + " found after " + seconds(now - waitingSince_) + " s");
			}
			said_ = false;
			return true;
		}
		nextTryAt_ = now + retrySeconds_;
		tries_++;
		bool const another = whyNot != saidWhy_; // such as one plugged in that can't play: said at once
		saidWhy_ = whyNot;
		if (!said_) {
			said_ = true;
			log_("sound card " + name_ + " not there (" + whyNot + "): trying again every " + seconds(retrySeconds_)
			     + " s; the engine runs on without sound");
		}
		else if (another || (tries_ > 1 && (tries_ - 1) % kSayAgainEvery == 0)) {
			log_("sound card " + name_ + " still not there after " + seconds(now - waitingSince_) + " s (" + whyNot + ")");
		}
		return false;
	}

	/// Whether the card is open and playing, as of the last tick.
	bool playing() const { return playing_; }
	/// How many times the card has been opened.
	unsigned opens() const { return opens_; }
	/// Closes the card if it is open.
	void stop() {
		if (playing_) {
			card_.close();
			playing_ = false;
		}
	}

	/// While the card stays away, one more line in the log every this many tries.
	static constexpr unsigned kSayAgainEvery = 60;

private:
	/// A time in seconds as the log has it: whole seconds, or one decimal under 1 s (the tests' short periods).
	static std::string seconds(double s) {
		char text[32];
		std::snprintf(text, sizeof(text), s >= 1 ? "%.0f" : "%.1f", s);
		return text;
	}

	std::string name_;
	Card card_;
	double retrySeconds_;
	std::function<void(std::string const&)> log_;
	bool playing_ = false;
	bool tried_ = false;       ///< Whether the card has been tried at all
	bool said_ = false;        ///< Whether the log says the card isn't there (so finding it is said too)
	std::string saidWhy_;      ///< The last failed try's reason
	double nextTryAt_ = 0;
	double waitingSince_ = 0;  ///< When the card was first found missing, or went away
	unsigned tries_ = 0;       ///< Tries that failed since then
	unsigned opens_ = 0;
};
