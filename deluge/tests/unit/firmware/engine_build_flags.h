// The compiler flags the hosted engine is built with, seen from inside it: engine_build_flags.cpp is compiled among the
// firmware's sources (HostedFirmware), so it reports what they were built with, whatever the host's own files have.
#pragma once

namespace engine_build_flags {
bool charIsSigned(); // -fsigned-char
bool fastMath();     // -ffast-math
} // namespace engine_build_flags
