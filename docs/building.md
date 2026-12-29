# Building Mother Lode

Mother Lode holds none of the game. To run what you build, you need an
image of the North American PlayStation disc of Mega Man Legends 2
(SLUS-01140).

## Windows and Linux

The port is built with Clang, from Linux or from WSL on Windows. On Ubuntu:

    sudo apt install clang lld gcc-mingw-w64-x86-64 g++-mingw-w64-x86-64 cmake ninja-build libsdl3-dev pkgconf

Then, from the repository's root:

    make -C port                  # both
    make -C port windows          # port/build/windows/motherlode.exe, with its DLLs
    make -C port linux            # port/build/linux/motherlode

The first build downloads and builds SDL, libusb and libchdr, at the versions
the Makefile names. SDL 3.4 or newer is needed to build for Linux this way.

## Releases

    make -C port release

makes `port/build/motherlode-<version>-windows.zip`, and copies libusb's
source archive beside it. libusb is under the LGPL, so attach that archive
to each release along with the zip. The Linux release is an
AppImage with SDL built in, made on Ubuntu 22.04 so that it runs on older
systems and the Steam Deck. With Docker, from the repository's root:

    docker build -f port/appimage/Dockerfile --target output --output port/build .

With both built,

    make -C port checksums

writes `port/build/SHA256SUMS`. Attach it to the release as well: a port
updating itself checks its download against it, and won't install a
release that has none.

The title and version are set at the top of `port/Makefile`.

## The icon

`port/icon/icon.ico` is made from `port/icon/icon.png`, with Pillow installed:

    python3 tools/make_icon.py port/icon/icon.png port/icon/icon.ico
