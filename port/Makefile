# Build the PC port (see docs/building.md). Run inside WSL, from the repository:
#
#   make -C port                  build it for Windows and for Linux
#   make -C port windows          build port/build/windows/motherlode.exe, with the SDL3.dll and libusb-1.0.dll it runs with
#   make -C port linux            build port/build/linux/motherlode
#   make -C port DEVELOPMENT=1    build either or both for development, in port/build/development
#   make -C port release          build port/build/motherlode-<version>-windows.zip, to give to players,
#                                 with libusb's source beside it
#   make -C port checksums        write port/build/SHA256SUMS, for the release's page, once the zip and the
#                                 AppImage are both built
#   make -C port test             build and run the recompiler's test, for Linux and for Windows
#   make -C port clean
#
# The Linux release, an AppImage, is built with Docker (see appimage/Dockerfile).

PYTHON := python3

# What the port calls itself and its version, which the window, the error
# messages, the settings menu, captures, the Windows program's properties
# and the release's name all take from here, through PRODUCT_HEADER. NAME is
# the title as files and folders are named: the program, the release, and
# the folder the player's files are kept in.
TITLE   := Mother Lode
NAME    := motherlode
VERSION := 0.3.5

# A development build also has the software renderer, and F2 to switch to
# it, to compare the two, and its window's title says how the GPU is
# drawing and how many corners it finds from frame to frame. It is built
# apart, so that no object is shared between builds.
ifdef DEVELOPMENT
BUILD             := build/development
DEVELOPMENT_FLAGS := -DDEVELOPMENT
DEVELOPMENT_ONLY  :=
else
BUILD             := build
DEVELOPMENT_FLAGS :=
DEVELOPMENT_ONLY  := src/renderer_software.c
endif

