# Cross-compiles the Deluge hosted firmware for 32-bit ARM (armhf) on an x86-64 host,
# with the same Debian trixie GCC the UNO Q's armhf container uses.
# libusb drives the Push 2 display (unit/surface/push2_usb.cpp); the board needs libusb-1.0-0:armhf to run it.
FROM debian:trixie-slim
RUN dpkg --add-architecture armhf && apt-get update && apt-get install -y --no-install-recommends \
      g++-arm-linux-gnueabihf cmake ninja-build git ca-certificates make libasound2-dev:armhf libusb-1.0-0-dev:armhf \
 && rm -rf /var/lib/apt/lists/* /var/cache/apt/*
WORKDIR /src
