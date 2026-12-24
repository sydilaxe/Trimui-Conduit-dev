/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "clockmidi.h"
#include "link.h"       /* lib/brickio's, as the two below */
#include "linkpos.h"
#include "mclockio.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 24 ticks a beat (6 a 16th): tick k goes when the sound heard reaches k/6 16ths.
 * Started on the first 16th: Start, and the next tick is the first. Started
 * later: song position (the next 16th) and Continue as the sound gets there. */
int cm_clock_out(MidiClockOut *co, double pos16, int run, int transport, uint8_t *out, int max)
{
    int n = 0;
    if (!run) {
        if (co->running && transport && n < max) out[n++] = 0xFC;
        co->running = co->pending = 0;
        return n;
    }
    long want = (long)floor(pos16 * 6.0);
    if (!co->running) {
        co->running = 1;
        if (!transport) co->sent = want;   /* the ticks alone, from here */
        else if (pos16 < 1.0 / 6.0) {
            out[n++] = 0xFA;
            co->sent = want;
        } else if (max >= 3) {
            long spp = (long)ceil(pos16);
            out[n++] = 0xF2, out[n++] = (uint8_t)(spp & 127), out[n++] = (uint8_t)(spp >> 7 & 127);
            co->cont_at = spp * 6;
            co->pending = 1;
        }
        return n;
    }
    if (co->pending) {
        if (want < co->cont_at) return 0;
        out[n++] = 0xFB;
        co->pending = 0;
        co->sent = co->cont_at;
    }
    if (want < co->sent - 6) co->sent = want;   /* moved back: carry on from there */
    while (co->sent < want && n < max) { out[n++] = 0xF8; co->sent++; }
    return n;
}

int cm_msg(const MidiEv *ev, MidiMsg *m)
{
    memset(m, 0, sizeof *m);
    m->ch = ev->ch, m->num = ev->num, m->val = ev->val;
    switch (ev->type) {
    case MIDI_NOTE: m->type = ev->val ? MM_NOTE : MM_NOTE_OFF; return 1;
    case MIDI_CC:   m->type = MM_CC; return 1;
    case MIDI_BEND: m->type = MM_PB; m->num = 0; m->val = (uint16_t)(ev->num | ev->val << 7); return 1;
    }
    return 0;
}

/* ------------------------------------------------- the engine's clock, to brickio's wiring (McioClock) */

static struct { Engine *e; int started, send_clock, start_out; double link_sent; MidiClockOut co; } M;

/* the ports' reader and the link's thread both feed the engine's events, which take one producer at a time */
static pthread_mutex_t clk_mx = PTHREAD_MUTEX_INITIALIZER;
static void lock(void) { pthread_mutex_lock(&clk_mx); }
static void unlock(void) { pthread_mutex_unlock(&clk_mx); }

/* CLOCK_MONOTONIC, as eng_clock */
static void realtime(uint8_t b, uint64_t t_us) { eng_midi_clock(M.e, b, (double)t_us * 1e-6); }
static void song_position(int sixteenths) { (void)sixteenths; }   /* Continue carries on from where Conduit is */
static void link_position(uint64_t t_us, double pos16, double bpm, int playing) { eng_link_pos(M.e, pos16, bpm, playing, (double)t_us * 1e-6); }

/* every millisecond: the clock out */
static int step(uint64_t t_us, uint8_t *out, int max)
{
    double pos = 0, bpm = 0; int run = 0, fol = 0;
    int have = eng_heard(M.e, (double)t_us * 1e-6, &pos, &bpm, &run, &fol);
    /* only when asked (CLOCK OUT), at OUT DIV's ratio, with Start and Stop or without (START OUT) */
    int lead = have && M.send_clock && M.e->p[P_CLOCK_OUT] > 0.5f && !fol;
    M.start_out = M.e->p[P_START_OUT] > 0.5f;
    return cm_clock_out(&M.co, pos * eng_clkdiv(M.e->p[P_OUT_DIV]), lead && run, M.start_out, out, max);
}

/* to the Bricks following (which asked to, by plugging in): where the sound is, at its own
 * tempo, leading or passing another clock on */
static int link_step(uint64_t t_us, uint8_t *out, int max)
{
    double now = (double)t_us * 1e-6, pos, bpm; int run, fol;
    if (now - M.link_sent < 0.02 || !eng_heard(M.e, now, &pos, &bpm, &run, &fol)) return 0;
    M.link_sent = now;
    return linkpos_encode(out, max, pos, bpm, run);
}

static int sending(void) { return M.co.running && M.start_out; }

static const McioClock clock_ = { realtime, song_position, link_position, step, link_step, sending };

static void notice(const char *msg) { fprintf(stderr, "[conduit] %s\n", msg); }

int cm_start(Engine *e)
{
    if (M.started) return 0;
    memset(&M, 0, sizeof M);
    M.e = e;
    const char *v = getenv("CONDUIT_MIDI_CLOCK");
    M.send_clock = !(v && *v == '0');
    const McioConfig c = { .lock = lock, .unlock = unlock, .midi = 1, .links = 1, .notice = notice, .own = &clock_ };
    mcio_init(&c);
    const char *dev = getenv("CONDUIT_MIDI_DEV");
    if (midi_start(dev && *dev ? dev : NULL, NULL)) return -1;
    M.started = 1;
    if (mcio_start()) notice("no clock thread: the MIDI clock isn't sent, nor to Bricks following");
    /* the bottom port as a clock link: a Brick with a hub can lead this one */
    link_follow_start("CONDUIT", mcio_link_bytes, NULL, notice);
    return 0;
}

void cm_stop(void)
{
    if (!M.started) return;
    link_follow_stop();
    mcio_stop();   /* Stop sent, if the clock was going out with Start */
    midi_stop();
    M.started = 0;
}

int cm_poll(MidiMsg *m)
{
    MidiEv ev;
    while (midi_poll(&ev, 1) == 1) if (cm_msg(&ev, m)) return 1;
    return 0;
}

void cm_devices(char *out, int sz)
{
    char name[64];
    if (sz > 0) out[0] = 0;
    for (int i = 0; midi_port_name(i, name, sizeof name); i++) {
        size_t l = strlen(out);
        snprintf(out + l, (size_t)sz - l, "%s%s", l ? ", " : "", name);
    }
}

void cm_link_status(int *followers, int *follow_state)
{
    *followers = mcio_links();
    *follow_state = link_follow_state();
}

int cm_link_leads(void) { return link_follow_state() == 2; }

void cm_wifi_pos(double pos16, double bpm, int playing, double t)
{
    lock();
    if (M.e) eng_wifi_pos(M.e, pos16, bpm, playing, t);
    unlock();
}
