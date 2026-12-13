# Cross-compiles the Deluge hosted firmware for 32-bit ARM (armhf) on an x86-64 host,
# with the same Debian trixie GCC the UNO Q's armhf container uses.
# It also builds and runs the suites in CI (scripts/pc-suites.sh with TOOLCHAIN=/src/cross/armhf.cmake, armhf-cross.yml):
# ccache is CI's compiler cache; dosfstools and mtools make HeadlessTests' card image; libstdc++6:armhf and
# libgcc-s1:armhf are the armhf C++ runtime the suites run against under qemu-user (the cross toolchain's own copy is a
# separate build of glibc's set, not on the armhf library path).
# libx11-dev:armhf: Xlib for the HDMI kiosk (HdmiKiosk, deluge/tests/unit/surface/hdmi_kiosk.cpp).
# Build: docker build -t deluge-cross -f cross/Dockerfile cross
FROM debian:trixie-slim
RUN dpkg --add-architecture armhf && apt-get update && apt-get install -y --no-install-recommends \
      g++-arm-linux-gnueabihf cmake ninja-build git ca-certificates make libasound2-dev:armhf \
      libx11-dev:armhf libstdc++6:armhf libgcc-s1:armhf dosfstools mtools ccache \
 && rm -rf /var/lib/apt/lists/* /var/cache/apt/*
WORKDIR /src
