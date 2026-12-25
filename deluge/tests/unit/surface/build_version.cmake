# Writes OUT, a source with deluq::buildVersion() (build_version.h), at each build, and only when it has changed. From the
# environment's DELUQ_BUILD if it is set: a build in a container can't read the repo of a git worktree, whose .git is
# elsewhere (hdmi-kiosk.sh gives it). Else from git in SOURCE; else empty.
# cmake -DSOURCE=<folder in the repo> -DOUT=<file> -P build_version.cmake
set(version "$ENV{DELUQ_BUILD}")
if (NOT version)
  execute_process(COMMAND git -C ${SOURCE} rev-parse --short=8 HEAD OUTPUT_VARIABLE version RESULT_VARIABLE failed
                  OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  if (failed)
    set(version "")
  else ()
    execute_process(COMMAND git -C ${SOURCE} status --porcelain --untracked-files=no OUTPUT_VARIABLE changes ERROR_QUIET)
    if (changes)
      string(APPEND version "+")
    endif ()
  endif ()
endif ()
if (NOT version MATCHES "^[0-9A-Za-z.+-]+$")
  set(version "")
endif ()
file(CONFIGURE OUTPUT ${OUT} CONTENT [[
#include "build_version.h"
namespace deluq {
char const* buildVersion() {
	return "@version@";
}
} // namespace deluq
]] @ONLY)
