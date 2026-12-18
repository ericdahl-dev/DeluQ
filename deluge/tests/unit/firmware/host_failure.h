// A failure the host layer itself finds while the firmware runs: a firmware function that isn't built was called
// (unbuilt.h), or the firmware showed something the tests' display doesn't keep (test_display.cpp). The host layer used
// to call CppUTest's FAIL for these, which a program that isn't a test (deluq, ../headless/deluq_main.cpp) has no use
// for. Now it calls fail(): the message goes to stderr, then to the hook if one is set, then the process aborts. The
// test runners set the hook to fail the test that runs (leak_checks.h does it for whoever includes it); a program sets
// none.
#pragma once

namespace firmware_host {
using FailureHook = void (*)(char const* message);
/// Called by fail() with its message, before it aborts; null for none. It may not return (CppUTest's FAIL doesn't).
extern FailureHook failureHook;
/// Reports the failure and ends the process, if the hook returns.
[[noreturn]] void fail(char const* message);
} // namespace firmware_host