# Each platform has a file of its own for each thing SDL doesn't do (see platform.h).
COMMON_SOURCES  := $(filter-out %_windows.c %_linux.c $(DEVELOPMENT_ONLY),$(wildcard src/*.c src/psyq/*.c))
WINDOWS_SOURCES := $(COMMON_SOURCES) $(wildcard src/*_windows.c)
LINUX_SOURCES   := $(COMMON_SOURCES) $(wildcard src/*_linux.c)
# Names for the main executable's addresses, for error messages. Overlays
# share addresses, so their names would be wrong whenever another is loaded.
SYMBOL_TABLE := $(BUILD)/symbols_main.c
PRODUCT_HEADER := $(BUILD)/product.h
# A comma and a line's end, which a function's arguments can't hold written out.
COMMA := ,
define NEWLINE


endef

CPPFLAGS := -iquote src -iquote include -iquote $(BUILD) -DPORT $(DEVELOPMENT_FLAGS)
CFLAGS   := -std=gnu11 -O2 -g -Wall -Wextra -Wno-unused-parameter -MMD -MP
# The game's code relies on integer arithmetic wrapping, and on reading
# memory through pointers of other types.
CFLAGS   += -fwrapv -fno-strict-aliasing
# Clang, for both platforms, because its Microsoft extensions include
# __ptr32: pointers kept in game memory stay 32 bits (GAME_POINTER, in
# common.h), so the game's structures keep their PS1 layout.
CFLAGS   += -fms-extensions
# Optimised across files when linked, so that the small functions of other
# files the interpreter calls for every instruction it runs are inlined: that
# takes about a quarter off the time the game's work takes.
LTO      := -flto
CFLAGS   += $(LTO)
# Built for processors with SSE4.2, as those since about 2009 have, and with
# the maths functions free not to set errno, which nothing reads: rounding
# and square roots, which drawing a triangle is full of, are then single
# instructions rather than calls, about a fifth off the time a picture
# drawn between the game's frames takes. main says so on an older processor.
CFLAGS   += -march=x86-64-v2 -fno-math-errno

# SDL3 opens the window and reads the controllers and plays the sound. Linux
# has it as a package. For Windows it is downloaded on first use, in the
# version Ubuntu 26.04's package has, so that neither build calls something
# the other's SDL doesn't have, and built from its source with libusb, which
# SDL's own Windows build leaves out: a Switch 2 controller sends nothing
# until it is started up through its second USB interface, which SDL reaches
# only through libusb (SDL_hidapi_switch2.c). SDL loads libusb's DLL by name,
# so it ships beside SDL's. Building SDL takes CMake, Ninja and MinGW's C++
# compiler, which SDL's Windows build turns on.
SDL_VERSION    := 3.4.2
SDL_URL        := https://github.com/libsdl-org/SDL/releases/download/release-$(SDL_VERSION)/SDL3-$(SDL_VERSION).tar.gz
SDL_SOURCE     := external/SDL3-$(SDL_VERSION)
SDL_WINDOWS    := external/SDL3-$(SDL_VERSION)-windows
SDL_DLL        := $(SDL_WINDOWS)/bin/SDL3.dll
LIBUSB_VERSION := 1.0.29
LIBUSB_URL     := https://github.com/libusb/libusb/releases/download/v$(LIBUSB_VERSION)/libusb-$(LIBUSB_VERSION).tar.bz2
LIBUSB_SOURCE  := external/libusb-$(LIBUSB_VERSION)
LIBUSB_ARCHIVE := $(LIBUSB_SOURCE).tar.bz2
LIBUSB_WINDOWS := external/libusb-$(LIBUSB_VERSION)-windows
LIBUSB_DLL     := $(LIBUSB_WINDOWS)/bin/libusb-1.0.dll

# libchdr reads CHD disc images. It is downloaded on first use, at a pinned
# commit, and built with the decompressors it bundles as one file, as its
# own unity.c has it, and the video codec that file leaves out but the
# library still refers to.
CHDR_COMMIT   := 47d794151b2b64f6aba60304e6480f4f5a2bc24b
CHDR_URL      := https://github.com/rtissera/libchdr/archive/$(CHDR_COMMIT).tar.gz
CHDR          := external/libchdr-$(CHDR_COMMIT)
CHDR_SOURCES  := unity.c src/libchdr_codec_avhuff.c
CHDR_FILES    := $(addprefix $(CHDR)/,$(CHDR_SOURCES))
CHDR_INCLUDES := -isystem $(CHDR)/include -isystem $(CHDR)/deps/lzma-26.02/include -isystem $(CHDR)/deps/zstd-1.5.7 \
                 -isystem $(CHDR)/deps/miniz-3.1.2
CPPFLAGS      += -isystem $(CHDR)/include

# Windows programs are built with MinGW's headers and libraries, linked by
# LLVM's linker. The port is a Windows program rather than a console one,
# so that started with a double click it opens no console beside its window.
WINDOWS_CC      := clang --target=x86_64-w64-mingw32
WINDOWS_CFLAGS  := -isystem $(SDL_WINDOWS)/include
WINDOWS_LDFLAGS := $(LTO) -fuse-ld=lld -mwindows
# DXGI tells when the monitor's vblanks are (platform_windows.c).
WINDOWS_LDLIBS  := -L$(SDL_WINDOWS)/lib -lSDL3 -ldxgi -luuid
# Compiles the Windows program's resources: its icon and its properties.
WINDOWS_RC      := x86_64-w64-mingw32-windres

LINUX_CC     := clang
# LLVM's linker, which reads the files LTO compiles, as the system's may not.
LINUX_LDFLAGS := $(LTO) -fuse-ld=lld
# Expanded only when used, so that a Windows build doesn't need SDL's Linux package.
LINUX_CFLAGS  = $(shell pkg-config --cflags sdl3)
LINUX_LDLIBS  = $(shell pkg-config --libs sdl3) -lm

WINDOWS_OBJECTS := $(WINDOWS_SOURCES:%.c=$(BUILD)/windows/%.o) $(BUILD)/windows/symbols_main.o \
                   $(BUILD)/windows/resources.o $(CHDR_SOURCES:%.c=$(BUILD)/windows/libchdr/%.o)
LINUX_OBJECTS   := $(LINUX_SOURCES:%.c=$(BUILD)/linux/%.o) $(BUILD)/linux/symbols_main.o \
                   $(CHDR_SOURCES:%.c=$(BUILD)/linux/libchdr/%.o)

# The recompiler's test, which checks it against the interpreter (tests/recompiler_test.c): the
# interpreter, the recompiler and what they call, with stand-ins of its own for the GTE and the
# hardware registers. It runs on both platforms, whose calling conventions differ, the Windows one
# from WSL.
TEST_SOURCES         := tests/recompiler_test.c src/bridge.c src/code_blocks.c src/cpu.c src/instruction.c \
                        src/memory.c src/native.c src/precision.c src/recompiler.c src/x86.c
WINDOWS_TEST         := $(BUILD)/windows/recompiler_test.exe
LINUX_TEST           := $(BUILD)/linux/recompiler_test
WINDOWS_TEST_OBJECTS := $(TEST_SOURCES:%.c=$(BUILD)/windows/%.o) $(BUILD)/windows/src/platform_windows.o
LINUX_TEST_OBJECTS   := $(TEST_SOURCES:%.c=$(BUILD)/linux/%.o) $(BUILD)/linux/src/platform_linux.o

# What the Windows release holds: the build, how to play it, and the licences
# of the port and everything built into it. zstd and miniz come inside libchdr without
# their licences' files, so the port keeps copies (release/licenses). Each
# licence is listed as its name in the release, then where it is copied from.
# The Linux release is an AppImage, built in a container (appimage/Dockerfile).
RELEASE_NAME     := $(NAME)-$(VERSION)-windows
RELEASE_FOLDER   := $(BUILD)/$(RELEASE_NAME)
RELEASE_ZIP      := $(BUILD)/$(RELEASE_NAME).zip
# libusb is under the LGPL, so its source goes beside the zip, to be offered from the same place.
RELEASE_LIBUSB_SOURCE := $(BUILD)/$(notdir $(LIBUSB_ARCHIVE))
RELEASE_PROGRAM  := $(addprefix $(BUILD)/windows/,$(NAME).exe SDL3.dll libusb-1.0.dll)
RELEASE_LICENSES := $(NAME).txt=../LICENSE \
                    SDL3.txt=$(SDL_SOURCE)/LICENSE.txt \
                    libusb.txt=$(LIBUSB_SOURCE)/COPYING \
                    libchdr.txt=$(CHDR)/LICENSE.txt \
                    lzma.txt=$(CHDR)/deps/lzma-26.02/LICENSE \
                    zstd.txt=release/licenses/zstd.txt \
                    miniz.txt=release/licenses/miniz.txt \
                    PixelOperator.txt=fonts/PixelOperator-LICENSE.txt

# The checksums of the release for each platform, which go on the release's
# page with them: a port updating itself checks its download against them
# (src/update.c). The AppImage is the one Docker builds.
RELEASE_APPIMAGE  := $(BUILD)/$(NAME)-$(VERSION)-x86_64.AppImage
RELEASE_CHECKSUMS := $(BUILD)/SHA256SUMS

.PHONY: all windows linux release checksums test clean
.DELETE_ON_ERROR:

all: windows linux

windows: $(BUILD)/windows/$(NAME).exe $(BUILD)/windows/SDL3.dll $(BUILD)/windows/libusb-1.0.dll

linux: $(BUILD)/linux/$(NAME)

release: $(RELEASE_ZIP) $(RELEASE_LIBUSB_SOURCE)

checksums: $(RELEASE_CHECKSUMS)

test: $(LINUX_TEST) $(WINDOWS_TEST)
	$(LINUX_TEST)
	$(WINDOWS_TEST)

$(WINDOWS_TEST): $(WINDOWS_TEST_OBJECTS)
	$(WINDOWS_CC) $(LTO) -fuse-ld=lld -o $@ $^ -ldxgi -luuid

$(LINUX_TEST): $(LINUX_TEST_OBJECTS)
	$(LINUX_CC) $(LINUX_LDFLAGS) -o $@ $^

# The folder is made afresh, so that the zip holds nothing an older release had.
$(RELEASE_ZIP): $(RELEASE_PROGRAM) release/README.txt ../LICENSE $(wildcard release/licenses/*)
	rm -rf $(RELEASE_FOLDER) $@
	mkdir -p $(RELEASE_FOLDER)/licenses
	cp $(RELEASE_PROGRAM) release/README.txt $(RELEASE_FOLDER)
	$(foreach license,$(RELEASE_LICENSES),cp $(lastword $(subst =, ,$(license))) \
	    $(RELEASE_FOLDER)/licenses/$(firstword $(subst =, ,$(license)))$(NEWLINE))
	cd $(BUILD) && $(PYTHON) -m zipfile -c $(RELEASE_NAME).zip $(RELEASE_NAME)

$(RELEASE_LIBUSB_SOURCE): $(LIBUSB_ARCHIVE)
	cp $< $@

# The files are named without their folder, as they are on the release's page.
$(RELEASE_CHECKSUMS): $(RELEASE_ZIP) $(RELEASE_APPIMAGE)
	cd $(BUILD) && sha256sum $(notdir $^) > $(@F)

$(PRODUCT_HEADER): Makefile
	@mkdir -p $(@D)
	printf '%s\n' '#define PRODUCT_TITLE "$(TITLE)"' '#define PRODUCT_NAME "$(NAME)"' \
	    '#define PRODUCT_VERSION "$(VERSION)"' \
	    '#define PRODUCT_VERSION_NUMBERS $(subst .,$(COMMA),$(VERSION)),0' > $@

$(BUILD)/windows/$(NAME).exe: $(WINDOWS_OBJECTS)
	$(WINDOWS_CC) $(WINDOWS_LDFLAGS) -o $@ $^ $(WINDOWS_LDLIBS)

$(BUILD)/windows/SDL3.dll: $(SDL_DLL)
	@mkdir -p $(@D)
	cp $< $@

$(BUILD)/windows/libusb-1.0.dll: $(LIBUSB_DLL)
	@mkdir -p $(@D)
	cp $< $@

$(BUILD)/windows/%.o: %.c | $(SDL_DLL) $(CHDR) $(PRODUCT_HEADER)
	@mkdir -p $(@D)
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) $(WINDOWS_CFLAGS) -c -o $@ $<

$(BUILD)/windows/symbols_main.o: $(SYMBOL_TABLE)
	@mkdir -p $(@D)
	$(WINDOWS_CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

# windres looks for the icon from where it is run, the port's folder.
$(BUILD)/windows/resources.o: src/resources_windows.rc icon/icon.ico $(PRODUCT_HEADER)
	@mkdir -p $(@D)
	$(WINDOWS_RC) -I $(BUILD) -o $@ $<

$(BUILD)/windows/libchdr/%.o: $(CHDR)/%.c
	@mkdir -p $(@D)
	$(WINDOWS_CC) -O2 $(CHDR_INCLUDES) -c -o $@ $<

# SDL's libusb is found by pkg-config in libusb's build alone, never the Linux one the computer may have.
$(SDL_DLL): | $(LIBUSB_DLL)
	mkdir -p external
	curl -sSL $(SDL_URL) | tar xz -C external
	PKG_CONFIG_LIBDIR=$(abspath $(LIBUSB_WINDOWS))/lib/pkgconfig cmake -S $(SDL_SOURCE) -B $(SDL_SOURCE)/build-windows \
	    -G Ninja -DCMAKE_BUILD_TYPE=Release \
	    -DCMAKE_TOOLCHAIN_FILE=$(abspath $(SDL_SOURCE))/build-scripts/cmake-toolchain-mingw64-x86_64.cmake \
	    -DCMAKE_INSTALL_PREFIX=$(abspath $(SDL_WINDOWS)) -DSDL_HIDAPI_LIBUSB=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF \
	    -DSDL_EXAMPLES=OFF
	cmake --build $(SDL_SOURCE)/build-windows
	cmake --install $(SDL_SOURCE)/build-windows

$(LIBUSB_ARCHIVE):
	mkdir -p external
	curl -sSL -o $@ $(LIBUSB_URL)

$(LIBUSB_DLL): | $(LIBUSB_ARCHIVE)
	tar xjf $(LIBUSB_ARCHIVE) -C external
	cd $(LIBUSB_SOURCE) && ./configure --host=x86_64-w64-mingw32 --prefix=$(abspath $(LIBUSB_WINDOWS)) --disable-static
	$(MAKE) -C $(LIBUSB_SOURCE) install

$(CHDR):
	mkdir -p external
	curl -sSL $(CHDR_URL) | tar xz -C external

$(CHDR_FILES): | $(CHDR)

$(BUILD)/linux/$(NAME): $(LINUX_OBJECTS)
	$(LINUX_CC) $(LINUX_LDFLAGS) -o $@ $^ $(LINUX_LDLIBS)

$(BUILD)/linux/%.o: %.c | $(CHDR) $(PRODUCT_HEADER)
	@mkdir -p $(@D)
	$(LINUX_CC) $(CPPFLAGS) $(CFLAGS) $(LINUX_CFLAGS) -c -o $@ $<

$(BUILD)/linux/symbols_main.o: $(SYMBOL_TABLE)
	@mkdir -p $(@D)
	$(LINUX_CC) $(CPPFLAGS) $(CFLAGS) -c -o $@ $<

$(BUILD)/linux/libchdr/%.o: $(CHDR)/%.c
	@mkdir -p $(@D)
	$(LINUX_CC) -O2 $(CHDR_INCLUDES) -c -o $@ $<

$(SYMBOL_TABLE): ../config/symbols.main.txt ../tools/generate_port_symbols.py
	@mkdir -p $(@D)
	$(PYTHON) ../tools/generate_port_symbols.py $@ $<

clean:
	rm -rf $(BUILD)

-include $(WINDOWS_OBJECTS:.o=.d) $(LINUX_OBJECTS:.o=.d) $(WINDOWS_TEST_OBJECTS:.o=.d) $(LINUX_TEST_OBJECTS:.o=.d)
