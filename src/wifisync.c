/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "wifisync.h"
#include <pthread.h>
#include <string.h>
#include <unistd.h>

#define SEND_S 0.02 /* the engine hears of the leader this often */

static struct {
    Engine *e;
    WsConfig c;
    volatile int mode, run;
    volatile int sending;               /* the engine hears of a leader */
    int thread;
    pthread_t th;
    double sent_t;
    /* the leader's clock: pos (16ths, as heard there) at t, and on from there while it plays */
    double t, pos, bpm, rate;
    int play, started;
} W;

static double now(void) { return W.e->now ? W.e->now() : eng_clock(); }

static double leader_pos(double t) { return W.pos + (W.play ? (t - W.t) * W.bpm / 15.0 * W.rate : 0.0); }
static void hold(void) { double t = now(); W.pos = leader_pos(t); W.t = t; }

static int heard(double *pos, double *bpm)
{
    int run = 0, fol = 0;
    *pos = *bpm = 0;
    return eng_heard(W.e, now(), pos, bpm, &run, &fol) && run && *bpm > 0;
}

static int usb_leads(void) { return W.c.usb_leads && W.e->p[P_CLOCK] > 0.5f && W.c.usb_leads(); }

/* a MIDI clock or a Brick on the USB link is followed: that is passed on */
static int other_clock(void) { return usb_leads() || (!W.sending && !W.e->tr.wifi && W.e->tr.following && W.e->tr.bpm > 0); }

static int c_mode(void)
{
    double pos, bpm;
    if (W.mode != SYNC_AUTO) return W.mode;
    if (other_clock()) return SYNC_LEAD;
    if (sync_status()->following) return SYNC_FOLLOW; /* (it stays with its leader, a tempo of its own or not) */
    return heard(&pos, &bpm) ? SYNC_AUTO : SYNC_FOLLOW;
}

static int following(void) { return sync_status()->following; }
static float c_bpm(void) { double p, b; return (float)(following() ? W.bpm : heard(&p, &b) ? b : W.e->tr.bpm); }
static double c_position(void) { double p, b; if (following()) return leader_pos(now()); heard(&p, &b); return p; }
static int c_playing(void) { double p, b; return following() ? W.play : heard(&p, &b); }
static void c_set_bpm(float bpm) { hold(); W.bpm = bpm; }
static void c_set_rate(double r) { hold(); W.rate = r; }
static void c_set_playing(int on) { hold(); W.play = on; W.started = on; }
static void c_set_position(double p)
{
    /* at a start it's given what the leader is making; the clock here is what is heard there */
    if (W.started) p -= SYNC_WIRE_LEAD_US * 1e-6 * W.bpm / 15.0;
    W.started = 0;
    W.pos = p, W.t = now();
}

static const SyncClock clock_ = { .mode = c_mode, .bpm = c_bpm, .set_bpm = c_set_bpm, .position = c_position,
                                  .set_position = c_set_position, .set_rate = c_set_rate, .playing = c_playing,
                                  .set_playing = c_set_playing, .stay_stopped = 1 };
const SyncClock *ws_clock(void) { return &clock_; }

void ws_turn(double t)
{
    if (!following()) { /* the next leader starts afresh */
        W.play = W.started = 0, W.bpm = 0, W.rate = 1;
        W.sending = 0;
        return;
    }
    if (W.bpm <= 0 || t - W.sent_t < SEND_S) return;
    W.sent_t = t;
    W.sending = !usb_leads();
    if (W.sending) W.c.position(leader_pos(t), W.bpm, W.play, t);
}

static void *loop(void *arg)
{
    (void)arg;
    sync_init(&clock_);
    while (W.run) {
        double t = eng_clock();
        sync_poll((uint64_t)(t * 1e6));
        ws_turn(t);
        /* following, a packet is best met as it comes: its position is compared with the clock here */
        usleep(following() ? 1000 : 5000);
    }
    sync_close();
    sync_core_init(&clock_, 0); /* no leader left */
    ws_turn(0);
    return NULL;
}

void ws_init(Engine *e, const WsConfig *c)
{
    memset(&W, 0, sizeof W);
    W.e = e, W.c = *c, W.rate = 1;
    sync_core_init(&clock_, 0);
}

void ws_force(int mode) { W.mode = mode; }

void ws_mode(int mode)
{
    if (!W.e || mode == W.mode) return;
    W.mode = mode;
    if (mode == SYNC_OFF) ws_stop();
    else if (!W.thread) {
        W.run = 1;
        W.thread = pthread_create(&W.th, NULL, loop, NULL) == 0;
    }
}

SyncStatus ws_status(void) { return *sync_status(); }

void ws_stop(void)
{
    W.mode = SYNC_OFF, W.run = 0;
    if (W.thread) pthread_join(W.th, NULL);
    W.thread = 0;
}
