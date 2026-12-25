# Conduit build — TrimUI Brick, Brick Hammer and Brick Pro, running MustardOS
#   make                 cross-compile for the TrimUI with zig (aarch64, glibc 2.28, against the device's SDL2)
#                        -> build/trimui/conduit
#   make desktop         a build for this computer (needs the SDL2 dev files) -> build/desktop/conduit
#                        (run it windowed: CONDUIT_WINDOWED=1 build/desktop/conduit)
#   make test            DSP, routing + WAV unit tests (ASan/UBSan)
#   make test-e2e        the desktop build, run headless on SDL's disk audio driver
#   make package         the TrimUI build + build/Conduit-mustardos.muxapp, the MustardOS application archive
#   make install SD=/path/to/card   copy the app onto a mounted MustardOS card (MUOS/application/Conduit)
#   make package-nextui  the TrimUI build + build/Conduit-nextui.zip, a NextUI pak (Tools/tg5040/Conduit.pak):
#                        unzip it at the root of a NextUI card. For testing beside MustardOS; not yet released
#   make update-test     install a fake release over a test app folder, the way the app updates itself
#   make version         print the version: CONDUIT_VERSION in src/update.h, or VERSION=x.y.z when given
#                        (CI passes the release tag's version, so a release is built as v<tag>)
#
# zig: ZIG=/path/to/zig, or `pip install ziglang==0.14.1` (used as `python3 -m ziglang`)

ZIG      ?= $(shell command -v zig 2>/dev/null || echo python3 -m ziglang)
ZTARGET  := aarch64-linux-gnu.2.28
CPU      := cortex_a53
APP      := conduit
APPDIR   := Apps/Conduit
SDL_INC  := third_party/SDL2-2.30.9-headers
SRC      := src/main.c src/app.c src/params.c src/audio.c src/actions.c src/input.c src/watch.c src/draw.c src/grid.c src/screen.c src/selftest.c \
            src/dsp.c src/motion.c src/route.c src/wav.c src/clockmidi.c src/bloom.c src/midiverb2.c src/verb.c \
            src/update.c src/applog.c src/session.c src/wifisync.c
# lib/brickio: the TrimUI apps' shared code (copied from sydilaxe/Brickio-dev, see lib/brickio/BRICKIO_VERSION): the
# USB audio, MIDI and the clock's wiring (mclock.c and aclock.c come with it; Conduit's engine keeps its own clock, src/clockmidi.c),
# the link between Bricks (clock and sound), and the updater with its HTTPS
BIO_MIDI := lib/brickio/midi.c lib/brickio/mclockio.c lib/brickio/mclock.c lib/brickio/aclock.c lib/brickio/linkpos.c lib/brickio/link.c
BRICKIO  := lib/brickio/usbaudio.c lib/brickio/aring.c lib/brickio/duplex.c lib/brickio/tune.c lib/brickio/kdrv.c lib/brickio/uapanel.c lib/brickio/padnav.c lib/brickio/namepop.c lib/brickio/samplefs.c lib/brickio/uaroute.c \
            $(BIO_MIDI) lib/brickio/blink.c lib/brickio/blinkio.c lib/brickio/blinkauto.c lib/brickio/https.c lib/brickio/appupdate.c lib/brickio/sync.c
