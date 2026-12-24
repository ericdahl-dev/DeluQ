// A clean stop asked for by a signal (Dex 59jyduv9). SIGTERM (systemctl stop or restart, the run scripts' board pause
// and their guard), SIGINT (Ctrl-C) and SIGHUP used to end the process where it stood: the Push 2 kept DeluQ's palette
// and stayed in User mode. Now they only ask for a stop: host_main::run() returns soon after, and the run ends as it
// would at the end of its time (the surface runner puts the factory colors back and hands the Push 2 to Live).
//
// install(), called first thing in main(), before any thread starts, blocks the three signals in the calling thread,
// so every thread started after it inherits the block (no system call in the audio, display or MIDI threads is ever
// interrupted by them), and starts a thread that waits for them (sigwait). The first one asks for the stop and prints
// one line. One stop can come as several signals at once (the run scripts' guard signals the whole session, and
// timeout(1) passes its own on), so another within a second is the same stop; one after that ends the process at once
// (exit status 128 + the signal), for a stop that hangs.
#pragma once

namespace host_stop {
/// Blocks SIGTERM, SIGINT and SIGHUP and starts the thread that takes them. Call it once, before any other thread.
void install();
/// Asks for the same clean stop from the program itself, its work done (pad_latency_run.h): no signal, no line. From
/// any thread.
void request();
/// Whether a stop has been asked for. From any thread.
bool requested();
/// The signal that asked for it, or 0 for none (request()).
int signalNumber();
/// Its name ("SIGTERM", "SIGINT", "SIGHUP"), or "no signal".
char const* signalName();
/// Forgets the stop asked for (the tests' own, so the next test runs as usual).
void reset();
} // namespace host_stop
