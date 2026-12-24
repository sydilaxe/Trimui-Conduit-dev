/* SPDX-License-Identifier: GPL-3.0-or-later */
/* USB MIDI and the clock, on brickio: its midi.c reads and writes the ports, its mclockio.c carries the clock both ways
 * and leads the Bricks following on the USB link (link.h), and this says what they mean to Conduit's engine, which
 * keeps its own musical clock (loops on bars, dsp.c). Clock goes straight to the engine; notes, CCs and pitch bend are
 * queued for the UI. While Conduit leads (Sync to Internal, or Auto with no clock coming) and Send MIDI clock is on,
 * clock, Start (or song position and Continue) and Stop go to every port, timed to the sound as it is heard; the Bricks
 * following get where the sound is 50 times a second. A Brick leading over the link is followed through the same path. */
#pragma once
#include <stdint.h>
#include "dsp.h"
#include "midi.h"   /* lib/brickio's */

enum { MM_NOTE = 1, MM_NOTE_OFF, MM_CC, MM_PB };
typedef struct {
    uint8_t type, ch, num;     /* ch 0..15; num: note or CC number */
    uint16_t val;              /* velocity / CC value 0..127; pitch bend 0..16383 */
} MidiMsg;

/* a message of brickio's as the UI takes it: 1, or 0 for one it has no use for (clock, program change, pressure) */
int cm_msg(const MidiEv *ev, MidiMsg *m);

/* start the ports, the clock and the link (devices are found and re-found as they come and go).
 * CONDUIT_MIDI_DEV: another pattern for the ports (tests: a FIFO); CONDUIT_MIDI_CLOCK=0: never send the clock */
int  cm_start(Engine *e);
void cm_stop(void);
int  cm_poll(MidiMsg *m);    /* UI thread: next note / CC / bend, 0 if none */
void cm_devices(char *out, int sz);   /* names of the open ports, "" if none */
/* Bricks following on the USB link, and this one's own link: 0 off, 1 waiting
 * for a leader, 2 a leader sending */
void cm_link_status(int *followers, int *follow_state);

/* wifisync.h's: a leading Brick on the USB link; a leader's position over Wi-Fi, to the engine */
int cm_link_leads(void);
void cm_wifi_pos(double pos16, double bpm, int playing, double t);

/* the clock out, stepped: the bytes to send for the sound heard at pos16
 * (16ths since the transport started) while run */
typedef struct { int running, pending; long sent, cont_at; } MidiClockOut;
/* transport: Start / Stop / Continue and song position with the ticks, or the ticks alone */
int cm_clock_out(MidiClockOut *co, double pos16, int run, int transport, uint8_t *out, int max);
