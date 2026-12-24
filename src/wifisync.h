/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Tempo over Wi-Fi (lib/brickio/sync.h, the one HI5, Jaffedrone and the other apps speak), for Conduit's transport.
 *
 * Leading, the others get where Conduit's sound is. Following, the leader is a clock kept here, and its position goes
 * to the engine 50 times a second as a leading Brick's does on the USB link. Which of the two, SYNC -> Wi-Fi says:
 *   AUTO    follows a leader there is; leads once Conduit has a tempo of its own (a loop, or a set one)
 *   LEAD, FOLLOW   always, never
 * A MIDI clock or a Brick on the USB link that is followed is passed on: Conduit leads then, but for FOLLOW. */
#ifndef WIFISYNC_H
#define WIFISYNC_H

#include "dsp.h"
#include "sync.h" /* lib/brickio: SYNC_OFF, SYNC_AUTO, SYNC_LEAD, SYNC_FOLLOW */

typedef struct {
    int (*usb_leads)(void);                                        /* a Brick on the USB link is followed */
    void (*position)(double pos16, double bpm, int playing, double t); /* to the engine: eng_wifi_pos, one at a time */
} WsConfig;

void ws_init(Engine *e, const WsConfig *c);
void ws_mode(int mode);                 /* SYNC_*: starts and ends its thread; call it as often as you like */
SyncStatus ws_status(void);             /* all 0 when off */
void ws_stop(void);

/* for the tests: the clock without the network or the thread, and one turn of the thread at time t (seconds) */
const SyncClock *ws_clock(void);
void ws_force(int mode);
void ws_turn(double t);

#endif