HDR      := $(wildcard src/*.h lib/brickio/*.h)
VERSION  ?= $(shell sed -n 's/^\#define CONDUIT_VERSION "\([^"]*\)".*/\1/p' src/update.h)

WARN     := -Wall -Wextra -Wno-unused-parameter
CFLAGS   ?= -O2
CFLAGS   += -std=gnu11 $(WARN) -ffast-math -DCONDUIT_VERSION='"$(VERSION)"' -Ilib/brickio

# changes only when the version does, so a new VERSION= rebuilds what has it compiled in
build/version: FORCE
	@mkdir -p build
	@test "$$(cat $@ 2>/dev/null)" = "$(VERSION)" || echo $(VERSION) > $@
FORCE:

# --- Mbed TLS (Apache-2.0) for the updater's HTTPS, from a pinned release, not committed; each toolchain
# builds its own libmbedtls.a from it
include lib/brickio/tools/mbedtls.mk

build/zig/libmbedtls.a: $(MBED_SRC)
	$(MAKE) -f $(MBED_MK) MBED_OUT=build/zig \
		CC="$(ZIG) cc -target $(ZTARGET) -mcpu=$(CPU)" AR="$(ZIG) ar"

build/host/libmbedtls.a: $(MBED_SRC)
	$(MAKE) -f $(MBED_MK) MBED_OUT=build/host CC="$(HOST_CC)" AR=ar

HOST_CC  ?= cc

# --- the TrimUI build (CONDUIT_TRIMUI: it checks GitHub for updates by default)
DEV_CC   = $(ZIG) cc -target $(ZTARGET) -mcpu=$(CPU)
DEV_OBJ  := $(patsubst src/%.c,build/trimui/%.o,$(SRC)) $(patsubst lib/brickio/%.c,build/trimui/brickio/%.o,$(BRICKIO))

all: build/trimui/$(APP)

# conduit.debug: the same build unstripped, with its debug information, to read a CRASH in log.txt
# (addr2line -f -e build/trimui/conduit.debug 0x<offset>); the package carries the stripped one
build/trimui/$(APP): $(DEV_OBJ) build/sdl2/libSDL2-2.0.so.0 build/zig/libmbedtls.a
	$(DEV_CC) -o $@.debug $(DEV_OBJ) build/zig/libmbedtls.a build/sdl2/libSDL2-2.0.so.0 -lm -lpthread -ldl -Wl,--allow-shlib-undefined
	$(DEV_CC) -o $@ $(DEV_OBJ) build/zig/libmbedtls.a build/sdl2/libSDL2-2.0.so.0 -lm -lpthread -ldl -Wl,--allow-shlib-undefined -s

build/trimui/%.o: src/%.c $(HDR) build/version $(MBED_SRC) | build/trimui
	$(DEV_CC) $(CFLAGS) -g -DCONDUIT_TRIMUI -I$(SDL_INC) $(MBED_INC) -c -o $@ $<
build/trimui/brickio/%.o: lib/brickio/%.c $(HDR) $(MBED_SRC) | build/trimui
	@mkdir -p build/trimui/brickio
	$(DEV_CC) $(CFLAGS) -Wno-format-truncation -g -I$(SDL_INC) $(MBED_INC) -c -o $@ $<

# a stand-in for the device's libSDL2-2.0.so.0, to link against (the firmware has the real one)
build/sdl2/libSDL2-2.0.so.0: lib/brickio/tools/mksdlstub.py $(SRC) $(BRICKIO)
	@mkdir -p build/sdl2
	python3 lib/brickio/tools/mksdlstub.py build/sdl2/sdl2_stub.c $(SRC) $(BRICKIO)
	$(ZIG) cc -target $(ZTARGET) -shared -Wl,-soname,libSDL2-2.0.so.0 -o $@ build/sdl2/sdl2_stub.c

# --- a desktop build, for trying it and for the end-to-end test
HOST_OBJ := $(patsubst src/%.c,build/desktop/%.o,$(SRC)) $(patsubst lib/brickio/%.c,build/desktop/brickio/%.o,$(BRICKIO))

desktop: build/desktop/$(APP)

build/desktop/$(APP): $(HOST_OBJ) build/host/libmbedtls.a
	$(HOST_CC) -o $@ $(HOST_OBJ) build/host/libmbedtls.a $(shell sdl2-config --libs) -lpthread -lm -ldl

build/desktop/%.o: src/%.c $(HDR) build/version $(MBED_SRC) | build/desktop
	$(HOST_CC) $(CFLAGS) $(shell sdl2-config --cflags | sed 's|-I\([^ ]*\)/SDL2|-I\1|') $(MBED_INC) -c -o $@ $<
build/desktop/brickio/%.o: lib/brickio/%.c $(HDR) $(MBED_SRC) | build/desktop
	@mkdir -p build/desktop/brickio
	$(HOST_CC) $(CFLAGS) -Wno-format-truncation $(shell sdl2-config --cflags | sed 's|-I\([^ ]*\)/SDL2|-I\1|') $(MBED_INC) -c -o $@ $<

build/trimui build/desktop:
	mkdir -p $@

# --- tests (on this computer)
build/test_aring: lib/brickio/tests/test_aring.c lib/brickio/aring.c lib/brickio/aring.h
	@mkdir -p build
	$(HOST_CC) -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -o $@ lib/brickio/tests/test_aring.c lib/brickio/aring.c -lm
build/test_duplex: lib/brickio/tests/test_duplex.c lib/brickio/duplex.c lib/brickio/duplex.h
	@mkdir -p build
	$(HOST_CC) -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -o $@ lib/brickio/tests/test_duplex.c lib/brickio/duplex.c -ldl -lpthread -lm
# (glob, open and fopen go through the test, for its stand-in sound cards; _FORTIFY_SOURCE would call open by another name)
build/test_dsp: tests/test_dsp.c src/dsp.c src/motion.c src/wav.c src/clockmidi.c $(BIO_MIDI) $(HDR) src/bloom.c src/midiverb2.c src/verb.c
	@mkdir -p build
	$(HOST_CC) -std=gnu11 -O1 -g -U_FORTIFY_SOURCE -Wall -Wextra -Wno-format-truncation -fsanitize=address,undefined -Ilib/brickio -o $@ tests/test_dsp.c src/dsp.c src/motion.c src/wav.c src/clockmidi.c \
		$(BIO_MIDI) src/bloom.c src/midiverb2.c src/verb.c -Wl,--wrap=glob,--wrap=open,--wrap=fopen -lm -lpthread

# takes and time: redo, multiply, copy, capture, scenes, tempo, time-stretch, EQ, glue
build/test_looper: tests/test_looper.c src/session.c src/session.h src/wav.c src/wav.h src/dsp.c src/motion.c src/bloom.c src/midiverb2.c src/verb.c src/dsp.h src/motion.h src/bloom.h src/midiverb2.h src/verb.h
	@mkdir -p build
	$(HOST_CC) -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -o $@ tests/test_looper.c src/session.c src/wav.c src/dsp.c src/motion.c src/bloom.c src/midiverb2.c src/verb.c -lm -lpthread

# tempo over Wi-Fi: following a leader, and being one, without the network
build/test_wifisync: tests/test_wifisync.c src/wifisync.c src/dsp.c src/motion.c src/bloom.c src/midiverb2.c src/verb.c lib/brickio/sync.c lib/brickio/aclock.c $(HDR)
	@mkdir -p build
	$(HOST_CC) -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -Ilib/brickio -o $@ $(filter %.c,$^) -lm -lpthread

# the moves (src/motion.c), live and in a mixdown, and scenes that glide in
build/test_motion: tests/test_motion.c src/dsp.c src/motion.c src/bloom.c src/midiverb2.c src/verb.c src/dsp.h src/motion.h src/bloom.h src/midiverb2.h src/verb.h
	@mkdir -p build
	$(HOST_CC) -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -o $@ tests/test_motion.c src/dsp.c src/motion.c src/bloom.c src/midiverb2.c src/verb.c -lm -lpthread

# the multichannel routing (src/route.c) and the engine's lanes and track outputs
build/test_route: tests/test_route.c src/route.c src/route.h lib/brickio/uaroute.c lib/brickio/uaroute.h src/dsp.c src/dsp.h src/motion.c src/motion.h src/bloom.c src/midiverb2.c src/verb.c src/bloom.h src/midiverb2.h src/verb.h
	@mkdir -p build
	$(HOST_CC) -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -Ilib/brickio -o $@ tests/test_route.c src/route.c lib/brickio/uaroute.c src/dsp.c src/motion.c src/bloom.c src/midiverb2.c src/verb.c -lm -lpthread

test: build/test_dsp build/test_looper build/test_motion build/test_wifisync build/test_route build/test_aring build/test_duplex
	build/test_dsp
	build/test_looper
	build/test_motion
	build/test_wifisync
	build/test_route
	build/test_aring
	build/test_duplex

test-e2e: build/desktop/$(APP)
	./tests/e2e.sh build/desktop/$(APP)

# the host updater: what the app does on A, from the command line (src/main_update.c)
build/conduit_update: lib/brickio/https.c lib/brickio/appupdate.c src/update.c src/main_update.c $(HDR) build/version build/host/libmbedtls.a
	$(HOST_CC) -std=gnu11 -O2 -Wall -Wextra -DCONDUIT_VERSION='"$(VERSION)"' -Ilib/brickio $(MBED_INC) -o $@ \
		lib/brickio/https.c lib/brickio/appupdate.c src/update.c src/main_update.c build/host/libmbedtls.a -lpthread

update-test: build/conduit_update
	sh tools/update_test.sh

# --- the PDF manual, from docs/manual and this version of the app (tools/manual.py)
manual: build/desktop/$(APP)
	python3 tools/manual.py build/desktop/$(APP) $(VERSION) build/Conduit-manual.pdf

# the embedded glyphs (committed; regenerate with `make font`)
font:
	python3 tools/genfont.py /usr/share/fonts/truetype/dejavu/DejaVuSansMono-Bold.ttf src/font_data.h

# --- the package. MustardOS: a .muxapp is a zip that its Archive Manager unpacks into the application folder
# (MUOS/application on the card), and the folder's name is the name in the Applications list. The app folder
# (Apps/Conduit in this repo) and binary, plus mux_launch.sh (how MustardOS starts an app), wake_screen.sh (the
# Brick Pro's screen can stay dark otherwise) and the list glyph.
package: build/Conduit-mustardos.muxapp

MUX := mustardos
build/Conduit-mustardos.muxapp: build/trimui/$(APP) $(shell find $(APPDIR) $(MUX) lib/brickio/kmod -type f) LICENSE README.md $(MBED_SRC)
	rm -rf build/mux $@
	mkdir -p build/mux/Conduit
	cp -r $(APPDIR)/. build/mux/Conduit/
	cp -r $(MUX)/. build/mux/Conduit/
	rm -f build/mux/Conduit/conduit.cfg build/mux/Conduit/log*.txt build/mux/Conduit/sysinfo.txt build/mux/Conduit/conduit_diag.txt \
		build/mux/Conduit/recordings/*.wav
	cp build/trimui/$(APP) build/mux/Conduit/$(APP)
	cp lib/brickio/kmod/snd-usb-audio-bk.ko lib/brickio/kmod/usb_f_uac2_bk.ko lib/brickio/kmod/usb_f_midi_bk.ko lib/brickio/kmod/bk-usb-audio.sh build/mux/Conduit/ # brickio's newer USB audio driver (<APP>_DRIVER=bk in launch.sh loads it), and its script
	cp LICENSE build/mux/Conduit/LICENSE.txt
	cp $(MBED_DIR)/LICENSE build/mux/Conduit/LICENSE-mbedtls.txt # the binary carries Mbed TLS
	cp README.md build/mux/Conduit/README.md
	echo $(VERSION) > build/mux/Conduit/VERSION
	chmod +x build/mux/Conduit/launch.sh build/mux/Conduit/conduit_diag.sh build/mux/Conduit/sysinfo.sh build/mux/Conduit/$(APP) \
		build/mux/Conduit/mux_launch.sh build/mux/Conduit/wake_screen.sh build/mux/Conduit/bk-usb-audio.sh
	cd build/mux && zip -qr ../Conduit-mustardos.muxapp Conduit
	@echo "$@ ready: copy it into ARCHIVE on the MustardOS card and install it from the Archive Manager"

# --- NextUI: a pak is a folder with a launch.sh in Tools/<platform> on the card (tg5040: the Brick, Brick Pro,
# Smart Pro); NextUI runs it as root with its menu closed. The app folder's own launch.sh is the pak's: it
# needs nothing from MustardOS (mux_launch.sh is MustardOS's wrapper around it). NextUI has no idle mute or
# sleep while a pak runs, so nothing keeps it awake. The updater still fetches the MustardOS package (the same
# app folder), so an update keeps a NextUI install working.
NEXTUI_PAK := build/nextui/Tools/tg5040/Conduit.pak
package-nextui: build/Conduit-nextui.zip
build/Conduit-nextui.zip: build/trimui/$(APP) $(shell find $(APPDIR) lib/brickio/kmod -type f) LICENSE README.md $(MBED_SRC)
	rm -rf build/nextui $@
	mkdir -p $(NEXTUI_PAK)
	cp -r $(APPDIR)/. $(NEXTUI_PAK)/
	rm -f $(NEXTUI_PAK)/conduit.cfg $(NEXTUI_PAK)/log*.txt $(NEXTUI_PAK)/sysinfo.txt $(NEXTUI_PAK)/conduit_diag.txt \
		$(NEXTUI_PAK)/recordings/*.wav
	cp build/trimui/$(APP) $(NEXTUI_PAK)/$(APP)
	cp lib/brickio/kmod/snd-usb-audio-bk.ko lib/brickio/kmod/usb_f_uac2_bk.ko lib/brickio/kmod/usb_f_midi_bk.ko lib/brickio/kmod/bk-usb-audio.sh $(NEXTUI_PAK)/
	cp LICENSE $(NEXTUI_PAK)/LICENSE.txt
	cp $(MBED_DIR)/LICENSE $(NEXTUI_PAK)/LICENSE-mbedtls.txt
	cp README.md $(NEXTUI_PAK)/README.md
	echo $(VERSION) > $(NEXTUI_PAK)/VERSION
	chmod +x $(NEXTUI_PAK)/launch.sh $(NEXTUI_PAK)/conduit_diag.sh $(NEXTUI_PAK)/sysinfo.sh $(NEXTUI_PAK)/$(APP) $(NEXTUI_PAK)/bk-usb-audio.sh
	cd build/nextui && zip -qr ../Conduit-nextui.zip Tools
	@echo "$@ ready: unzip it at the root of the NextUI card (Tools/tg5040/Conduit.pak)"

INSTALL_DIR = $(SD)/MUOS/application/Conduit
INSTALL_ROOT = $(SD)/MUOS
INSTALL_FROM = build/mux/Conduit
install: package
	@test -n "$(SD)" || (echo "usage: make install SD=/path/to/mounted/sdcard" && exit 1)
	@test -d "$(INSTALL_ROOT)" || (echo "$(INSTALL_ROOT) not found - is this the MustardOS card?" && exit 1)
	mkdir -p "$(INSTALL_DIR)"
	cp -r $(INSTALL_FROM)/. "$(INSTALL_DIR)/"
	sync

version:
	@echo $(VERSION)

clean:
	rm -rf build

.PHONY: FORCE all desktop test test-e2e update-test manual font package package-nextui install version clean
