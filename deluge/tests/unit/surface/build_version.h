// Which commit of DeluQ this was built from, for the start screen (start_screen.h): "1a2b3c4d", with a + after it if the
// files had changes of their own; empty if that isn't known. build_version.cmake finds it at each build.
#pragma once

namespace deluq {
char const* buildVersion();
} // namespace deluq
