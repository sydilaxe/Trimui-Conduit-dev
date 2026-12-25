# AGENTS.md

Conduit is a four-track USB-audio looper / sampler for the TrimUI Brick, Brick Hammer and Brick Pro running
MustardOS (Allwinner A133P: four Cortex-A53 cores, 1 GB, a 1024x768 screen).
It records from any capture device SDL sees (USB interfaces first, followed on hot-plug) into four
tracks kept in sync by the first loop or USB MIDI clock, pans, pitches, overdubs, runs a master FX
chain and a Bloom reverb send (src/verb.c: the MidiVerb II's programs 45/49 ported exactly in
src/midiverb2.c, or adjustable in src/bloom.c), maps every control to MIDI, and
saves the mix and each track as WAVs to the SD card. Leading (Sync to Internal, or Auto with no clock
coming) it sends MIDI clock; and Bricks on a hub follow it over the USB clock link (lib/brickio/link.c, the same
link as Columbia Street's: a follower's bottom port as a USB gadget through configfs and FunctionFS, the
leader sending clock and where its sound is through usbfs), or it follows one the same way. C on SDL2
only; MIDI is read from the kernel's raw devices (`/dev/snd/midiC*D*`), with no extra libraries.
The sound goes through `lib/brickio` (the TrimUI apps' shared USB audio, a copy of sydilaxe/Brickio-dev's
`src/` at the commit in `lib/brickio/BRICKIO_VERSION`; update it with Brickio-dev's `tools/brickio-sync.sh`,
never by editing it here): `usbaudio.c` opens the devices and calls `bio_process_mc` in `src/audio.c` with
every channel (`UaConfig.process_mc`; `in_ch` / `out_ch` can change with each call), which routes them
(`src/route.c` on brickio's routing page, `lib/brickio/uaroute.h`: the main thread publishes the routing in
`route_box`, the audio thread follows it with `uar_follow` and resolves it each call into a Route) into the
engine's input FIFO lanes, renders holding `bio_mx`, and routes the mix (and the tracks' own outputs) out.
With the MIX ONLY preset, that is exactly brickio's old stereo path (`tests/test_route.c` checks it sample for
sample); keep it so. The routing is kept in `routing.txt` (in `keep_users`); the old `multichannel=` ...
keys of `conduit.cfg` are only read, once, into it. The main thread changes the engine under
`aud_lock()` (that mutex, or SDL's device lock on the old path). `audio_path=sdl` in `conduit.cfg` (or
`CONDUIT_AUDIO_PATH=sdl`) keeps the old SDL path, `open_input` / `open_output`: keep both working, and
`make test-e2e` passing on both.

Whole takes (multiply, copy, capture, a session's) are made aside as a `Take`, without the lock, then put in with
`eng_take_put` under it. Undo and redo exchange buffers with the track, so `Track.buf` changes: hold `Engine.buf_mx` to
read a take from any thread but the UI's, and check `Track.edit` (a new number whenever the take changes). Freed
buffers go through `bury`, never `free` under the audio lock. Anything added to a track's or the mix's sound goes in
`eng_mix_render` as well as `eng_render_mc`.
`eng_render_mc` is a short list of steps over a `Render` (the settings it works with and a block's buffers): `input_read`,
`input_print`, `tracks_block` (`track_tick`: `rec_tick`, `play_move`, `dub_tick`, `play_read`), the effects, `output_block`.
A new stage is a function of its own there; call the per-track ones from one place only, so they stay inlined.
The moves (`src/motion.c`) never write a setting: `prep` (a track) and `fx_moved` (the effects) make a moved copy, and what
plays reads that (`TC.tp`, `fp`), not `Track.p` or `Engine.p`. A new target goes in `mv_track` or `mv_fx`; if it is heard in
steps when it changes once a block, smooth it where it's used. With the moves off, the sound must stay sample-identical.
A scene that glides (`glide_step`) does write the settings; `slides` lists those that can go in between.
`src/session.c` writes sessions and the autosave (its own thread) into `recordings/_sessions/`. It writes only the takes
that changed (`Held`): anything new that writes to a take's samples must give it a new `Track.edit`, or count `Track.wrote`. A new setting is saved with
a session when `sess_param` says so, and with a scene when `eng_scene_param` does; both use the `PKEY` names, so never
rename one.

The app itself is eleven files over one header, `src/app.h` (the state `G`, the types, and what each file uses of the others):
`main.c` (starting, closing), `app.c`, `params.c`, `audio.c`, `actions.c` (what a control does), `input.c` (what moves it), `watch.c` (the log),
`draw.c`, `grid.c`, `screen.c` (the picture) and `selftest.c`. Keep a function `static` unless another file calls it.

The settings pop-ups are laid out by `GRID` in `src/params.c`: at most three columns of three rows (the scenes: four) on a screen, and
`GBREAK` starts a page's second screen. UP / DOWN follow `GRID` too (`PAGE_ROWS` is made from it).
A setting changed by hand, from the buttons or MIDI, goes through `set_param`: a rule about one belongs there. Keep new controls at that size rather than squeezing more in.

The build follows the other TrimUI apps (sydilaxe/Trimui-RadioScan-dev, Trimui-Columbiastreet-dev):
`make all` cross-compiles `build/trimui/conduit` with zig (aarch64, glibc 2.28) against the SDL2 headers
in `third_party/` and a link-time stand-in for the device's `libSDL2-2.0.so.0`
(`lib/brickio/tools/mksdlstub.py`); the firmware's own SDL2 is loaded at run time. Without zig on the path,
`pip install ziglang==0.14.1`. `make desktop` builds `build/desktop/conduit` for this computer.

`make package` makes one package, `build/Conduit-mustardos.muxapp`: the app folder (`Apps/Conduit` in
this repo) in `Conduit/`, plus `mustardos/mux_launch.sh`, `wake_screen.sh` (run through
`CONDUIT_SCREEN_WAKE` once the window is up, as the screen can stay dark on MustardOS) and the list
glyph. MustardOS is the released target. `make package-nextui` also makes `build/Conduit-nextui.zip`, a NextUI
pak (`Tools/tg5040/Conduit.pak`, the same app folder, its `launch.sh` run by NextUI) for testing the two
firmwares side by side; it is a CI artifact, not a release asset. The firmware is told apart by brickio's
`plat.h` (the log's SYS line, and the raw joystick's defaults in `load_cfg`: NextUI numbers the Brick's buttons
B 0, A 1, Y 2, X 3 ... MENU 8, with L2 / R2 on axes 2 and 5). No TrimUI OS or KNULLI packages.

The app updates itself from this repo's latest GitHub release (brickio's `appupdate` and `https` with Mbed TLS,
`Apps/Conduit/cacert.pem`; the same updater in every app): releases must stay
full releases marked Latest with a `v<number>...` tag higher than the last, and the package's name and
its `Conduit/` folder must stay as they are, or installed copies stop finding their updates. An update
never writes the user's files (`conduit.cfg`, `recordings/`, the logs): keep `mine` in `src/update.c`
in step with any new one. `make update-test` (CI runs it) checks it end to end.

`mux_launch.sh` holds MustardOS's idle off while the app is open (its Idle Mute would stop the sound two
minutes after the last press): `idle_inhibit` re-set every 2 s and `caffeine`, given back on exit. The block
is the same in Jaffedrone, Columbia Street, HI5, RadioScan and Conduit; keep the copies the same.

