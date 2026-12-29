# Builds the port's Linux release, an AppImage, into port/build. Run from the
# repository's root:
#
#   docker build -f port/appimage/Dockerfile --target output --output port/build .
#
# With --build-arg DEVELOPMENT=1 it is a development build's AppImage instead,
# named as one.
#
# A Linux program runs only on systems with a C library at least as new as
# the one it was built against, so it is built on an older Ubuntu to run on
# most systems, the Steam Deck's included.
FROM ubuntu:22.04 AS build

# The build tools, then what SDL needs to build its support for each way of
# showing a window, playing sound and reading controllers. SDL loads those
# libraries from the player's system when it runs, if they are there.
RUN apt-get update && apt-get install -y --no-install-recommends \
    ca-certificates cmake curl file make ninja-build pkg-config python3 \
    libasound2-dev libdbus-1-dev libdecor-0-dev libdrm-dev libegl1-mesa-dev libgbm-dev \
    libgl1-mesa-dev libgles2-mesa-dev libibus-1.0-dev libpipewire-0.3-dev libpulse-dev \
    libudev-dev libwayland-dev libx11-dev libxcursor-dev libxext-dev libxfixes-dev libxi-dev \
    libxkbcommon-dev libxrandr-dev libxss-dev libxtst-dev wayland-protocols

# Clang and LLVM's linker, from LLVM's own packages, in the version the
# Windows and development builds are built with, Ubuntu 26.04's, so
# that what is tested is what players get. This Ubuntu's own Clang, 14, reads
# a model's skeleton through its 32-bit pointer (GAME_POINTER) wrongly in
# exact_camera.c, and parts of jointed models went missing.
ARG LLVM_VERSION=21
RUN mkdir -p /etc/apt/keyrings \
    && curl -fsSL https://apt.llvm.org/llvm-snapshot.gpg.key -o /etc/apt/keyrings/llvm.asc \
    && echo "deb [signed-by=/etc/apt/keyrings/llvm.asc] https://apt.llvm.org/jammy/ llvm-toolchain-jammy-$LLVM_VERSION main" \
        > /etc/apt/sources.list.d/llvm.list \
    && apt-get update && apt-get install -y --no-install-recommends clang-$LLVM_VERSION lld-$LLVM_VERSION
ENV CC=clang-$LLVM_VERSION

ARG DEVELOPMENT=
COPY . /source
WORKDIR /source
RUN DEVELOPMENT=$DEVELOPMENT sh port/appimage/build.sh

# Holds only the finished AppImage, which --output copies out.
FROM scratch AS output
COPY --from=build /output/ /
