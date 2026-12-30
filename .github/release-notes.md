Conduit, a four-track USB-audio looper (MIDI clock sync and MIDI mapping over USB) for the TrimUI Brick, Brick Hammer and Brick Pro running
MustardOS.

**Install on MustardOS**

Copy `Conduit-mustardos.muxapp` into the `ARCHIVE` folder of the first SD card, install it from
**Applications → Archive Manager**, then open **Applications → Conduit**. Press MENU to quit.

## New in v1.8

- **Up to four USB interfaces at once**, on a powered hub: OUTPUT 2 to 4 and INPUT 2 to 4 on the audio pop-up's **MORE** page (hold
  MENU) join more interfaces to the first (BrickIO 0.13.0).
- **An interface for each loop**: ROUTING's **STEREO TRACKS** gives each track its own. The new preset **TWO OUTS** puts tracks 1 and 2 on
  1-2 and tracks 3 and 4 on 3-4. The tracks' own outputs have volume, pan and mute, but not the master effects or reverb.
- **Changed:** with STEREO TRACKS, a track whose output isn't there was silent. It now plays on 1-2 with track 1, so unplugging an
  interface doesn't lose a loop.
- Not yet tried on a Brick with several real interfaces.

## Fixed in v1.7.2

- **No feedback with no interface plugged in.** Conduit could take its own output as its input: with *Input monitor* up it fed back, and a
  take could record Conduit itself. With no USB interface there is now no input, unless you choose one by name (*Input device* on the IO
  page). The same goes for the old SDL path (BrickIO 0.10.2).

## New in v1.7.1

- **The audio pop-up is one page** (hold MENU). What is set once, like LATENCY, AUDIO MODE and DRIVER, is on the page its **MORE** row
  opens, with the status in full.
- **The Roland E-4** goes to the newer USB audio driver by itself; it was silent on the built-in one. The switch by itself
  hasn't been tried on an E-4 yet.
- **An interface that stops answering no longer freezes the app.**
- **Fewer needless buffer changes**: AUTO's buffer no longer grows because an interface was unplugged (BrickIO 0.10.0).
- A loading screen while the sound and the last session open.

## New in v1.7

- **Moves: loops that change by themselves.** Two for each track (TRACK, second screen) and one for the effects (EFFECTS,
  second screen). Choose what moves (volume, pan, pitch, the loop window, filter, EQ, sends, scatter, or an effect), its
  shape, its rate, on the bar or free, and its depth. The setting itself stays where you put it.
- **Scenes can glide.** *Glide* on the MIX page brings a scene in over 1/2 to 16 bars instead of all at once.
- **Buttons can wait for the beat.** *Buttons* on the SYNC page has play, stop, mute, reverse, the sends and scatter go in on the
  next beat or bar, or in 2 or 4 bars, several tracks at once. The same press again calls it off.
- **Tempo over Wi-Fi.** *Wi-Fi* on the SYNC page follows or leads HI5, Jaffedrone and other Bricks on the same network.
- **Loops that wear like tape**, a third choice for *Decay*: each pass loses a little of its highs and its level.
- **FX and reverb sends** are on TRACK's first screen now.

**Fixed:**

- **Shortened loops stay on the bar.** A synced loop with its window shortened (TRACK → Start / End, or the left stick)
  slipped 7.5 ms off the bar on every pass: a one-bar window was 90 ms off after twelve bars. Shortened windows in saved
  sessions now play up to 10 ms longer.
- **No click when the window moves.** Moving the window of a synced loop while it played could click.
- **Fewer dropouts on some USB interfaces**: one that asks for more sound than it sends (a 1010music bluebox, for one) no longer
  runs the output dry (BrickIO 0.9.7).

## New in v1.6

- **BRICK AUDIO** on the audio pop-up: one Brick plays into another over USB. SEND plays this app into every Brick listening;
  LISTEN makes the other Brick this one's input. It needs a powered hub, and hasn't been tried on two Bricks yet.
- **IPAD USB** also has 4 and 8 channels each way (RECORD 4 CH / 8 CH, SAMPLE 4 CH / 8 CH). **ROUTING** decides which track uses which
  channel: on MIX + TRACKS with RECORD 8 CH, the iPad gets the mix on 1-2 and the tracks on 3-6.
- **MIDI**: an interface with several MIDI ports has all of them open, not just the first, and a new MIDI device is found at once.
  Clock and notes are handled at real-time priority. Conduit now shares this code with the other sydilaxe apps.
- The manual explains the audio pop-up's CLOCK, USB MIDI and IPAD USB rows.
- The updater is now the one every sydilaxe app shares. It takes over from the update after this one.

## New in v1.5.1

**A manual.** `Conduit-manual.pdf`, below: a quick start, a one-page button chart to print, every screen and setting
explained, how-tos, and what to try when something is wrong. It is made anew with each version.

**Easier to read.** The lettering is plain and solid; its thin strokes no longer fade into the metal.

**Sessions save faster.** Saving, and the autosave, write only the loops that changed, and opening a long session needs
less memory.