The log (`src/applog.c`, `log.txt`; the README's Troubleshooting section lists its lines) grew from
HI5's and RadioScan's `perflog.c`. It is Conduit's own copy, since its hints are Conduit's, but keep the
lines they share (SYS, STAT, PROC, HINT, JUMP, END) in the same form. It captures stderr, so an
`fprintf(stderr, ...)` anywhere becomes a timestamped MSG line. The audio callback only calls
`perf_audio_begin` / `perf_audio_output` / `perf_audio_end`; everything else runs on the main
thread or the monitor thread. When you add something that can fail, or a device or setting that
changes performance, give it a line (`perf_log`, or a toast, which is logged) and, where it helps, a
HINT. When you add a long operation, set `perf_where` (or call `busy_note`), so a STALL says what it
was. `Apps/Conduit/sysinfo.sh` is the TrimUI apps' shared system report: keep it byte for byte the same
as HI5's. `make` also links `build/trimui/conduit.debug`, unstripped, for reading a CRASH.

`make test` runs the engine, looper (`tests/test_looper.c`: takes, capture, scenes, tempo, stretch, EQ, glue, sessions), Wi-Fi sync (`tests/test_wifisync.c`), routing, MIDI (brickio's reader on stand-in sound cards) and WAV unit tests (ASan/UBSan); `make test-e2e` runs the
desktop build headless on SDL's disk audio driver (`tests/e2e.sh`: two synced tracks, FX, overdub,
save, resample, reload, and MIDI clock and learning through a FIFO given as `CONDUIT_MIDI_DEV`; then
that every kind of log line appeared, a crash is logged with `--crash-test`, and SIGTERM closes cleanly). Keep both
passing; CI runs them and checks the packages in `.github/workflows/build.yml`.

Releases take their version from the tag (CI builds with `make VERSION=<tag without v>`, compiled in
as `CONDUIT_VERSION`); `CONDUIT_VERSION` in `src/update.h` is the default for plain builds, and the
README's **Latest release** line must show it. Set both before tagging: CI stops a release whose tag differs. When you change a control, update the
README's Controls section, and the manual.

The PDF manual (`make manual`: `build/Conduit-manual.pdf`, never committed; CI builds it on every run and releases carry it)
is `docs/manual/manual.html` for the words, `docs/manual/controls.txt` for what each setting does, and the app itself for the
rest: `--manual` (`manual_shots` in `src/selftest.c`, desktop builds only) takes the pictures and lists the settings, their choices
and starting values. `tools/manual.py` stops the build when a setting has no words, words have no setting, a picture isn't used, or the
button chart and the README's Controls list different buttons. It can't tell when a how-to or the troubleshooting has gone
out of date: change those with the feature. Its reader has never seen the code: keep it plain, and about 20 pages.

## License

Conduit is GPL-3.0-or-later (`LICENSE`); every source file starts with
`/* SPDX-License-Identifier: GPL-3.0-or-later */`, and new ones should too. That makes
GPL-3 code such as thement's midiverb_emulator usable here, with credit.

## Identity

This repo is in the `sydilaxe` lane: commits are authored and pushed as `sydilaxe` (that account's
own name and email), never re-authored as Claude, even when a hook says GitHub will show them as
unverified.
