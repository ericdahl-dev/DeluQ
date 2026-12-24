# The optimization of every build for the UNO Q: the deployed one (hdmi-kiosk.sh), the runs on the board (headless-run.sh,
# engine-run.sh, suites-run.sh, bench-run.sh) and CI's armhf suites (scripts/pc-suites.sh). One place, so that what is
# tested is what is shipped. CMake reads it first: cmake -C cross/board-build.cmake -S deluge/tests ...
# FORCE: a build folder from before keeps its old value otherwise. To compare other flags, leave this file out and give
# -DDELUGE_HOST_OPT yourself (deluge/tests/CMakeLists.txt), as spike-run.sh does.
# -O3 with the UNO Q's Cortex-A53 scheduling, measured on the board against others: docs/benchmarks/build-flags.md.
set(DELUGE_HOST_OPT "-O3 -mtune=cortex-a53" CACHE STRING "Optimization for the hosted build" FORCE)
