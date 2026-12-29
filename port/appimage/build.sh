#!/bin/sh
# Builds the AppImage inside the container (see the Dockerfile), into /output.
# SDL is linked into the program, so that a player needn't install it.
# With DEVELOPMENT set, the program is a development build (see the Makefile).
# CC is the compiler the Dockerfile installed.
set -eu

APPIMAGETOOL_VERSION=1.9.1
APPIMAGETOOL_URL=https://github.com/AppImage/appimagetool/releases/download/$APPIMAGETOOL_VERSION/appimagetool-x86_64.AppImage
RUNTIME_VERSION=20251108
RUNTIME_URL=https://github.com/AppImage/type2-runtime/releases/download/$RUNTIME_VERSION/runtime-x86_64

SDL_PREFIX=/opt/sdl
BUILD=build/appimage
APP_DIR=/tmp/motherlode.AppDir

makefile_value() {
    sed -n "s/^$1 *:= *//p" port/Makefile
}

NAME=$(makefile_value NAME)
VERSION=$(makefile_value VERSION)
SDL_VERSION=$(makefile_value SDL_VERSION)
CHDR_COMMIT=$(makefile_value CHDR_COMMIT)
RELEASE=$NAME-$VERSION${DEVELOPMENT:+-development}-x86_64

build_sdl() {
    curl -fsSL "https://github.com/libsdl-org/SDL/releases/download/release-$SDL_VERSION/SDL3-$SDL_VERSION.tar.gz" |
        tar xz -C /tmp
    cmake -S "/tmp/SDL3-$SDL_VERSION" -B /tmp/sdl-build -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="$SDL_PREFIX" -DCMAKE_INSTALL_LIBDIR=lib \
        -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF
    cmake --build /tmp/sdl-build
    cmake --install /tmp/sdl-build
}

build_port() {
    export PKG_CONFIG_PATH="$SDL_PREFIX/lib/pkgconfig"
    make -j"$(nproc)" -C port linux BUILD="$BUILD" ${DEVELOPMENT:+DEVELOPMENT=1} LINUX_CC="$CC" \
        LINUX_CFLAGS="$(pkg-config --cflags sdl3)" \
        LINUX_LDLIBS="$(pkg-config --static --libs sdl3) -lm"
}

copy_licenses() {
    licenses="$APP_DIR/usr/share/doc/$NAME/licenses"
    chdr=port/external/libchdr-$CHDR_COMMIT

    mkdir -p "$licenses"
    cp LICENSE "$licenses/$NAME.txt"
    cp "/tmp/SDL3-$SDL_VERSION/LICENSE.txt" "$licenses/SDL3.txt"
    cp "$chdr/LICENSE.txt" "$licenses/libchdr.txt"
    cp "$chdr/deps/lzma-26.02/LICENSE" "$licenses/lzma.txt"
    cp port/release/licenses/zstd.txt port/release/licenses/miniz.txt "$licenses"
    cp port/fonts/PixelOperator-LICENSE.txt "$licenses/PixelOperator.txt"
}

fill_app_dir() {
    mkdir -p "$APP_DIR/usr/bin"
    cp "port/$BUILD/linux/$NAME" "$APP_DIR/usr/bin/$NAME"
    ln -s "usr/bin/$NAME" "$APP_DIR/AppRun"
    cp "port/appimage/$NAME.desktop" "$APP_DIR/"
    cp port/icon/icon.png "$APP_DIR/$NAME.png"
    copy_licenses
}

# The tool is itself an AppImage, and a container has no FUSE to mount it
# with, so it is told to unpack itself and run.
pack_app_image() {
    curl -fsSL -o /tmp/appimagetool "$APPIMAGETOOL_URL"
    curl -fsSL -o /tmp/runtime "$RUNTIME_URL"
    chmod +x /tmp/appimagetool
    mkdir -p /output
    ARCH=x86_64 APPIMAGE_EXTRACT_AND_RUN=1 /tmp/appimagetool --runtime-file /tmp/runtime \
        "$APP_DIR" "/output/$RELEASE.AppImage"
}

build_sdl
build_port
fill_app_dir
pack_app_image
