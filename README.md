# Conduit

A four-track USB-audio looper / sampler for the **TrimUI Brick**, **Brick Hammer**
and **Brick Pro**. Record loops from a USB audio interface
into four tracks, keep them in time with each other or with **MIDI clock over
USB**, pan and mix them, bend them with pitch, a scrubbed loop window, filter,
crush and delay, overdub layers, map every control to MIDI, and save the mix
and each track as WAVs on the MicroSD card. Written in C on SDL2 only, and
built for **MustardOS (muOS)**, without Python or extra libraries.

**Latest release:** [v1.7.2](../../releases/tag/v1.7.2) · [all releases](../../releases)

**Manual:** [Conduit-manual.pdf](../../releases/latest/download/Conduit-manual.pdf), with every release: a quick
start, a one-page button chart, each screen and setting, how-tos and what to try when something is wrong.

## Features

- **Input and output:** through **brickio**, the TrimUI apps' shared USB audio (as in TrimFX). A USB
  interface is picked automatically for both and opened straight through ALSA, with no ~90 ms
  system mixer in the way: one interface both ways runs as **DUPLEX** (one clock, sample for
  sample), 24-bit stays 24-bit, and the audio threads run at real-time priority. Hot-plugging is
  followed: plug one in and the sound moves to it, unplug it and it comes back to the speakers.
  **IO → Input device** and **Output device** pick another (*Auto* is USB first; else the
  speakers, and no input), **IO → Buffer** sets the latency (*Auto* starts small and grows a step if the sound
  keeps dropping out), and **IO → Latency test** measures the real round trip with a cable from
  the output to the input. These choices are kept in `audio.txt`. 48 kHz stereo float internally.
  `audio_path=sdl` in `conduit.cfg` goes back to the old SDL path (see
  [Troubleshooting](#troubleshooting)).
  **IO → Channels** takes the input as stereo, summed to mono, or from one
  side only; **IO → Output** plays the mix in stereo or mono.
- **Routing** (brickio's routing page, the same in every TrimUI app): on an interface with more channels (an
  MCHStreamer's 8 / 8, a MixPre), each track can have its own output and its own input. Presets *MIX ONLY*
  (stereo, as before; the default), *MIX + TRACKS* (1-2 the mix, 3-6 tracks 1-4, mono) *STEREO TRACKS*
  (tracks 1-4 on 1-2, 3-4, 5-6, 7-8, no mix) and *TWO OUTS* (tracks 1 and 2 on 1-2, 3 and 4 on 3-4, no mix), or each track's IN and OUT on the page. See [Routing](#routing).
- **Scatter and SEQ:** cut a track's loop into slices on the beat (from a
  bar to a 64th, with triplets and dotted values) and play them in a pattern: a Euclidean rhythm (or
  chance) picks steps to shuffle, stutter, reverse, chop or turn into
  grains, per track or over the whole mix. The SEQ screen shows the steps like a
  step sequencer. It
  follows the bar, so it stays with MIDI clock and linked Bricks.
- **Live input through the effects:** send what you're playing to the Bloom
  reverb and the FX as you play, to hear them live, and choose whether takes
  record it dry or with the effects printed in.
- **Four tracks:** each up to 120 s, with its own length, volume, pan, mute,
  FX send, reverb send, EQ and filter, pitch, window, overdub, decay and 16 levels
  of undo and redo. Double a loop's length to overdub over the longer one, copy a
  track or swap two.
- **Sessions:** keep the four loops, the mix, the effects and the scenes and open them
  again later. An **autosave** keeps what you're playing as you go, so a flat battery
  costs you seconds, not the set.
- **Capture:** the input is always being kept. Played something good and weren't
  recording? START + A makes the last bars a loop.
- **Scenes:** four snapshots of the mix (volumes, mutes, EQ, scatter, effects), brought in
  on the bar.
- **Metronome, count-in and a set tempo**, tapped or dialled in, when the first loop
  shouldn't set the bar.
- **Sync:** the first loop sets the bar, or follow **MIDI clock** from a USB
  MIDI device (Start, Stop, Continue, tempo changes), or another Brick over a
  **USB link** (a hub, no MIDI interface needed). Leading, Conduit sends MIDI
  clock to your other gear and to linked Bricks. Synced takes are whole
  bars (or ½, ¼ bar), start on the next bar line (switchable) and stop on one.
  Any track can be **Free** instead: any length, its own time.
- **MIDI:** map every control (record, play, overdub, erase, undo, track
  select, every setting, the window and pitch bend) to a note, a CC or the
  pitch wheel: point at it and move the knob. Class-compliant USB MIDI devices
  work with nothing to install.
- **Loop window and analog sticks:** play a window of a track and scrub it
  along with the left stick; bend the pitch and flip the direction with the
  right one (or with MIDI knobs).
- **X/Y mix:** SELECT + → turns the sticks into a vector mixer for the four
  tracks, one in each corner of a pad: glide between them with the left
  stick, throw the mix with the right one.
- **Looper:** pitch ±24 semitones plus fine tune (tape-style varispeed, or
  **time-stretch**: the pitch changes and the loop stays in time),
  reverse, overdub (in time, unlimited layers), adjustable loop decay (while
  overdubbing or always, or wearing out like tape), and click-free seams, jumps, starts and stops.
- **Master FX:** drive → sample-rate reducer → bit crusher → resonant SVF
  (LP/HP/BP) → delay (free ms or synced to 1/16 … 1 bar, ping-pong, tone,
  low-cut, wow and saturation on the repeats), and a **glue compressor** on the mix. Each track's **FX send** decides how much of it goes through:
  all (the default), none (dry) or a blend.
- **Bloom reverb:** a separate send to the Alesis MidiVerb II's *Bloom*
  programs (45 and 49), emulated exactly, or adjustable (time, size,
  damping, diffusion), with pre-delay, width and tone on both.
- **Save to SD:** the mix (with FX) and every track as its own file, from
  bar 1 and as long as the tracks take to come round together, so they line
  up in a DAW. 16-bit PCM or 32-bit float WAV, fsync'd so a power-off right
  after saving won't corrupt them.
- **Resample:** prints the mix with its FX into a track so you can keep
  layering.
- **Files:** a browser to load any WAV (PCM or float, any sample rate) into a
  track, or delete recordings.

## Controls

The main screen is the four track lanes and nothing else. There are two screens: the **loop
screen** (the four waveforms) and the **SEQ screen** (each track's scatter steps, with the mix's
under them); **L1 / R1** switch between them. Every setting is in a **pop-up** over the lanes:
**tap SELECT** to bring it up (on the SEQ screen, the scatter settings; otherwise the pop-up you
used last), **L1 / R1** to go to the next one (TRACK · SEQ · EFFECTS · MIX · SYNC · IO ·
MIDI · FILES), and **B** or another SELECT tap to put it away. The sound carries on underneath.
A page with more than fits at a readable size goes on to a second screen: keep pressing ↓ (the
line along the bottom says what's there).
FILES saves the mix and every track, the selected track or the session, and opens, loads or deletes them.

Everything acts on the **selected track** (highlighted; ↑ / ↓ on either screen, or hold START and press ↑ / ↓ while a pop-up is up).

| Button | Action |
|---|---|
| A | Record / stop (synced: starts on the next bar, stops on a bar). FILES: save, open, or load into the track. MIDI: learn |
| B | Play / stop the track. **Hold for 1 s:** stop and erase it (nothing new is recorded). In a pop-up: close it (MIDI: cancel learning first) |
| X | Overdub on / off: play over the loop while it keeps going; what you play is added to it |
| Y | Reverse. FILES: delete (press twice). MIDI: unmap |
| START (tap) | Play / stop all tracks (synced tracks come back in time with the bar) |
| START + ↑ / ↓ | Track above / below (hold START, tap the d-pad; in a pop-up the d-pad on its own moves through the settings) |
| START + ← / → | Swap the track with the one above / below (takes, settings and undo steps) |
| START + A | [Capture](#capture): what you just played becomes a loop |
| START + X | Make the loop twice as long (it repeats; overdub over the longer one) |
| START + Y | Copy: once picks the track up; on another track it puts the copy there (again on the same one: put away) |
| START + B | Redo what SELECT + B undid |
| START + L1 / R1 | Previous / next [scene](#scenes) |
| START + R2 | Keep the mix as the next empty scene |
| START + L2 | Tap the tempo (four taps or more) |
| L2 / R2 | Held, in a pop-up: fine / coarse for ←→ |
| SELECT (tap) | Settings pop-up up / down |
| D-pad ↑↓ | Main screen: track above / below. In a pop-up: select setting, down a column, then on to the top of the next |
| D-pad ←→ | In a pop-up: change value (hold **L2** for fine, **R2** for coarse) |
| L1 / R1 | Main screen: loop screen ↔ SEQ screen. In a pop-up: the previous / next pop-up |
| SELECT + A | Save the selected track's window (raw), then name it (below) |
| SELECT + Y | Resample: print the mix (with FX) into the selected track; the tracks in it are muted |
| SELECT + B | Undo on the selected track: the last overdub, then the one before (up to 16), an erase, or a doubled, copied or captured take |
| SELECT + X | Erase the selected track (press twice) |
| SELECT + L2 | Mute / unmute the selected track |
| SELECT + START | Save the mix + every track, then name them and pick the folder ([Saving](#saving)) |
| SELECT + R2 | Play / stop all tracks |
| SELECT + ↑ | FX send on / off for the selected track (back on at the amount it had) |
| SELECT + ↓ | Reverb send on / off for the selected track (back on at the amount it had, 50% the first time) |
| SELECT + → | X/Y mix on / off: the sticks mix the four tracks (below) |
| SELECT + ← | Centre the X/Y mix |
| SELECT + L1 | Scatter on / off for the selected track (back to the mode it had; *Scatter* the first time) |
| SELECT + R1 | Scatter: the next variation (another pattern) |
| MENU | Quit (as it's let go) |
| Hold MENU | The audio pop-up, over any tab (see [USB audio notes](#usb-audio-notes)) |

On a device or USB gamepad with analog sticks:

| Stick | Action |
|---|---|
| Left ←→ | Scrub the loop window along the track (further = faster) |
| Left ↑ / ↓ (flick) | Double / halve the window |
| Right ↑↓ | Bend the pitch up to ±12 semitones; springs back when let go |
| Right ← / → (flick) | Reverse / forward |

With **X/Y mix** on (SELECT + →, `X/Y MIX` and a small pad in the top right),
the sticks mix the four tracks instead, one in each corner of a square:
**1** top left, **2** top right, **3** bottom left, **4** bottom right.

| Stick | Action |
|---|---|
| Left | Move the mix point (further = faster); it stays where you leave it |
| Right | Throw the mix from there (the full pad); springs back when let go |

In the middle every track plays at its own volume; towards a corner the
nearest track stays at its volume and the others fade (on an edge, the two
tracks on it stay up). A thin bar in each track's number box and *xy* in its
info show the gain. The mix sits on top of each track's volume, mute and pan,
and what you save or resample is the mix as you hear it (each track's file
too). SELECT + ← puts the point back in the middle; SELECT + → again gives
the sticks back to the window and bend, and every track its full volume. With
MIDI, map *X/Y mix: left - right* and *top - bottom* to two knobs (moving
either turns the X/Y mix on) and *X/Y mix on/off* to a pad.

### Tracks and sync

**TRACK → Length** is *Synced* (the default) or *Free*. With **SYNC → Sync
to: Internal**, the first synced loop you record is one bar, and every later
synced take is a whole number of bars (or ½ or ¼ of one): press A and it
starts on the next bar line (**SYNC → Rec waits**; Off starts at
once), press A again and it carries on to the end of the bar it's in. Pressed
just after a bar line (up to 1/16 bar late), it ends on the bar just gone.
Erase every synced track and the next one sets a new bar.

**Buttons wait** (SYNC → *BAR* → **Buttons**): *Now* (the default), the *Beat*, the *Bar*, *2 bars* or *4 bars*. What you
switch on the way then goes in on that line, together and to the frame, so you can line up several changes
and have them land at once: play and stop (a track or all of them), mute, reverse, the FX and reverb sends, scatter and
the master scatter, from the buttons or a MIDI pad. What is waiting blinks on its track (`>STOP`, `>PLAY`, the mute's M)
or is named there (`>fx off`); the same press again calls it off. With nothing running to wait for it happens at once.
Recording (*Rec waits*) and scenes (*Scenes change*) have their own settings; overdub, erase, the sticks and
settings turned by hand are always at once.

**A set tempo:** SYNC → *TEMPO CLICK* → **Bar** on *Set* takes the bar from **BPM** (START + L2
taps it in) and *Beats per bar* instead, so every loop, the first one too, is whole bars of it.
Switched on with loops there, it starts at their tempo. A MIDI clock being followed comes first.
**Click** is the metronome: *Rec* only around a take, *On* always; it is in the mix output only, never
in a take or a saved file. **Count-in** counts one or two bars before a synced take: from bar 1 when nothing
is playing, over the next bars when something is.

**Pitch by** (TRACK → *PITCH DECAY*): *Tape* (the default) changes pitch and speed together, and a
tempo change moves the pitch. *Stretch* keeps a synced loop on the bar at any pitch, and at its own
pitch at any tempo. It suits chords, bass and voices; drums stretched a long way soften. It is per track,
and leaves a track alone when its pitch and speed agree.

With **Sync to: MIDI clock**, the bar is **Beats per bar** beats of the
clock coming in over USB. Takes armed before the clock starts begin on bar 1
when Start arrives; Stop pauses the synced tracks, and Start plays them from
bar 1 again. Tempo changes are followed: the loops speed up and slow down
with the clock, like tape. If the loops sit a little early or late against
your other gear, trim **SYNC → Clock offset**. The tempo comes from a
straight line through the last four beats of ticks, so USB's timing jitter
averages out: the loops hold within about a quarter of a millisecond of the
clock.

The SYNC tab's **MIDI CLOCK IN** and **MIDI CLOCK OUT** columns set every part
of the MIDI clock, in and out, as on Jaffedrone:

- **Sync to** (the clock in): *Internal* ignores a clock that comes in; *MIDI*
  follows one; *Auto* follows a MIDI clock (or a leading Brick on the USB link)
  while one comes in, and otherwise the first loop sets the bar as with
  *Internal*.
- **Start in**: *Follow* starts, stops and places the loops with the clock's
  Start, Stop, Continue and song position; *Ignore* keeps the clock's tempo
  only, so you start and stop the loops yourself (from a leading Brick they
  still line up with its bar).
- **Ratio** (in): runs the loops at a ratio of the clock that comes in (1/4,
  1/3, 1/2, 2/3, x1, 3/2, x2, x3, x4: at 1/2 a drum machine at 120 runs them at
  60, half time). The USB link keeps the leader's own tempo whatever it says.
- **Clock out**: Off (the default) sends nothing, whatever the loops do. On,
  while Conduit leads (*Internal*, or *Auto* with nothing coming in), it sends
  MIDI clock to every MIDI port, 24 ticks a beat at the first loop's tempo (a
  bar of *Beats per bar* beats), timed to the sound as it comes out of your
  audio interface.
- **Start out**: On sends Start when the loops start on the bar (song position
  and Continue when later) and Stop when they stop; Off sends the clock alone,
  for gear you start by hand.
- **Ratio** (out): sends the clock at a ratio of the loops' tempo (x2: the gear
  runs double time); x1 is the tempo itself.

Start in, the ratios and Start out are greyed out while they do nothing (Sync to
Internal, Clock out Off). Bricks following on the USB link get the leader's
clock whatever Clock out says.

### Linking Bricks over USB

Several Bricks can play in time by cable, with no MIDI interface between them:
the **leader** has a USB hub in its **top** port, and each **follower** plugs its
**bottom** (charging) port into the same hub with a data cable. Use a powered
hub: each follower charges from it. Nothing to set up: Conduit offers its bottom
port as a "TrimUI clock link" when it starts, and a leader finds the Bricks on
its hub within a second and sends them its clock, Start and Stop, and where its
sound is 50 times a second, at its exact tempo. A follower set to *Auto* or *MIDI
clock* puts its loops there, within a few hundredths of a millisecond, at any
tempo. It's the same link as Columbia Street's, so either app can lead the
other, and a leader can still use USB audio and MIDI gear on the same hub.
**SYNC → Tempo** says what the transport follows (*a leading Brick (USB link)*)
or that it leads. `CONDUIT_LINK=0` in `launch.sh` leaves the bottom port alone;
`CONDUIT_MIDI_CLOCK=0` never sends clock.

### Tempo over Wi-Fi

Without cables: units on the same Wi-Fi network can share a tempo. It's the
sync that HI5 and Jaffedrone have, so Conduit can follow them or lead them.
**SYNC → BAR → Wi-Fi** is Off unless you turn it on:

- *Follow* puts the loops at the leader's tempo and on its bar, and stops and
  starts them with it (**Start in**: *Ignore* leaves that to you).
- *Lead* gives the others Conduit's tempo and bar.
- *Auto* follows a leader there is. Once Conduit has a loop or a set tempo it
  can lead too; with several units on *Auto* one of them is picked, so set the
  one that should lead to *Lead*.

It works whatever **Sync to** says, and a MIDI clock or a Brick on the USB link
that Conduit follows is passed on over Wi-Fi. The top line and **SYNC → Tempo**
say who is followed. While it's on, Wi-Fi stays on (otherwise Conduit turns it
off for steadier sound), so turn it off again when you play alone. Wi-Fi is
less exact than the USB link; for tight timing use the cable.

A synced track pitched away from 0 plays free (it's faster or slower); set
it back to 0 and it rejoins the beat. A *Free* track is any length and runs
in its own time.

**TRACK → Volume** goes to 150%. Turned up, a track stays clean until it
would distort; then it's rounded off with a warm soft clip (a little
asymmetric, like tape) instead of clipping hard. Quiet parts just get
louder.

**TRACK → FX send** sets how much of the track goes through the master FX
(EFFECTS tab): *100%* (the default) is all of it, *Off* keeps it dry, past the
FX, and anything between is a blend of the two. SELECT + ↑ switches it off
and back on at the amount it had; on the MIDI tab, *FX send on/off* (or
*Track N FX send on/off*) does the same from a pad, and *Track N FX send*
sets the amount from a knob. The saved mix follows the sends; the saved
tracks are dry.

**TRACK → Window start / end** pick the part of the track that loops. Moving
the window while it plays jumps with a short crossfade, so scrubbing doesn't
click; on a synced track the window keeps its place in the bar.

### Moves

A move changes a setting by itself while you play. Each track has two (**TRACK**, second screen) and the effects have
one (**EFFECTS**, second screen). They are off until *Moves* names something:

- **A track's:** volume, pan, pitch (up to a semitone either way), the loop window, the filter, its resonance, the EQ,
  the two sends, scatter's amount and its gate.
- **The effects':** cutoff, resonance, downsample, the delay's time, feedback and mix, the reverb's level, the master
  scatter's amount.

*Shape* is a sine, triangle, rise, fall or square, or Random (jumps), Drift (wanders), Pattern (eight random steps that
repeat) or Follow the input (how loud you play). *Rate* is 16 bars to 1/16 of a bar, on the bar, or 0.02 to 8 Hz.
*Depth* is how far, below 0% the other way up. A light round the Depth knob shows where the move is.

- The setting stays where you put it: the move goes on around it. Volume only goes down from there.
- **Window** goes on to its next place each time the loop comes round, so it never cuts a pass short. On a synced track
  it keeps its place in the bar. It needs a window shorter than the take.
- **Pitch** on a synced track that plays as tape pulls it a little ahead of the bar and behind it, as a worn tape does,
  and always draws it back. With Time-stretch only the pitch moves.
- To duck a loop under what you play: Volume, Follow the input, Depth below 0%.

Moves are in saved mixes, tracks and resampling (which run until the moves come round, if there is room), but nothing is
played into those, so Follow the input rests. They're kept with sessions and scenes, and have MIDI targets.

### Effects

The screen is laid out like a row of raw-aluminium pedals: the four track
lanes fill a plate of their own, and each settings pop-up is a plate that comes
up over them, its pages' tabs along the top and its settings in titled columns with their names in black (two short settings
often share a row). A setting is a black knob in one of three sizes, as on the pedals (big for a column's main
setting, small for trims like *Fine* and *Rotate*; its value on tape over it, its name under it), a
selector knob for a list of choices (Filter, Channels, Slice), or a mini toggle
for on / off and two- or three-way choices (1 / 0, Sync / Free). The light shows
what's going on: each track's lamp, in a ring of LEDs going round with its loop,
is green while it plays, red while it records and yellow while it overdubs (dull
when it's stopped), a playing track's waveform is lit and a stopped one's grey,
and a lamp marks the tab you're on and each switch that's on. Orange frames what
is selected. Knobs and toggles move when MIDI changes their settings. ↑↓ walk down a column and on
into the next, ←→ change the selected one. A setting that does nothing as
things are set (Amount when the steps are Euclidean, the delay's Time when
it's synced) is greyed out. Names and values are short in the cells (*Fdbk*,
*1/8T*, *L60*); the footer shows the selected setting in full. The IN / OUT
meters are the LED ladders at the top right. MIDI and FILES are
lists that scroll.

The **EFFECTS** tab holds everything after the tracks, on two screens:

- **Drive · crush · filter** and **Delay** are the master FX chain that each
  track's **FX send** feeds. The delay has *Mix*, *Sync* (free ms, or 1/16 …
  1 bar), *Time*, *Feedback* and *Ping-pong*, and how its repeats sound:
  *Tone* (from dark at 1 kHz to bright at 16 kHz), *Low-cut* (thinner
  repeats, up to 2 kHz), *Wow* and *Wow rate* (tape wobble, up to ±4 ms) and
  *Saturation* (repeats that get grittier as they go round).
- **Reverb** is fed by each track's **Reverb send**, a send of its own (see
  below).

**EQ and filter:** each track has its own (TRACK, second screen): *Low* (150 Hz), *Mid* (1 kHz) and *High*
(5 kHz), ±18 dB, and one *Filter* knob: left closes a low-pass, right opens a high-pass, the middle
is off. They come before the sends and are in every saved mix and track.

**Glue** (MIX page): one knob for a stereo bus compressor on all the loops together: gentle and slow at
the start, up to 4:1 at the top, with part of the level given back. *Attack* and *Release* are under it.
The live input isn't squeezed. The master's soft clipper after it still catches the peaks.

### Scenes

The **MIX** page's four slots each hold the mix: every track's volume, pan, mute, sends, EQ, filter and scatter,
the effects, the reverb, the glue and the master scatter. On a slot, **X** keeps the mix there, **A** brings it in
and **Y** empties it. From the lanes, START + R2 keeps the mix in the next empty slot and START + L1 / R1 go through
them. *Scenes*: on the next *Bar*, or *Now*. *Glide*: over 1/2 to 16 bars instead of all at once. Levels, tone and
sends slide over, switches change half way, and a track that is muted in only one of the two fades. A control you change
on the way stays where you put it. The loops, pitch, windows and the master volume aren't touched.
Scenes are saved with the session; each has a MIDI target.

### Capture

Conduit always keeps the last 40 seconds or so of what a take would have recorded. **START + A** turns the last
**Capture bars** (MIX page: 1, 2, 4 or 8) into a loop, up to the bar line nearest your press, in time with
what you were hearing. When there is no bar yet, it takes the last thing you played, from where it starts to where it
stops, as a loop that isn't synced. It goes into the selected track when that's empty, otherwise the first
empty one; with none empty it replaces the selected one. SELECT + B takes it back. With each track on its own input
([Routing](#routing)) it is always the selected track, and the last 20 seconds.

### Scatter and the SEQ tab

Scatter cuts a track's loop window into slices and plays them in a pattern,
like a DJ's scatter effect, or granular playback with long grains. Its
settings are in the **SEQ** pop-up (tap SELECT on the SEQ screen), for the selected track (↑ / ↓ on
the screen, START + ↑ / ↓ in the pop-up picks another). On the **SEQ screen** (L1 / R1 from the loop
screen) each track's lane shows the steps of the bar it's playing, as on a step sequencer:

- Each step shows the audio it plays: the track's own under the steps the
  pattern leaves (lined up with the loop), or the slice it puts there,
  repeated, reversed or cut short by the gate as you'll hear it.
- The steps the pattern picks are lit (yellow), the others plain, and a
  silent step is black. The white bars mark the step playing now, the white
  line where the playhead is in it, and the ticks on top mark the beats.
- A lit step's tag (top left) shows what it does: a number is the slice it plays instead,
  `x4` repeats it 4 times, `<` plays it backwards, `~` is a grain.
- The top line shows the mode, how steps are picked, the slice size and the
  variation.

The slices are steps of the bar. **Slice size** is a note value: 1 bar, 1/2,
1/4 (a beat), 1/8, 1/16, 1/32 or 1/64, the triplets (1/4, 1/8 and 1/16
triplet) and the dotted values (1/8 and 1/16 dotted). A 1-bar loop in 4/4 has
16 slices at 1/16 and 12 at 1/8 triplets. Dotted slices don't fit a bar
evenly (5⅓ dotted 8ths a bar), so they run across the bar lines and come
back round with it every 3 bars. They follow the track's
playhead, which follows the bar, so with **Sync to: MIDI clock** or a
leading Brick the slices land on its beat at any tempo. A *Free* track's
window counts as one bar.

**Steps picked** chooses which steps the pattern changes:

- **Euclidean** (the default): **Hits** steps out of every **Steps**, spread
  as evenly as they go, starting on the first and turned later by
  **Rotate**. *Steps* at 0 is a bar's worth (16 at 1/16 in 4/4); set it to
  another number for a polyrhythm against the bar (5 of 13 runs on across
  bar lines). 4 of 16 is four on the floor, 3 of 8 the tresillo, 5 of 16 a
  bossa nova.
- **Random:** each step is picked with the chance **Amount**.

**Scatter** is what happens to the picked steps:

- **Shuffle:** they play another slice of the loop.
- **Stutter:** they repeat the start of their slice 2, 3, 4, 6 or 8 times
  (now and then the slice before).
- **Reverse:** they play backwards.
- **Chop:** only they sound; the other steps are silent.
- **Scatter (all of them):** any of the above, or silence.
- **Grain:** they play from anywhere in the loop (not only slice starts),
  some repeated 2 or 4 times, some backwards.

Then:

- **Gate:** how much of each slice (or repeat) sounds; lower is choppier.
- **Attack:** how a slice comes in where Scatter cuts to it (another slice,
  a repeat, backwards, a grain, after the gate). The slice that was playing
  fades out from exactly where it was. At the default of 3 ms that only
  takes the click off the cut. Up to 20 ms the cuts are softer. Longer than
  that, each cut swells in (up to 100 ms), with the old slice gone within
  10 ms.
- **Pattern length:** the random choices (which slice, how many repeats,
  and the steps themselves with *Random*) repeat after 1, 2, 4 or 8 bars.
- **Evolve:** off, the pattern repeats exactly. Turned up, that share of
  its steps get new random choices each time the pattern comes round, so
  it keeps changing slowly (at 100% it is new every time). The Euclidean
  hits stay put; what's done on them changes.
- **Variation:** other random choices with the same settings (SELECT + R1
  steps to the next). The same variation is always the same pattern.

Every cut fades on a smooth curve: the slice before plays on, the way it
was going, as it fades out under the new one (over Attack). The gate opens
over Attack and closes in 2 ms, so nothing clicks. Overdubs
still go into the loop in order, and Scatter only changes what's heard. On the
other tabs the lane shows the slices as ticks along its bottom and where
Scatter reads as a yellow line. The saved mix and Resample include the
pattern: the mix lasts whole patterns, and a resampled track has Scatter
switched off because the pattern is already in it. Scatter's mode and
Variation start Off and 0 each time; the rest is remembered per track. MIDI
can map every setting, as well as *Scatter on/off* and *Scatter: next
variation*.

### Master scatter

Scatter can also work on the **whole mix**, like a DJ mixer's: all four
tracks with their FX and reverb, but not the live input. Its settings are the
**MIX PATTERN** and **MIX SHAPE** columns on the SEQ tab. They are the same as a
track's, and it can run on top of the tracks' own scatter. On the SEQ screen
a **MIX** strip under the four lanes shows its steps in the bar. With one of the master settings selected, SELECT + L1
switches it on and off and SELECT + R1 steps to the next variation. MIDI has
*Master scatter on/off* and *Master scatter: next variation*.

The mix isn't a loop, so master scatter keeps the last 21 seconds of it and
plays from there:

- Steps it doesn't pick play the mix as it is.
- A repeat (stutter) replays the start of its own step.
- The other changes (another slice, backwards, a grain) play from the bar
  before.

It needs a bar to follow: a synced loop, MIDI clock or a leading Brick. Until
the transport runs it passes the mix through ("WAITS").

**Mosaics.** Two settings let the passes build on each other:

- **Master feedback:** what it cuts up is the mix blended with its own output
  from a bar before. Each pass slices the slices of the last one, so the
  pattern builds up into a mosaic of the loops. Higher values keep more of
  the mosaic and take in less of the fresh mix. With nothing picked it's a
  one-bar echo that fades.
- **Master freeze:** takes in no more of the mix and keeps working on what
  it has. With nothing picked, the last bar repeats exactly. With steps
  picked, and with Evolve, each pass cuts the frozen mosaic up again. Gated
  and silent steps wear it away.

Evolve on the master and the tracks keeps the choices moving pass to pass.
MIDI has *Master scatter: freeze on/off*.

The saved mix includes master scatter. **Resample** (SELECT + Y) with
Feedback, Freeze or Evolve on takes the mosaic **as you heard it**: the last
whole pattern (up to 8 bars) up to the bar line. It goes into the selected
track as a synced loop; the other tracks are muted and the FX and master
scatter are switched off, so you can keep going: scatter the mosaic again,
feed it back, resample again. Without those three settings, Resample renders
the mix afresh as before, and switches master scatter off afterwards.

### The live input through the effects

The input can go through the effects as you play, not only the loops. On
the **IO** tab:

- **Live reverb send:** how much of the input goes to the Bloom reverb.
- **Live FX send:** how much goes through the drive, crush, filter and delay.
  As with a track's FX send, that much is taken off the dry input (at 100%
  you hear it only through the FX).
- **Record live input:**
  - *Dry (FX heard only)*, the default: you hear the input's reverb and FX,
    but takes and overdubs record it dry. Turn up the track's own sends to
    hear the effects on the loop.
  - *With the live FX*: the input goes through its own copy of the FX and
    the reverb (the same settings), and that is recorded: the reverb's swell
    and tail are part of the loop. Leave the track's reverb send at 0% then,
    or the loop gets the reverb twice.

The input's effects are heard whatever **Input monitor** is set to: that sets
only the dry input, so with an interface that monitors itself you can leave
it at 0% and hear the dry signal from the interface and the reverb from
Conduit. The saved mix and Resample hold only the loops, not the live input.

### Reverb

**TRACK → Reverb send** sends the track to the Bloom reverb, on its own:
it's a second send, separate from the FX send, so a track can go through
the FX, the reverb, both or neither. It's 0% (off) by default; SELECT + ↓
switches it on and off.

**EFFECTS → Reverb** picks one of four:

- **Bloom 1, exact** (the default): the Alesis MidiVerb II's program 45,
  "Bloom 1 8 Sec", emulated exactly: the unit's own program, in its 16-bit
  integer arithmetic, its 16 K words of delay memory and its 23.4 kHz rate,
  13-bit mono in and stereo out. Instead of starting dense, the sound swells
  over about half a second through a long chain of diffusers, then rings
  out.
- **Bloom 2, exact:** program 49, "Bloom 2 7 Sec": the same with an 85 ms
  pre-delay.
- **Bloom 1 / Bloom 2, adjustable:** the same design in floating point at
  24 kHz, whose insides can be changed (below).

Then:

- **Level:** how loud the reverb comes back into the mix.
- **Time:** 1 to 30 s (adjustable types; the exact ones decay as the unit
  does).
- **Pre-delay:** up to 500 ms before the reverb starts (on top of Bloom 2's
  own 85 ms).
- **Size:** 50 to 150% of the unit's room; a bigger one swells more slowly
  (adjustable types).
- **Damping:** how quickly the tail darkens (adjustable types; 50% is the
  unit's).
- **Diffusion:** lower is grainier and more echoey, higher smoother
  (adjustable types; 50% is the unit's).
- **Width:** 0 (mono) to 150% (wider than the unit).
- **Low-cut / High-cut:** the tone of what goes into the reverb.

The saved mix includes it; the saved tracks are dry. The exact types match
the emulation sample for sample; what neither models is the unit's analog
side, so Conduit stands in a 10 kHz low-pass on the way in and out, and
converts between its 48 kHz and the unit's 23,437.5 Hz.

The MidiVerb II programs come from thement's
[midiverb_emulator](https://github.com/thement/midiverb_emulator) (GPL-3),
which decompiled them from the unit's DSP microcode; `src/midiverb2.c` is a
port of programs 45 and 49 from it.

### MIDI

Plug in a class-compliant USB MIDI controller (through a hub along with the
audio interface if needed; **SYNC → MIDI in** shows what's connected). On the
**MIDI** tab, select what you want to control, press **A** and move a knob,
press a pad or a key, or move the pitch wheel. That control now does it
(one control does one thing; **Y** unmaps). Notes and CCs at 64 or more
trigger actions; CCs and the pitch wheel set settings across their range;
a pad steps through a switch's values. Targets come in two kinds: the
*selected track's* (Record, Overdub, Track: Pan, ...) and fixed ones
(*Track 3 record*, *Track 2 volume*, ...). The map is saved in `conduit.cfg`.

### Overdub

While overdubbing, what you play is added to the loop where you heard it:
Conduit allows for the time the sound takes to get out to your ears and back
in from the interface, so layers stay in time pass after pass. You hear the
new layer through Conduit once the loop comes back round. To hear your input
as you play, use your interface's own (direct) monitoring, or turn up
**IO → Input monitor** if it has none; with both you'd hear yourself twice.
To hear the reverb or the FX on what you play, see
[The live input through the effects](#the-live-input-through-the-effects).

**TRACK → Loop decay** makes the loop a little quieter on every pass, like
tape wearing out: older layers slowly fade, and stacking overdubs can't
build up until it distorts (the same part played over and over levels off
instead of growing). It's 2% a pass by default (−0.18 dB); set it from Off
to 50% in 0.5% steps (hold L2 for 0.05%, R2 for 5%). At Off, layers just
add up; once they pile up near full scale they're rounded off smoothly, like
tape, rather than clipping harshly. **TRACK → Decay**
chooses when: *While overdubbing* (the loop only wears while you're adding
to it) or *Always* (it fades even while it just plays; the loop as it was
when it started fading is kept as an undo step).

**A loop that wears out.** The third choice, *Always (loop wears like tape)*
(**Wear** on the page), makes the loop crumble as it plays instead of only
getting quieter. Each pass takes a little off the highs, and now and then a
flake of the tape comes off for good: a short dip in the level that is there
on every pass after. The level sinks too, slowly (a tenth of Loop decay). A
long, slow loop at 2 to 5% goes dark and full of holes over many minutes; at
20% and more it falls apart while you listen. It keeps its time and pitch
throughout. The loop as it was is kept as an undo step (SELECT + B brings it
back), and what you overdub starts out fresh and wears from there. Layers
pile up more here than with the other two choices, as so little level goes.

If layers still land a little early or late with your interface, trim them
with **IO → Dub align** (+ moves them earlier, − later).

There's no limit on layers. SELECT + B undoes them one at a time, newest
first, up to 16 steps back per track (fewer for very long takes: undo keeps
at most 64 MB of copies per track). An erase can be undone too, until you
record a new take on that track; the loop comes back stopped, and B plays it.

The loop's seam is crossfaded (10 ms), and playback fades in and out when
it starts and stops, so neither clicks. The USB input is kept in step with
the Brick's output even though their clocks differ slightly, and Conduit
measures the rate the interface really delivers, so a 48 kHz interface that
the driver reports as 44.1 kHz (or the other way round) still records at its
true pitch. The IO page's Diagnostics line shows that measured input rate
(`in 48.0 kHz` when all is well), counts any input dropouts (`xrun`) and
shows the last MIDI message received.

### Sessions

**FILES → Save the session** keeps the four loops exactly as they are, with their settings, the bar, the effects and the
scenes, under a name you choose; the same name again saves over it, writing only the loops that changed since it was
saved or opened. Choosing a session with **A** (twice, when there are
loops that would go) opens it, stopped: START plays. **Y** twice deletes it. Undo steps, devices and the
input's settings aren't part of it.

The **autosave** (MIX page) writes the same thing by itself every 20 seconds or so when something has changed and
nothing is being recorded or overdubbed, and as Conduit closes. Only loops that changed are written again. The next
start keeps it as **LAST**, until the start after that; set to *Reopen*, Conduit opens it at once (left alone, it stays
*LAST*: nothing is written until something changes). A session is always
written whole before it replaces the old one.

Sessions are folders in `recordings/_sessions/`: a text file and a 32-bit float WAV for each loop. A full
two-minute loop is 46 MB. The loops you have stay until the new ones are all read, so opening needs memory for
both: if there isn't enough, Conduit says so and leaves yours as they are.

### Saving

**SELECT + START** saves `conduit_<date>_<time>_mix.wav` (the mix through the FX and
Master volume) and `..._t1.wav` … `_t4.wav` (each track with its volume and
pan, no FX, muted ones too). They all start at bar 1 and run as long as the
synced tracks take to come round together (1 and 3 bars: 3 bars), up to
120 s, so you can drop them into a DAW and they line up. Load one back into a
track from FILES and it fits the bar exactly. **SELECT + A** saves just the
selected track's window, raw.

**Naming a save:** after SELECT + START or SELECT + A, a pop-up offers a name
for what was just saved (*TAKE-* and the time to start with) and the folder in
`recordings/` it goes in:

- **NAME:** A opens a keyboard (d-pad over the keys, A types, B / Y one back,
  X a `-`, L1 / R1 move the cursor, START or OK done). A-Z, 0-9 and `-`, up to
  24 characters.
- **FOLDER:** left / right: *RECORDINGS* (the folder itself), the folders in it,
  then *+ NEW* (A names it: *SAMPLES1* to start with).
- **SAVE** (or START from any row) renames the files to `<NAME>_mix.wav`,
  `<NAME>_t1.wav` … in that folder (`<NAME>-2` when the name is taken).
  **CANCEL**, B or MENU keeps them as saved.

The loops play on while it's up. FILES lists the folders' files too
(`SAMPLES1/KICKS_t1.wav`). A save mapped to MIDI doesn't ask.

If A and B feel swapped on your firmware, set `swap_ab=1` in `conduit.cfg`.
Without an SDL controller mapping, Conduit falls back to raw joystick
buttons, numbered as MustardOS's Brick or Brick Pro controller. Set them with
`joy_a=`, `joy_b=`, and so on. **IO → Diagnostics**
shows the last raw button number pressed.

## Install

Conduit is built only for MustardOS. Each release has one package, `Conduit-mustardos.muxapp`, for
the Brick, Brick Hammer and Brick Pro. Download it from the latest [release](../../releases), from the artifacts of the latest
run on the Actions tab, or build it (see below).

Copy `Conduit-mustardos.muxapp` into the `ARCHIVE` folder at the root of the
first SD card, install it from **Applications → Archive Manager**, then launch **Conduit**
from Applications. By hand instead: unzip it and copy its `Conduit/` folder into
`MUOS/application/`.

With the card mounted on a computer you can also run `make install SD=/path/to/card`
(it copies the app into `MUOS/application/Conduit`).

Recordings go to `recordings/` inside the app folder (on the MicroSD card).
To change this, set `CONDUIT_REC_DIR` in the launcher.

### NextUI (testing)

For comparing the two firmwares, there is also a NextUI test package, `Conduit-nextui.zip`, in the
artifacts of each run on the Actions tab (or `make package-nextui`). Unzip it at the root of a NextUI
card: it makes `Tools/tg5040/Conduit.pak`, and Conduit shows under **Tools**. It is the same app, with
the same settings and log; the audio mode turns Wi-Fi off through the stock `/etc/wifi/wifi_init.sh`, as
NextUI does. Not yet tried on a Brick under NextUI: if the buttons don't answer, `log.txt`'s PAD lines and
`joy_<action>=` lines in `conduit.cfg` set them.

### Updates

Conduit updates itself, as Columbia Street, HI5, RadioScan and Jaffedrone do. A few seconds after it
starts (once Wi-Fi is up) it asks GitHub for this repo's latest release, and tries again every minute,
five times in all, if it can't reach it. When the release is newer, a prompt covers the screen: **A**
downloads `Conduit-mustardos.muxapp`, puts the new files in place and restarts Conduit; **B** (or MENU)
closes it, and it is offered again next time. The sound keeps going under the prompt. Your settings
(`conduit.cfg`, `audio.txt`), your recordings and the logs are never touched; files that haven't changed aren't
written; and every new file is written and checked beside the old one before any is replaced, so a
failed or broken download changes nothing. `log.txt` says what was found (`update: the latest release
is v…`). `CONDUIT_UPDATE=0` in `launch.sh` turns the check off (an update replaces `launch.sh`, so set
it again after). A copy from before the updater has none: install the first release with it by hand
once.

### MustardOS's idle

Two minutes without a press, MustardOS dims the screen, drops the processor to its slowest and, with
**Idle Mute** on (its default), mutes the sound; later it can put the device to sleep. Music goes on with
the hands off, so the sound would stop a while after the last press and come back with the next. While
Conduit is open, `mux_launch.sh` asks MustardOS not to: it sets MustardOS's `idle_inhibit` (again every
2 s, as MustardOS's idle watcher clears it when the buttons go quiet) and its `caffeine` flag, and gives both
back when Conduit closes. An empty file named `no_keep_awake` in the app folder leaves MustardOS's idle as
it is.

## Troubleshooting

Conduit keeps a log of each run in its app folder
(`MUOS/application/Conduit` on the SD card). Read it on a computer, or send
it along with a bug report.

| File | What's in it |
|---|---|
| `log.txt` | This run (or the last one): what happened, second by second. |
| `log.1.txt`, `log.2.txt` | The two runs before it, so the log of a run that crashed is still there after you start Conduit again. |
| `sysinfo.txt` | A report of the system at start (firmware, board, processor, memory, sound cards, USB, input devices), then a sample every 10 s while Conduit runs: load, clock, temperature, the busiest processes. |
| `conduit_diag.txt` | USB audio and MIDI diagnostics, written when you run `conduit_diag.sh` (see [USB audio notes](#usb-audio-notes)). |

Each line in `log.txt` starts with the seconds since Conduit started and a tag:

| Tag | When | What |
|---|---|---|
| `SYS` | at start | The firmware, board, build, processor, memory, kernel, SDL and its drivers. |
| `AUDIO` | as it happens | The audio path (brickio or SDL). A sound device opened, closed, came or went, and what brickio decided: DIRECT or the shared path, DUPLEX and how much it really holds (`DUPLEX holds N frames out and M in`: the round trip, the interface aside), the buffer growing, a device reopened. The output stopping (silence) and coming back. Multichannel on or off, and its layout. |
| `LATENCY` | after IO → Latency test | The round trip measured through a cable from the output to the input, the interface included. |
| `STAT` | every 10 s | Audio load (how much of each buffer's time the sound took to make), dropouts, late callbacks, clicks, the screen's frame rate, the processor's clock and temperature. |
| `PROC` | every 10 s | Processor time for the app and its busiest threads, memory, page faults. |
| `ENGINE` | every 10 s | Input level, output level, the input FIFO (underruns mean the interface delivered unevenly), the input's real clock, tempo and sync, MIDI devices, the USB link, Wi-Fi sync, each track's state. |
| `INPUT` | every 10 s | Button presses, how long a press took to show on the screen (average and worst), the longest hold, time since the last press, MIDI messages in. |
| `HW` | every minute | Battery (charge, charging, volts, current), every temperature sensor, free space for recordings. Also when the charger is plugged in or out. |
| `USB`, `SOUND`, `PAD` | as it happens | A USB device, sound card or input device plugged in (`+`) or out (`-`), and what was there at start. |
| `TRACK` | as it happens | A track armed, recording, recorded (its length and loudness), playing, stopped, overdubbing. |
| `SET` | as it happens | A setting changed, from what to what, once it has stayed put for a second (from the buttons, the sticks or MIDI). |
| `PAGE` | as it happens | The screen (loop or SEQ), the pop-up that's up, and the track. |
| `NOTE`, `ERROR` | as it happens | What the app showed you at the top of the screen. |
| `MSG` | as it happens | What the MIDI reader, the USB link and the updater report. |
| `HINT` | when something is wrong | What to try: a bigger buffer, a powered hub, the interface's sample rate, a silent take, low battery, a full card, a stuck button. |
| `STALL` | when it happens | The screen didn't update for 2 s, and what the app was doing then. |
| `SLEEP` | after it happens | The device was asleep, and for how long. |
| `JUMP` | when it happens | A click made inside Conduit (one you hear without a `JUMP` comes from the sound system after it). |
| `KEY` | at `CONDUIT_LOG=2` | Every press and release. |
| `SIGNAL`, `CRASH` | when it happens | The system asked Conduit to close, or Conduit crashed: the signal, the faulting address, what it was doing, and a backtrace. |
| `END` | at quit | How it closed, and the session's worst figures. |

After the app closes, `launch.sh` adds a line with its exit status. A
status over 128 means it was killed by a signal (139 is a crash).

Settings for troubleshooting go in `launch.sh` (an update replaces that
file, so set them again afterwards):

- `CONDUIT_LOG=2`: a status line every second, and every button press.
  `CONDUIT_LOG=0` turns the log off; crashes are still logged.
- `CONDUIT_BUFFER=1024`: frames per sound buffer (**IO → Buffer** sets it too, and keeps it in
  `audio.txt` for each interface). Bigger rides out dropouts; the `HINT` lines say when to try it.
- `audio_path=sdl` in `conduit.cfg` (with the app closed), or `CONDUIT_AUDIO_PATH=sdl` in
  `launch.sh`: the sound goes through SDL's own devices, as before brickio (512 frames, through the
  system mixer, `in_device` and `out_device` in `conduit.cfg`). For comparing, or if an interface
  misbehaves with brickio; `audio_path=brickio` goes back.
- `CONDUIT_SYSINFO=0`: no `sysinfo.txt`.

`log.txt` stops adding routine lines at 24 MB and stops entirely at 32 MB.

**Reading a crash:** the `CRASH` lines give offsets into the binary
(`binary + 0x...`). Each build (CI's *Conduit-mustardos* artifact, or
`make`) has an unstripped `conduit.debug` next to it. Run this against the
`conduit.debug` from the same version:

```bash
addr2line -f -C -e build/trimui/conduit.debug 0x1154c
```

`./conduit --crash-test` crashes on purpose, to check that crashes get
logged.

## USB audio notes

**The audio pop-up (hold MENU, on any tab):** the sound settings, the same in every TrimUI app on brickio, over
the page; the loops play on and START still starts and stops. Up / down choose a row, left / right (or Y / X)
change it, A runs it, B or MENU closes it. OUTPUT and INPUT (AUTO, a USB interface first, or one by name),
OUT CH / IN CH (the pair of a multichannel interface), BUFFER (AUTO or 32-2048 frames; **A keeps the buffer
running now**, AUTO's after it grew, as that interface's own, so the next start begins with one that works),
then, under CONDUIT, **ROUTING**: left / right step its presets, A opens the routing
page (see [Routing](#routing)),
left / right stepping OFF, MIX + TRACKS and STEREO TRACKS (the track inputs stay on the IO tab); below them one line
that says how it runs (OK or CHECK, the delay, the rate, the dropouts). Its **MORE** row (A opens it, B goes back) has
what is set once: LATENCY (the round trip, with a cable from the output to the input), AUDIO MODE (full speed,
interrupts off the audio cores: OFF at once, ON from the next start), DRIVER (brickio's newer USB audio driver or the
kernel's own, from the next start), Wi-Fi, and the status in full. Every choice is kept in `audio.txt` for the next time (ROUTING in `routing.txt`);
`CONDUIT_TUNE`, `CONDUIT_DRIVER` and `CONDUIT_BUFFER` in `launch.sh` still win. The IO tab keeps its own
device rows.

USB input needs two things from the firmware: the USB-C port must be in
**host** mode, and the kernel must include **snd-usb-audio**. Not every
firmware build has both.

Plug in your interface and run `conduit_diag.sh` from the app folder (over
SSH or a terminal). It writes `conduit_diag.txt`, which shows whether the
driver exists and whether the device enumerated. It only reads; it changes
nothing.

Mono and stereo, on the **IO** tab:

- **Channels** (under INPUT): *Stereo* takes the input as it comes; a mono
  interface arrives on both sides, so it is already in
  the middle. *Mono* sums the two sides into the middle. *Left* or *Right*
  takes one side onto both: a guitar in input 1 of a stereo interface
  records centred instead of on the left with silence on the right. It
  applies to what's monitored, recorded and sent to the live effects.
- **Output** (under OUTPUT): *Mono* sums the mix, the monitored input and
  the effects into the middle of both sides, for one speaker or a mono PA.
  Saved WAVs stay stereo.

Both are kept between runs and can be mapped to MIDI.

- Class-compliant interfaces work best: most small USB mics, Zoom and Tascam
  recorders in interface mode, and Behringer UCA/UMC.
- A bus-powered interface may need a powered hub or a USB-C hub with power
  delivery.
- USB MIDI comes with the same driver (it appears as `/dev/snd/midiC*D*`);
  `conduit_diag.sh` lists the MIDI devices too.

<!-- brickio popup-rows: this text is brickio's (docs/popup-rows.md), the same in every app; change it there -->
**OUTPUT 2 to 4, INPUT 2 to 4, CLOCK, USB MIDI, IPAD USB and BRICK AUDIO** are rows of the audio pop-up that show only when
they apply, all but CLOCK on the page its **MORE** row opens (A; B goes back):

- **OUTPUT 2**, **OUTPUT 3** and **OUTPUT 4**, in the apps with a ROUTING page: up to three more USB interfaces joined to
  the first as one device, like an aggregate device on a Mac. Put them all on a powered USB hub in the top port and
  choose the second here; the row for the next one then shows. The first is outputs 1-2 (or as many as it has), and each
  of the others the ones after: its row says which, such as **OUT 3-4**. Four stereo ones are outputs 1 to 8. ROUTING
  then sends each part to any of them.
  - They are kept in time with each other, which makes the sound a little later (LATENCY on the same page counts it).
  - With one unplugged its parts go into the main mix until it's plugged in again. The others keep their outputs.
  - Several of the same interface work. If two or more are pulled out and put back they may change places: choose them
    again.
  - If the hub has no room for them all, the last ones play in 16 bits, and one that still doesn't fit says **not
    playing**.
  - Not yet tried on a Brick.

- **INPUT 2**, **INPUT 3** and **INPUT 4**, in the apps with a ROUTING page that take an input: the same for inputs. The
  first interface is inputs 1-2 (or as many as it has), and each of the others the ones after, such as **IN 3-4**.
  IN CH and the app's own input settings then have them all.
  - Set the interfaces to the same sample rate. One that can't run at the app's is converted.
  - One unplugged is silent until it's plugged in again. The others keep their inputs.
  - Inputs and outputs are chosen apart, so one interface can be both. Both ways on several at once may be more than one
    hub can carry.
  - Not yet tried on a Brick.

- **CLOCK**, for an interface with more than one clock source, such as the MCHStreamer: INTERNAL (its own) or ADAT
  (the clock on its ADAT input). **CLOCK ... NOT LOCKED** comes up when the chosen one has no signal: with ADAT, the
  device at the other end of the optical cable must be on and sending.
- **USB MIDI**, when the output is an interface with MIDI of its own: OFF leaves that interface's MIDI alone, notes and
  clock both ways. It is for one whose MIDI makes the sound stall, such as the bluebox. Other MIDI devices keep working.
- **IPAD USB** joins an iPad to the Brick's **bottom** USB-C port, with nothing to install on the iPad:
  - **RECORD**: the iPad records the app. Choose the Brick as the input in AUM, GarageBand or another audio app. The
    app plays on through its own output too.
  - **RECORD 4 CH** and **RECORD 8 CH**, in the apps with a ROUTING page: the iPad records outputs 1-4 or 1-8, each on
    its own, as ROUTING sends them, even with a stereo interface. That one plays outputs 1-2 only: a part sent to 3-4
    is heard there only if ROUTING keeps it in the mix.
  - **SAMPLE**: what the iPad plays is the app's input, in place of the interface's. Choose the Brick as the iPad's
    output.
  - **SAMPLE 4 CH** and **SAMPLE 8 CH**, in the apps with a ROUTING page: the iPad's channels are inputs 1-4 or 1-8,
    each one for ROUTING to pick, in place of the interface's inputs of those numbers. In AUM, send tracks to the
    Brick's outputs 1-2, 3-4 and so on.
  - MIDI goes both ways in either. Sound goes one way at a time, which is the port's limit.
  - The row says **plug in the iPad** until the iPad is there, then **iPad connected**. It is OFF each time the app
    starts. The clock link between Bricks uses the same port, so an app that has one stops following over it until
    this is OFF again.
  - Tried on a Brick Pro; not yet on a Brick or Brick Hammer.
- **BRICK AUDIO** plays one Brick into another, over the cable of the clock link: a powered USB hub in the **top** port
  of the Brick that sends, and the **bottom** port of the Brick that listens in that hub.
  - **SEND**: the app's output goes to every Brick listening. The app plays on through its own output too.
  - **LISTEN**: the other Brick's sound is the app's input, in place of the interface's.
  - The row says **link a Brick** until the other one is there, then the name of its app. Both need the same sample
    rate; the row says so when they differ, and nothing is played until they agree.
  - It is OFF each time the app starts. LISTEN and IPAD USB use the same port: turning one on turns the other off.
  - Not yet tried on two Bricks.

OUTPUT 2 to 4 and INPUT 2 to 4 are kept in `audio.txt` (`out2=<vendor:product>`, `in2=` and so on), and CLOCK and USB MIDI there for each interface:
`clock@<vendor:product>=internal` or `=adat`, and `midi@<vendor:product>=off`.
<!-- end brickio popup-rows -->

Brickio also knows good buffer settings for the MCHStreamer ADAT, MixPre-6 II, bluebox and
OP-Z, keeps interfaces whose USB packets are shorter than 1 ms on the Brick's own driver, and its newer
driver (`snd-usb-audio-bk.ko`) no longer fails with "open: Invalid argument" on high-speed interfaces.

### Routing

Brickio's routing page, the same page as in TrimFX, Hi5, RadioScan and Columbia Street: hold **MENU** for the
audio pop-up, choose **ROUTING** and press **A** (left / right on that row, or on **IO → Routing**, step the
presets without opening it). On the page, up / down choose a row, left / right change it, A steps it on, B
closes it; MENU still opens the pop-up over it and START still starts and stops. It is kept in `routing.txt`
beside `conduit.cfg` (one line a track, `TRACK 2=in:3-4 out:5-6`); the old multichannel settings of
`conduit.cfg` (`multichannel=`, `mc_outputs=`, `mc_track_inputs=`, `t1_input=` ...) are read into it once.
Only with brickio (not with `audio_path=sdl`). Everything runs at 48 kHz.

| Row | Choices |
| --- | --- |
| **Preset** | *MIX ONLY*: every track only in the mix, on the pop-up's OUT CH, and the input from its IN CH, exactly as in stereo. *MIX + TRACKS*: 1-2 the mix (everything, as heard), 3-6 tracks 1-4, each in mono. *STEREO TRACKS*: tracks 1-4 on 1-2, 3-4, 5-6, 7-8, and no mix. *TWO OUTS*: tracks 1 and 2 on 1-2, 3 and 4 on 3-4, and no mix. The presets leave the inputs as they are. |
| **Track 1-4 IN** | *MAIN IN* (the pop-up's IN CH, shared), or the track's own input: a pair (1-2 ... 7-8) or one channel (1 ... 8, on both sides of the track). |
| **Track 1-4 MONO** | On a one-channel input: *STEREO OUT*, or *MONO OUT* (the track's own output summed to mono). |
| **Track 1-4 OUT** | *MAIN OUT* (in the mix only), or an output of its own as well: a pair, or one channel ((L + R) / 2). |

**One input, an output for each loop, on up to four interfaces at once:** put them all on a powered USB hub in the top port and
choose the second on the pop-up (hold MENU, **MORE**, **OUTPUT 2**), then the third and fourth on the rows that show below it.
The first is outputs 1-2, the second 3-4, the third 5-6 and the fourth 7-8. *STEREO TRACKS* then gives each track, so each
loop, an interface of its own; *TWO OUTS* is for two interfaces. Every track goes on recording from the one input (MAIN IN).
Not yet tried on a Brick.

- **A track is always in the mix too**; its own output is a copy. Where a track's own output takes up the main
  pair (the pop-up's OUT CH: *STEREO TRACKS* puts track 1 on 1-2), the mix isn't sent at all.
- **A track's output** is the track after its volume, pan, mute and fades, before the FX and reverb sends take
  their part (as the stems a mixdown saves), times **Master**, and rounded off as the mix is. The master FX,
  the reverb, the master scatter and the monitored input are on the mix only.
- **Fewer channels than the routing:** an output the interface hasn't goes into the mix only (the page says NOT
  HERE: INTO MAIN). With no mix (*STEREO TRACKS*, *TWO OUTS*) that track plays on the main pair instead, beside track 1; a pair with only its first
  channel there is that channel, mono. An input the interface hasn't records silence (NOT ON THIS INTERFACE).
  The channels are read again when an interface is plugged in or swapped. A change dips the sound for 10 ms.
- **A track with its own input** records it dry, with **Input gain**; **Channels** and **Record live input**
  apply to the shared input (MAIN IN). **Rec trigger: Level** listens to the track's own input. What's
  monitored (**Input monitor**) is the shared input.

## Build

```sh
make              # cross-compile for the TrimUI -> build/trimui/conduit
make desktop      # a build for this computer -> build/desktop/conduit
                  #   (run it windowed: CONDUIT_WINDOWED=1 build/desktop/conduit)
make test         # engine + WAV unit tests (ASan/UBSan)
make test-e2e     # the desktop build, run headless on SDL's disk audio driver,
                  #   with a FIFO standing in for a USB MIDI device
make manual       # build/Conduit-manual.pdf (needs Chrome or Chromium, pdftotext, numpy and Pillow)
make package      # build/Conduit-mustardos.muxapp
make update-test  # the self-update end to end, against lib/brickio/tools/fake_github.py (a local GitHub)
make version      # the version built (CONDUIT_VERSION in src/update.h, or VERSION=x.y.z)
```

The TrimUI build is cross-compiled with [zig](https://ziglang.org) (aarch64, glibc 2.28)
against the SDL2 headers in `third_party/` and links to the firmware's own SDL2 at run
time, like the other TrimUI apps. Without zig on the path, run
`pip install ziglang==0.14.1`. The desktop build needs the SDL2 dev files
(`libsdl2-dev`).

The manual's words are in `docs/manual/`. Its pictures, and the settings with their choices and starting values, come
from the app as it is built, and `make manual` stops when a setting or a button isn't explained.

On every push, CI (`.github/workflows/build.yml`) builds the packages and the manual, checks them,
and runs the unit and end-to-end tests. To release, set the new version in `CONDUIT_VERSION`
(`src/update.h`) and in the README's **Latest release** line, merge that, then push a `v*` tag (or create a release
on the website, or run the workflow by hand with a tag): the package and the
manual are built as the tag's version and published with `.github/release-notes.md`. CI fails when
the tag isn't the source's version, when the README's line differs from it, or when it is behind the newest tag.

The updater (brickio's `appupdate` and `https`, the same in every app; `src/update.c` says which release and
which files are yours) reaches GitHub over HTTPS with [Mbed TLS](https://github.com/Mbed-TLS/mbedtls) 3.6.7, which
`make` downloads (pinned by its SHA-256) into `third_party/mbedtls/` (not committed), builds with
`lib/brickio/tools/mbedtls.mk` and links in statically. Mbed TLS is under Apache-2.0 (or GPL-2.0-or-later); the
package carries its licence as `LICENSE-mbedtls.txt`. `Apps/Conduit/cacert.pem` is curl's extract of
Mozilla's CA certificates (MPL-2.0), which the updater checks GitHub's certificate against.
`build/conduit_update APP_DIR [--force]` (from `src/main_update.c`) checks for a newer release and
installs it into `APP_DIR`, as the app does on **A**; point `CONDUIT_UPDATE_API` at
`lib/brickio/tools/fake_github.py` (`http://127.0.0.1:8766/latest.json`) to try one without the internet.
Releases must stay full releases marked Latest (the updater reads GitHub's latest release, which
leaves pre-releases and drafts out), tagged `v<number>.<number>...`, higher each time.

Keyboard on desktop: arrows, X=A, Z=B, S=X, A=Y, Q/W=L1/R1, 1/2=L2/R2,
Backspace=SELECT, Enter=START, Esc=MENU.

## Layout

```
src/main.c          starting and closing
src/app.h, app.c    what the app's files share: the state (G), toasts, the MIDI map, conduit.cfg
src/params.c        the settings: names, ranges, choices, and the pop-ups' pages
src/audio.c         devices, the routing and brickio's callback
src/actions.c       what a control does: saving, takes, scenes, sessions, the X/Y mix
src/input.c         MIDI, the sticks, the buttons
src/watch.c         the log's lines about what plays and changes
src/draw.c          drawing: the metal, lamps, lettering and the lanes
src/grid.c          the settings pop-ups' knobs and switches
src/screen.c        the frame: header, footer, lists, the update prompt
src/selftest.c      the self-test, and the manual's pictures
src/applog.c        the log (log.txt): timestamps, stderr, STAT / HW / INPUT, the monitor thread, crashes
src/update.c        self-update: which release is Conduit's and which files are yours (the rest: brickio's appupdate, https)
src/dsp.c           engine: input FIFO, four tracks, sync transport (MIDI clock, the USB link), overdub/undo, FX, mixdown
src/motion.c        the moves: shapes, rates, and what they do to a copy of the settings
src/session.c       sessions and the autosave (its own thread)
src/route.c         routing (brickio's routing page): brickio's channels into the engine's lanes, the mix and tracks out
src/wifisync.c      tempo over Wi-Fi: Conduit's side of brickio's sync, leading and following
src/clockmidi.c     USB MIDI and the clock on brickio: its messages to the UI, the clock in and out to and from the engine
src/verb.c          the reverb send: tone, pre-delay, the Bloom, width, level
src/midiverb2.c     MidiVerb II programs 45 and 49, exact (from midiverb_emulator)
src/bloom.c         the adjustable Bloom (the same design in floating point)
src/wav.c           WAV writer (fsync) and reader (+ resampler)
src/font_data.h     embedded DejaVu Sans Mono glyphs (make font: tools/genfont.py)
lib/brickio/        the TrimUI apps' shared code, from sydilaxe/Brickio-dev (BRICKIO_VERSION says which):
                    the USB audio, MIDI, the clock's wiring, the link between Bricks (its clock and its sound), the
                    updater and the build's tools. Conduit's engine keeps its own musical clock
Apps/Conduit/       the app folder: launch.sh, conduit_diag.sh, sysinfo.sh
mustardos/          MustardOS: mux_launch.sh, wake_screen.sh, the list glyph
third_party/        SDL2 headers for the cross build
docs/manual/        the PDF manual's words and style
tools/              genfont.py, manual.py and manual_loops.py (the PDF manual)
tests/              unit tests and the end-to-end script
```

Inspired by [GrainBrick](https://github.com/ETRNLIAM/GrainBrick). Conduit
shares no code with it. The Bloom reverb's MidiVerb II programs come from
thement's [midiverb_emulator](https://github.com/thement/midiverb_emulator).

## License

Conduit is free software under the GNU General Public License, version 3
or (at your option) any later version: see [LICENSE](LICENSE). You may
copy, change and share it, as long as what you share stays under the same
license with its source. The embedded glyphs come from DejaVu fonts, which
use the Bitstream Vera license.
