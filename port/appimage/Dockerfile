# Builds the port's Linux release, an AppImage, into port/build. Run from the
# repository's root:
#
#   docker build -f port/appimage/Dockerfile --target output --output port/build .
#
# A Linux program runs only on systems with a C library at least as new as
# the one it was built against, so it is built on an older Ubuntu to run on
# most systems, the Steam Deck's included.
FROM ubuntu:22.04 AS build

# The compilers and LLVM's linker, then what SDL needs to build its support
# for each way of showing a window, playing sound and reading controllers.
# SDL loads those libraries from the player's system when it runs, if they
# are there.
RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates clang cmake curl file lld make ninja-build pkg-config python3 \
    libasound2-dev libdbus-1-dev libdecor-0-dev libdrm-dev libegl1-mesa-dev libgbm-dev \
    libgl1-mesa-dev libgles2-mesa-dev libibus-1.0-dev libpipewire-0.3-dev libpulse-dev \
    libudev-dev libwayland-dev libx11-dev libxcursor-dev libxext-dev libxfixes-dev libxi-dev \
    libxkbcommon-dev libxrandr-dev libxss-dev libxtst-dev wayland-protocols

COPY . /source
WORKDIR /source
RUN sh port/appimage/build.sh

# Holds only the finished AppImage, which --output copies out.
FROM scratch AS output
COPY --from=build /output/ /