**A full SD card no longer costs your settings.** With no room left, closing Conduit used to empty `conduit.cfg`, and
with it every setting and MIDI mapping. The settings, audio and routing files now keep their last good copy, and a
settings save that fails is in `log.txt`.

**Safer updates.** The updater only installs from a server whose certificate it has checked, and never over plain HTTP.

**Fixed in the audio pop-up** (hold MENU):

- **USB MIDI: OFF** now works. It was saved but did nothing. It's for interfaces whose MIDI makes the sound stall, such
  as the bluebox; other MIDI interfaces keep working.
- **IPAD USB: OFF** gives the bottom port back to the clock link between Bricks. The link used to stay off until
  Conduit was restarted.

**Fixed:** a loop recorded very hot no longer draws over the tracks next to it.

**Also:** brickio 0.7.7, the TrimUI apps' shared USB audio.

**Tidied:** the MIDI list no longer offers the old multichannel settings, which did nothing since the routing page
replaced them.

## New in v1.5

**New: sessions and autosave.** Keep the four loops, the mix, the effects and the scenes, and open them again (FILES).
What you're playing is saved by itself every 20 seconds or so; after a flat battery it's there as *LAST*.

**New: capture.** START + A turns the last bars you played into a loop, even if you weren't recording.

**New: scenes.** Four snapshots of the mix, brought in on the bar (MIX page, START + L1 / R1).

**New: time-stretch**, as an option per track: change the pitch and stay in time, or follow a tempo at the same
pitch. Tape-style stays the default.

**New: metronome, count-in and a set or tapped tempo** (SYNC).

**New: glue compressor** on the mix, and an **EQ and filter** on each track.

**New: redo** (START + B), **double a loop** (START + X), **copy** (START + Y) and **swap** (START + ← / →) tracks.

**Easier to read:** the settings pop-ups use the whole screen, with bigger knobs, switches
and text.

**Fixed:** a crash that could happen when a track was erased while its waveform was on screen.

**Held buttons keep the same pace in every sydilaxe app** (brickio's `padnav`): on the settings pages, ↑ / ↓
walk at a steady pace and ← / → speed up the longer they're held (not while **L2** holds them to fine steps).
The face buttons stay the looper's.

**New: start and stop from the front panel.** A tap of **START** plays / stops every track (synced ones come
back in time with the bar), and holding **START** with **↑ / ↓** picks the track.
Saving the mix and the tracks has moved to **SELECT + START**.

**New: name your saves.** After saving (SELECT + START, or SELECT + A for one track) a pop-up names the files
and puts them in a folder inside `recordings/`, an existing one or a new one, on an on-screen keyboard. B keeps
them as saved. FILES lists what's in the folders too.

**New: the routing page.** Conduit's multichannel settings are now brickio's routing page, the same page as
in the other TrimUI apps: hold MENU, choose **ROUTING** and press A. Presets *MIX ONLY* (stereo, as before),
*MIX + TRACKS* and *STEREO TRACKS*, or each track's own input and output (a pair or one channel), with a
short dip in place of a click when it changes. **IO → Routing** steps the presets too. Your old multichannel
settings are carried over into `routing.txt` the first time.

**New: multichannel (brickio 0.7.2).** Off by default, and with it off the sound is stereo as before. Turned on
on the routing page, an interface with more channels (an MCHStreamer's 8 / 8, a MixPre) gets each
track on its own output, *Mix + tracks* (1-2 the mix, 3-6 tracks 1-4) or *Stereo tracks* (1-2, 3-4, 5-6, 7-8),
and each track can record from its own input (a mono channel or a pair). Brickio 0.7.2 also brings an
interface's clock source (the pop-up's CLOCK row, and "CLOCK … NOT LOCKED" when it has no signal), known good
buffer settings for the MCHStreamer ADAT, MixPre-6 II, bluebox and OP-Z, and a fixed newer USB audio driver
("open: Invalid argument" on high-speed interfaces, and a kernel Oops).

**Updates itself.** A few seconds after it starts, Conduit asks GitHub for the latest release and, when
it's newer, offers it: **A** downloads it, puts it in place and restarts; **B** asks again next time. Your
settings, recordings and logs are kept, and a failed update changes nothing. `CONDUIT_UPDATE=0` in
`launch.sh` turns the check off. Copies from before this release don't have the updater: install this one
by hand once.

**MustardOS only:** Conduit is now built only for MustardOS; the TrimUI OS and KNULLI packages are no longer
released.

Recordings are saved in `recordings/` inside the app folder. The log is written to `log.txt` in the same
folder. To check whether your firmware supports USB audio input, run `conduit_diag.sh` from the app folder.

**iPad over USB (brickio)**: plug the Brick's bottom USB-C port into an iPad, then set **IPAD USB** in the audio pop-up to RECORD (iPad apps such as AUM or GarageBand record the Brick's output) or SAMPLE (the iPad's audio comes in as the Brick's input). MIDI runs both ways in either setting. One audio direction at a time is the Brick's hardware limit. OFF gives the port back. Tested on the Brick Pro.

