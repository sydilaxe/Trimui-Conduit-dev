/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Unit tests for the Conduit engine and WAV I/O (built with ASan/UBSan). */
#define _GNU_SOURCE
#include "../src/dsp.h"
#include "../src/wav.h"
#include "../src/clockmidi.h"
#include "../lib/brickio/link.h"
#include "../lib/brickio/linkpos.h"
#include <fcntl.h>
#include <glob.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define T(c, msg) do { if (c) printf("ok   %s\n", msg); else { printf("FAIL %s\n", msg); fails++; } } while (0)

static void feed_sine(Engine *e, float hz, float amp, int frames)
{
    float in[512 * 2], out[512 * 2];
    static double ph;
    for (int done = 0; done < frames; done += 512) {
        for (int i = 0; i < 512; i++) {
            float s = amp * (float)sin(ph); ph += 2 * M_PI * hz / CD_SR;
            in[2 * i] = s; in[2 * i + 1] = s;
        }
        eng_push_input(e, in, 512);
        eng_render(e, out, 512);
    }
}

static void run_silence(Engine *e, int frames, float *peak)
{
    float in[512 * 2] = { 0 }, out[512 * 2];
    *peak = 0;
    for (int done = 0; done < frames; done += 512) {
        eng_push_input(e, in, 512);
        eng_render(e, out, 512);
        for (int i = 0; i < 1024; i++) {
            if (!isfinite(out[i])) { *peak = NAN; return; }
            if (fabsf(out[i]) > *peak) *peak = fabsf(out[i]);
        }
    }
}

static double rms(const float *st, int n)
{
    double s = 0; for (int i = 0; i < 2 * n; i++) s += st[i] * st[i];
    return sqrt(s / (2.0 * n));
}

/* largest step between consecutive output samples, per channel */
static float max_step(const float *o, int frames, float *prev)
{
    float m = 0;
    for (int i = 0; i < frames; i++)
        for (int c = 0; c < 2; c++) {
            float d = fabsf(o[2 * i + c] - prev[c]); if (d > m) m = d; prev[c] = o[2 * i + c];
        }
    return m;
}

/* The capture device's clock runs 0.2% fast, then 0.2% slow, against the
 * output's, in other-sized blocks that arrive up to 300 frames early or late: the monitored input must stay continuous (no
 * dropped or inserted audio) and the FIFO must never run dry or overflow. */
static void test_drift(void)
{
    Engine *e = calloc(1, sizeof *e);
    eng_init(e, 2);
    e->p[P_MONITOR] = 1; e->in_block = 480;
    float in[600 * 2], out[512 * 2], prev[2] = { 0, 0 };
    double ph = 0, owed = 0, pushed = 0;
    srand(1);
    for (int dir = 0; dir < 2; dir++) {
        double speed = dir == 0 ? 1.002 : 0.998;
        float worst = 0; uint32_t u0 = 0, o0 = 0;
        for (int k = 0; k < 6000; k++) {          /* ~64 s */
            owed += 512 * speed;
            double jitter = rand() % 601 - 300;
            while (pushed + 480 <= owed + jitter) {
                pushed += 480;
                for (int i = 0; i < 480; i++) {
                    float s = 0.5f * (float)sin(ph); ph += 2 * M_PI * 110 / CD_SR;
                    in[2 * i] = in[2 * i + 1] = s;
                }
                eng_push_input(e, in, 480);
            }
            eng_render(e, out, 512);
            /* the first seconds may grow the FIFO's margin once */
            if (k == 400) { u0 = e->underruns; o0 = e->overruns; prev[0] = out[1022]; prev[1] = out[1023]; }
            if (k > 400) { float m = max_step(out, 512, prev); if (m > worst) worst = m; }
        }
        /* a 0.5 110 Hz sine moves at most 0.0072 per sample */
        char msg[120];
        snprintf(msg, sizeof msg, "input %s 0.2%%: continuous (max step %.4f), no underruns or overflows",
                 dir == 0 ? "fast by" : "slow by", worst);
        T(worst < 0.01f && e->underruns == u0 && e->overruns == o0, msg);
    }
    eng_free(e); free(e);
}

/* A capture device that runs at 48 kHz while the driver calls it 44.1 kHz
 * (so SDL hands over 52.2k frames a second): the engine must measure that,
 * record the take at its real pitch and keep the FIFO from overflowing.
 * The reverse (44.1 kHz called 48) must work too. */
static void test_rate_mismatch(void)
{
    for (int dir = 0; dir < 2; dir++) {
        double speed = dir == 0 ? 48000.0 / 44100.0 : 44100.0 / 48000.0;
        Engine *e = calloc(1, sizeof *e);
        eng_init(e, 4);
        e->in_block = 512; e->in_restart = 1;
        float in[600 * 2], out[512 * 2];
        double ph = 0, owed = 0, pushed = 0;
        uint32_t o0 = 0, u0 = 0;
        for (int k = 0; k < 900; k++) {            /* ~9.6 s */
            owed += 512 * speed;
            while (pushed + 512 <= owed) {
                pushed += 512;
                for (int i = 0; i < 512; i++) {
                    /* a 440 Hz tone in real time, sampled at the device's real rate */
                    float s = 0.5f * (float)sin(ph); ph += 2 * M_PI * 440 / (CD_SR * speed);
                    in[2 * i] = in[2 * i + 1] = s;
                }
                eng_push_input(e, in, 512);
            }
            if (k == 300) { o0 = e->overruns; u0 = e->underruns; eng_rec_button(e, 0); }
            if (k == 300 + 94) eng_rec_button(e, 0);   /* ~1 s take */
            eng_render(e, out, 512);
        }
        char msg[160];
        snprintf(msg, sizeof msg, "input %s: measured %.4f (want %.4f)",
                 dir == 0 ? "48k sent as 44.1k" : "44.1k sent as 48k", e->in_ratio, speed);
        T(fabs(e->in_ratio - speed) < 0.01 * speed, msg);
        /* count zero crossings of the take: 440 Hz at CD_SR */
        int zc = 0;
        for (int i = 1; i < e->trk[0].len; i++) if ((e->trk[0].buf[2 * i - 2] < 0) != (e->trk[0].buf[2 * i] < 0)) zc++;
        double hz = zc / 2.0 * CD_SR / e->trk[0].len;
        snprintf(msg, sizeof msg, "  the take keeps its pitch: %.1f Hz (want 440), no overflows or underruns", hz);
        T(fabs(hz - 440) < 3 && e->overruns == o0 && e->underruns == u0, msg);
        eng_free(e); free(e);
    }
}

/* Overdubbing doesn't put the input on the output unless Input monitor
 * asks for it (an interface's own monitoring would be doubled); the new
 * layer is heard when the loop comes round. */
static void test_overdub_monitor(void)
{
    Engine *e = calloc(1, sizeof *e);
    eng_init(e, 2);
    int n = CD_SR;
    float *z = calloc((size_t)n * 2, sizeof(float));
    eng_set_buffer(e, 0, z, n); free(z);
    float pk; run_silence(e, 4096, &pk);     /* FIFO primed */
    eng_play_toggle(e, 0); run_silence(e, 4096, &pk);
    for (int mon = 0; mon < 2; mon++) {
        e->p[P_MONITOR] = (float)mon;
        eng_overdub_toggle(e, 0);
        /* first 0.4 s of the overdub: the layer hasn't come round yet */
        float in[512 * 2], out[512 * 2], top = 0;
        static double ph;
        for (int k = 0; k < 40; k++) {
            for (int i = 0; i < 512; i++) { float v = 0.5f * (float)sin(ph); ph += 2 * M_PI * 220 / CD_SR; in[2 * i] = in[2 * i + 1] = v; }
            eng_push_input(e, in, 512);
            eng_render(e, out, 512);
            if (k >= 4) for (int i = 0; i < 1024; i++) if (fabsf(out[i]) > top) top = fabsf(out[i]);
        }
        eng_overdub_toggle(e, 0);
        char msg[120];
        if (mon == 0) {
            snprintf(msg, sizeof msg, "overdub with Input monitor 0%%: input not on the output (peak %.3f)", top);
            T(top < 0.01f, msg);
            /* the layer plays when the loop comes round */
            run_silence(e, CD_SR, &pk);
            snprintf(msg, sizeof msg, "  ... and plays back on the next pass (peak %.3f)", pk);
            T(pk > 0.3f, msg);
        } else {
            snprintf(msg, sizeof msg, "overdub with Input monitor 100%%: input heard straight away (peak %.3f)", top);
            T(top > 0.3f, msg);
        }
    }
    eng_free(e); free(e);
}

/* A take that doesn't end where it starts: the wrap must not click, and
 * neither may stopping or starting playback. */
static void test_seam_and_fades(void)
{
    Engine *e = calloc(1, sizeof *e);
    eng_init(e, 2);
    /* 0.513 s of a 0.6-amplitude 97 Hz sine: ends mid-cycle */
    int n = 24624;
    float *st = malloc(sizeof(float) * 2 * n);
    for (int i = 0; i < n; i++) st[2 * i] = st[2 * i + 1] = 0.6f * (float)sin(2 * M_PI * 97 * i / CD_SR);
    eng_set_buffer(e, 0, st, n);
    T(fabsf(st[2 * (n - 1)] - st[0]) > 0.3f, "test take ends far from where it starts");
    float in[512 * 2] = { 0 }, out[512 * 2], prev[2] = { 0, 0 }, worst = 0;
    eng_play_toggle(e, 0);
    for (int k = 0; k < 400; k++) {   /* ~8 wraps, plus the start */
        eng_push_input(e, in, 512); eng_render(e, out, 512);
        float m = max_step(out, 512, prev); if (m > worst) worst = m;
    }
    /* the sine moves at most 0.0076 per sample; the crossfade adds a little */
    char msg[100]; snprintf(msg, sizeof msg, "loop wraps and starts without a click (max step %.4f)", worst);
    T(worst < 0.02f, msg);
    eng_play_toggle(e, 0);
    worst = 0;
    for (int k = 0; k < 20; k++) {
        eng_push_input(e, in, 512); eng_render(e, out, 512);
        float m = max_step(out, 512, prev); if (m > worst) worst = m;
    }
    snprintf(msg, sizeof msg, "stop fades out (max step %.4f) to silence", worst);
    T(worst < 0.02f && fabsf(out[1022]) < 1e-6f, msg);
    free(st);
    eng_free(e); free(e);
}

/* Overdub plays along with what the player heard: a simulated player claps
 * the moment they hear the loop's click (lat_frames = 0: no device latency
 * besides the input FIFO), so the clap must land on the click, not after it,
 * and keep (100%) must leave the rest of the loop as it was. */
static void clap_along(Engine *e, int blocks, int *armed_in)
{
    float out[512 * 2], in[512 * 2];
    int clap = -1, hand = 0, refractory = *armed_in;
    for (int k = 0; k < blocks; k++) {
        /* the player's hand: the clap they started in the last block */
        memset(in, 0, sizeof in);
        /* clap = frames until the clap starts; it peaks 40 frames in */
        for (int i = 0; i < 512 && clap >= 0; i++) {
            if (clap > 0) { clap--; continue; }
            int c = ++hand;
            if (c > 80) { clap = -1; hand = 0; break; }
            in[2 * i] = in[2 * i + 1] = 0.3f * (1 - abs(c - 40) / 41.f);
        }
        eng_push_input(e, in, 512);
        eng_render(e, out, 512);
        /* the player's ear: a click in the loop (once per pass) */
        for (int i = 0; i < 512; i++) {
            if (refractory > 0) { refractory--; continue; }
            if (out[2 * i] > 0.2f) {
                /* heard at frame i of this block, which plays out during the next one:
                 * the clap starts at the same point of the next input block, 40 frames
                 * before the click's peak, as the player claps to its rise */
                clap = i; hand = 0; refractory = CD_SR / 2; break;
            }
        }
    }
    *armed_in = refractory;
}

static void test_overdub_timing(void)
{
    Engine *e = calloc(1, sizeof *e);
    eng_init(e, 2);
    e->lat_frames = 0;
    e->trk[0].p[P_DECAY] = 0;   /* this test checks the rest of the loop stays as it was */
    int n = CD_SR;
    float *st = calloc((size_t)n * 2, sizeof(float));
    int at = 30000;   /* one click in the loop, peaking at `at` */
    for (int i = -40; i <= 40; i++) st[2 * (at + i)] = st[2 * (at + i) + 1] = 0.4f * (1 - abs(i) / 41.f);
    eng_set_buffer(e, 0, st, n);
    eng_play_toggle(e, 0);
    int refr = 0;
    clap_along(e, 40, &refr);
    float *before = malloc(sizeof(float) * 2 * n);
    memcpy(before, e->trk[0].buf, sizeof(float) * 2 * n);
    eng_overdub_toggle(e, 0);
    clap_along(e, 100, &refr);   /* about one pass */
    eng_overdub_toggle(e, 0);
    clap_along(e, 1, &refr);
    int best = -1; float bv = 0;
    for (int i = 0; i < n; i++) { float d = e->trk[0].buf[2 * i] - before[2 * i]; if (d > bv) { bv = d; best = i; } }
    char msg[120];
    snprintf(msg, sizeof msg, "overdub lands on the beat it was played to (%+d frames)", best - at);
    T(best >= 0 && abs(best - at) <= 256, msg);
    int other = 0;
    for (int i = 0; i < n; i++) if (abs(i - at) > 600 && fabsf(e->trk[0].buf[2 * i] - before[2 * i]) > 1e-4f) other++;
    T(other == 0, "overdub with keep 100% leaves the rest of the loop untouched");
    free(st); free(before);
    eng_free(e); free(e);
}

/* Erase: stops with a fade and leaves an empty buffer, no new recording */
static void test_erase(void)
{
    Engine *e = calloc(1, sizeof *e);
    eng_init(e, 2);
    float *st = malloc(sizeof(float) * 2 * CD_SR);
    for (int i = 0; i < 2 * CD_SR; i++) st[i] = 0.3f;
    eng_set_buffer(e, 0, st, CD_SR);
    eng_play_toggle(e, 0);
    float in[512 * 2] = { 0 }, out[512 * 2], prev[2] = { 0, 0 }, worst = 0;
    for (int k = 0; k < 10; k++) { eng_push_input(e, in, 512); eng_render(e, out, 512); max_step(out, 512, prev); }
    eng_erase(e, 0);
    for (int k = 0; k < 10; k++) {
        eng_push_input(e, in, 512); eng_render(e, out, 512);
        float m = max_step(out, 512, prev); if (m > worst) worst = m;
    }
    T(e->trk[0].len == 0 && !e->trk[0].playing && e->trk[0].rec_state == ST_IDLE && worst < 0.01f,
      "erase fades out, empties the buffer and doesn't start recording");
    free(st);
    eng_free(e); free(e);
}

static double mean_abs(const float *st, int n)
{
    double a = 0; for (int i = 0; i < 2 * n; i++) a += fabs(st[i]);
    return a / (2.0 * n);
}

static void blocks(Engine *e, float level, int count)
{
    float in[512 * 2], out[512 * 2];
    for (int i = 0; i < 1024; i++) in[i] = level;
    for (int k = 0; k < count; k++) { eng_push_input(e, in, 512); eng_ui_tick(e); eng_render(e, out, 512); }
}

/* how much of a sine of k cycles over the loop's n frames there is, and where in its cycle it is */
static double sine_in(const float *b, int n, int k, double *ph)
{
    double c = 0, s = 0;
    for (int i = 0; i < n; i++) { double a = 2 * M_PI * k * i / n; c += b[2 * i] * cos(a); s += b[2 * i] * sin(a); }
    if (ph) *ph = atan2(c, s);
    return 2 * sqrt(c * c + s * s) / n;
}

/* Decay: Wear: the highs go before the lows, flakes come off and stay off, nothing moves in time, no clicks at the
 * seam, either way round; and undo has the loop as it was */
static void test_wear(void)
{
    enum { N = 48000 };                /* a pass: a second */
    int n = N + CD_XFADE / 2, ls, le;
    float *st = malloc(sizeof(float) * 2 * n);
    char msg[160];
    for (int rev = 0; rev < 2; rev++) {
        Engine *e = calloc(1, sizeof *e);
        eng_init(e, 2);
        for (int i = 0; i < n; i++)
            st[2 * i] = st[2 * i + 1] = (float)(0.3 * sin(2 * M_PI * 200 * i / N) + 0.1 * sin(2 * M_PI * 8000 * i / N));
        eng_set_buffer(e, 0, st, n);
        eng_loop_range(e, 0, &ls, &le);
        Track *t = &e->trk[0];
        t->p[P_REVERSE] = (float)rev; t->p[P_DECAY] = 0.1f; t->p[P_DECAY_MODE] = 2;
        eng_play_toggle(e, 0);
        const float *b = t->buf + 2 * ls;
        double p0, p1, h0, h1, lo0 = sine_in(b, N, 200, &p0), hi0 = sine_in(b, N, 8000, &h0);
        blocks(e, 0, 20 * N / 512);    /* 20 passes */
        double lo = sine_in(b, N, 200, &p1) / lo0, hi = sine_in(b, N, 8000, &h1) / hi0;
        /* the filter alone: (1 - 0.1 (1 - cos w))^20 at 8 kHz is 0.36, at 200 Hz 1; the level 0.99^20 = 0.82 */
        snprintf(msg, sizeof msg, "Wear%s: after 20 passes at 10%%, 200 Hz at %.2f (want near 0.8), 8 kHz at %.2f (want near 0.3)",
                 rev ? ", backwards" : "", lo, hi);
        T(lo > 0.65 && lo < 0.84 && hi > 0.2 && hi < 0.33, msg);
        snprintf(msg, sizeof msg, "... nothing moved in time: %.4f and %.4f of a frame (want 0)",
                 (p1 - p0) / (2 * M_PI) * N / 200, (h1 - h0) / (2 * M_PI) * N / 8000);
        T(fabs(p1 - p0) / (2 * M_PI) * N / 200 < 0.3 && fabs(h1 - h0) / (2 * M_PI) * N / 8000 < 0.05, msg);
        /* flakes: 10 ms pieces well under the rest */
        int holes = 0;
        for (int k = 0; k < 100; k++) holes += mean_abs(b + 2 * k * 480, 480) < 0.8 * mean_abs(b, N);
        snprintf(msg, sizeof msg, "... flakes came off: %d of 100 pieces are holes (want some, not most)", holes);
        T(holes > 0 && holes < 50, msg);
        T(eng_undo_count(e, 0) == 1 && eng_undo(e, 0) == UNDO_DUB && !memcmp(t->buf, st, sizeof(float) * 2 * n), "... undo has the loop as it was");
        eng_free(e); free(e);
    }

    /* a low sine alone: what is written is as smooth as it was, at the seam and in the flakes */
    Engine *e = calloc(1, sizeof *e);
    eng_init(e, 2);
    for (int i = 0; i < n; i++) st[2 * i] = st[2 * i + 1] = (float)(0.5 * sin(2 * M_PI * 100 * i / N));
    eng_set_buffer(e, 0, st, n);
    Track *t = &e->trk[0];
    t->p[P_DECAY] = 0.5f; t->p[P_DECAY_MODE] = 2;
    eng_play_toggle(e, 0);
    blocks(e, 0, 5 * N / 512);
    float out[2 * 512], last = 0, step = 0;
    for (int i = 0; i < 6 * N / 512; i++) {
        float in[2 * 512] = { 0 };
        eng_push_input(e, in, 512); eng_ui_tick(e); eng_render(e, out, 512);
        for (int k = 0; k < 512; k++) { if (i || k) step = fmaxf(step, fabsf(out[2 * k] - last)); last = out[2 * k]; }
    }
    snprintf(msg, sizeof msg, "... no clicks: the most from one frame to the next %.4f (the sine's own 0.0065)", step);
    T(step > 0.001f && step < 0.0085f, msg);
    eng_free(e); free(e); free(st);
}

/* Loop decay: each pass scales the loop; only while overdubbing unless
 * Decay is Always; Always saves an undo step first; and with a little decay,
 * layer upon layer of the same part levels off instead of growing. */
static void test_decay(void)
{
    Engine *e = calloc(1, sizeof *e);
    eng_init(e, 2);
    int n = 4800 + CD_XFADE / 2;     /* plays 4800 frames (0.1 s) a pass */
    float *st = malloc(sizeof(float) * 2 * n);
    for (int i = 0; i < 2 * n; i++) st[i] = 0.5f;
    eng_set_buffer(e, 0, st, n);
    int ls, le; eng_loop_range(e, 0, &ls, &le);
    eng_play_toggle(e, 0);

    e->trk[0].p[P_DECAY] = 0.1f; e->trk[0].p[P_DECAY_MODE] = 0;
    blocks(e, 0, 100);
    T(fabs(mean_abs(e->trk[0].buf, n) - 0.5) < 1e-6, "Decay while overdubbing: just playing leaves the loop alone");
    eng_overdub_toggle(e, 0);
    blocks(e, 0, 47);                  /* 47 * 512 = 24064 frames: 5 passes and a bit */
    eng_overdub_toggle(e, 0);
    blocks(e, 0, 2);
    double m = mean_abs(e->trk[0].buf + 2 * ls, le - ls);
    char msg[120];
    snprintf(msg, sizeof msg, "10%% decay over 5 overdub passes: level %.3f (want 0.5 x 0.9^5 = 0.295)", m);
    T(m < 0.5 * pow(0.9, 4.5) && m > 0.5 * pow(0.9, 6), msg);
    while (eng_undo(e, 0)) {}
    T(fabs(mean_abs(e->trk[0].buf, n) - 0.5) < 1e-6, "undo takes back the decay");

    /* Always: fades while just playing, after saving an undo step */
    eng_set_buffer(e, 0, st, n); eng_play_toggle(e, 0);
    e->trk[0].p[P_DECAY] = 0.05f; e->trk[0].p[P_DECAY_MODE] = 1;
    blocks(e, 0, 94);                  /* ~10 passes */
    m = mean_abs(e->trk[0].buf + 2 * ls, le - ls);
    snprintf(msg, sizeof msg, "Decay always: 5%% a pass while playing, level %.3f after ~10 passes (want ~0.30)", m);
    T(m < 0.5 * pow(0.95, 9) && m > 0.5 * pow(0.95, 11), msg);
    T(eng_undo_count(e, 0) == 1 && eng_undo(e, 0) == UNDO_DUB && fabs(mean_abs(e->trk[0].buf, n) - 0.5) < 1e-6,
      "Decay always saved the loop first: undo brings it back");

    /* the same part layered over and over levels off at input / decay */
    for (int i = 0; i < 2 * n; i++) st[i] = 0;
    eng_set_buffer(e, 0, st, n); eng_play_toggle(e, 0);
    e->trk[0].p[P_DECAY] = 0.05f; e->trk[0].p[P_DECAY_MODE] = 0;
    blocks(e, 0, 20);
    eng_overdub_toggle(e, 0);
    blocks(e, 0.02f, 1000);            /* ~100 passes */
    m = mean_abs(e->trk[0].buf + 2 * ls, le - ls);
    snprintf(msg, sizeof msg, "100 layers with 5%% decay level off at %.3f (want 0.02 / 0.05 = 0.4, not 1.0+)", m);
    T(m > 0.37 && m < 0.41, msg);
    eng_overdub_toggle(e, 0);
    blocks(e, 0, 20);

    /* decay Off: layers add up, and past -2 dB round off smoothly (no hard clip) */
    eng_set_buffer(e, 0, st, n); eng_play_toggle(e, 0);
    e->trk[0].p[P_DECAY] = 0;
    blocks(e, 0, 20);
    eng_overdub_toggle(e, 0);
    blocks(e, 0.02f, 94);              /* ~10 passes: 0.2, still linear */
    m = mean_abs(e->trk[0].buf + 2 * ls, le - ls);
    snprintf(msg, sizeof msg, "decay Off: 10 layers add up to %.3f (want 0.2)", m);
    T(fabs(m - 0.2) < 0.025, msg);
    blocks(e, 0.02f, 1000);            /* 100 more: would be 2.2 */
    float top = 0;
    for (int i = 2 * ls; i < 2 * le; i++) if (fabsf(e->trk[0].buf[i]) > top) top = fabsf(e->trk[0].buf[i]);
    snprintf(msg, sizeof msg, "decay Off: 110 layers (2.2 if summed) settle below full scale, no hard clip (peak %.3f)", top);
    T(top < 0.95f && top > 0.85f, msg);
    eng_overdub_toggle(e, 0);
    free(st);
    eng_free(e); free(e);
}


/* one seamless pass of everything through the master FX (the mixdown) */
static float *bounce(Engine *e, int *n)
{
    Mixdown m;
    *n = eng_mix_begin(e, &m, 1 << 26);
    if (!*n) return NULL;
    float *b = malloc(sizeof(float) * 2 * (size_t)*n);
    eng_mix_render(e, &m, b, NULL, *n);
    eng_mix_end(&m);
    return b;
}

static double fake_t;
static double fake_now(void) { return fake_t; }

/* render blocks of silence; the MIDI clock (when bpm > 0) ticks at its
 * times with up to +-1 ms of jitter, as USB MIDI does */
static double tick_next, tick_iv;
static void clocked(Engine *e, int blocks, float *out_last)
{
    float in[512 * 2] = { 0 }, out[512 * 2];
    for (int k = 0; k < blocks; k++) {
        while (tick_iv > 0 && tick_next <= fake_t) {
            eng_midi_clock(e, 0xF8, tick_next + (rand() % 2001 - 1000) * 1e-6);
            tick_next += tick_iv;
        }
        eng_push_input(e, in, 512);
        eng_render(e, out, 512);
        fake_t += 512.0 / CD_SR;
    }
    if (out_last) memcpy(out_last, out, sizeof out);
}

static void fill_sine(float *st, int n, double hz, float amp)
{
    for (int i = 0; i < n; i++) st[2 * i] = st[2 * i + 1] = amp * (float)sin(2 * M_PI * hz * i / CD_SR);
}

/* Internal sync: the first loop is the bar; the next take waits for a bar
 * line, stops on one (rounded up, or back when pressed a little late), and
 * stays locked to the first. Rec wait off starts at once; a Free track is
 * any length. */
static void test_sync(void)
{
    Engine *e = calloc(1, sizeof *e);
    eng_init(e, 4);
    int bar = 24000;
    float *st = malloc(sizeof(float) * 2 * (bar + CD_XFADE));
    fill_sine(st, bar + CD_XFADE, 220, 0.3f);
    eng_set_buffer(e, 0, st, bar + CD_XFADE);
    T(fabs(e->tr.cyc - bar) < 1e-9 && e->trk[0].synced, "the first loop sets the bar (0.5 s)");
    eng_play_toggle(e, 0);
    float pk;
    run_silence(e, 5000, &pk);

    eng_rec_button(e, 1);
    run_silence(e, 512, &pk);
    T(e->trk[1].rec_state == ST_ARMED, "the next take waits for the bar");
    while (e->trk[1].rec_state == ST_ARMED) run_silence(e, 512, &pk);
    double ph0 = e->trk[1].phase0;
    int lag = (int)lround((e->tr.phase - ph0) * bar) - e->trk[1].rec_pos;
    char msg[160];
    snprintf(msg, sizeof msg, "it starts on the bar line (bar %.0f, %d frames off)", ph0, lag);
    T(ph0 == floor(ph0) && abs(lag) <= 1, msg);
    while (e->tr.phase - ph0 < 0.6) run_silence(e, 512, &pk);
    eng_rec_button(e, 1);
    while (e->trk[1].rec_state == ST_REC) run_silence(e, 512, &pk);
    int ls, le; eng_loop_range(e, 1, &ls, &le);
    snprintf(msg, sizeof msg, "stopped at 0.6 bar: rounds up to 1 bar (%d frames)", le - ls);
    T(eng_track_synced(e, 1) && e->trk[1].cycles == 1 && abs(le - ls - bar) <= 1, msg);

    /* pressed 0.03 bar late: ends on the bar just gone */
    eng_rec_button(e, 2);
    while (e->trk[2].rec_state != ST_REC) run_silence(e, 512, &pk);
    ph0 = e->trk[2].phase0;
    while (e->tr.phase - ph0 < 2.03) run_silence(e, 64, &pk);
    eng_rec_button(e, 2);
    run_silence(e, 512, &pk);
    eng_loop_range(e, 2, &ls, &le);
    snprintf(msg, sizeof msg, "stopped 0.03 bar late: 2 bars, at once (%d frames)", le - ls);
    T(e->trk[2].rec_state == ST_IDLE && e->trk[2].cycles == 2 && abs(le - ls - 2 * bar) <= 2, msg);

    /* many bars on, the takes still play together */
    run_silence(e, 20 * bar, &pk);
    double d1 = fmod(e->trk[1].pos - e->trk[0].pos + bar, bar);
    double d2 = fmod(e->trk[2].pos - e->trk[0].pos + 2.0 * bar, (double)bar);
    if (d1 > bar / 2) d1 -= bar;
    if (d2 > bar / 2) d2 -= bar;
    snprintf(msg, sizeof msg, "20 bars on, tracks 2 and 3 are in step with track 1 (%.2f, %.2f frames)", d1, d2);
    T(fabs(d1) < 1 && fabs(d2) < 1, msg);

    /* pitched, a synced track plays free; back at 0 it rejoins the beat without a click */
    fill_sine(st, bar + CD_XFADE, 220, 0.3f);
    e->trk[1].p[P_PITCH] = 7;
    run_silence(e, bar, &pk);
    e->trk[1].p[P_PITCH] = 0;
    float in[512 * 2] = { 0 }, out[512 * 2], prev[2] = { 0, 0 }, worst = 0;
    eng_push_input(e, in, 512); eng_render(e, out, 512); prev[0] = out[1022]; prev[1] = out[1023];
    for (int k = 0; k < 20; k++) { eng_push_input(e, in, 512); eng_render(e, out, 512); float m = max_step(out, 512, prev); if (m > worst) worst = m; }
    d1 = fmod(e->trk[1].pos - e->trk[0].pos + bar, bar); if (d1 > bar / 2) d1 -= bar;
    snprintf(msg, sizeof msg, "pitch back to 0: in step again (%.2f frames), crossfaded (max step %.3f)", d1, worst);
    T(fabs(d1) < 1 && worst < 0.12f, msg);

    /* the window moved while playing: crossfaded, not a click */
    e->trk[1].p[P_MUTE] = 1; e->trk[2].p[P_MUTE] = 1;
    run_silence(e, 4096, &pk);
    eng_push_input(e, in, 512); eng_render(e, out, 512); prev[0] = out[1022]; prev[1] = out[1023];
    e->trk[0].p[P_LOOP_START] = 0.37f; e->trk[0].p[P_LOOP_END] = 0.62f;
    worst = 0;
    for (int k = 0; k < 20; k++) { eng_push_input(e, in, 512); eng_render(e, out, 512); float m = max_step(out, 512, prev); if (m > worst) worst = m; }
    snprintf(msg, sizeof msg, "moving the window while it plays doesn't click (max step %.3f)", worst);
    T(worst < 0.03f, msg);
    eng_loop_range(e, 0, &ls, &le);
    T(e->trk[0].pos_i >= ls && e->trk[0].pos_i < le, "the playhead is inside the new window");
    e->trk[0].p[P_LOOP_START] = 0; e->trk[0].p[P_LOOP_END] = 1;
    e->trk[1].p[P_MUTE] = 0; e->trk[2].p[P_MUTE] = 0;

    /* Rec wait off: starts straight away */
    e->p[P_REC_WAIT] = 0;
    eng_rec_button(e, 3);
    run_silence(e, 512, &pk);
    T(e->trk[3].rec_state == ST_REC && e->trk[3].phase0 != floor(e->trk[3].phase0), "Rec wait off: starts at once, mid-bar");
    eng_rec_button(e, 3);
    while (e->trk[3].rec_state == ST_REC) run_silence(e, 512, &pk);
    T(eng_track_synced(e, 3) && e->trk[3].cycles >= 0.25, "...and still ends on a whole length");
    e->p[P_REC_WAIT] = 1;

    /* Free: any length, not snapped */
    eng_erase(e, 3); run_silence(e, 2048, &pk);
    e->trk[3].p[P_SYNC] = SYNC_FREE;
    eng_rec_button(e, 3);
    run_silence(e, 512, &pk);
    T(e->trk[3].rec_state == ST_REC, "a Free track records at once");
    run_silence(e, 7 * 1024, &pk);
    eng_rec_button(e, 3);
    run_silence(e, 512, &pk);
    T(!eng_track_synced(e, 3) && e->trk[3].len > 0 && e->trk[3].len % bar != 0, "a Free take keeps its own length");

    /* pan: hard left leaves the right side silent */
    for (int k = 1; k < CD_TRACKS; k++) e->trk[k].p[P_MUTE] = 1;
    e->trk[0].p[P_PAN] = -1;
    run_silence(e, 4096, &pk);
    float lmax = 0, rmax = 0;
    for (int k = 0; k < 20; k++) {
        eng_push_input(e, in, 512); eng_render(e, out, 512);
        for (int i = 0; i < 512; i++) { lmax = fmaxf(lmax, fabsf(out[2 * i])); rmax = fmaxf(rmax, fabsf(out[2 * i + 1])); }
    }
    snprintf(msg, sizeof msg, "pan hard left: left %.3f, right %.4f", lmax, rmax);
    T(lmax > 0.25f && rmax < 1e-3f, msg);
    e->trk[0].p[P_PAN] = 0;
    run_silence(e, 4096, &pk);
    lmax = rmax = 0;
    for (int k = 0; k < 20; k++) {
        eng_push_input(e, in, 512); eng_render(e, out, 512);
        for (int i = 0; i < 512; i++) { lmax = fmaxf(lmax, fabsf(out[2 * i])); rmax = fmaxf(rmax, fabsf(out[2 * i + 1])); }
    }
    snprintf(msg, sizeof msg, "pan center: both sides at the track's volume (%.3f / %.3f)", lmax, rmax);
    T(fabsf(lmax - rmax) < 1e-3f && fabsf(lmax - 0.3f * 0.9f) < 0.01f, msg);
    free(st);
    eng_free(e); free(e);
}

/* Mixdown: as long as what the synced tracks repeat in (1 and 3 bars -> 3),
 * every track as its own file (a muted one too), and the mix is their sum */
static void test_mixdown(void)
{
    Engine *e = calloc(1, sizeof *e);
    eng_init(e, 4);
    int bar = 12000;
    float *st = malloc(sizeof(float) * 2 * (3 * bar + CD_XFADE));
    fill_sine(st, bar + CD_XFADE, 300, 0.2f);
    eng_set_buffer(e, 0, st, bar + CD_XFADE);
    fill_sine(st, 3 * bar + CD_XFADE, 450, 0.2f);
    eng_set_buffer(e, 1, st, 3 * bar + CD_XFADE);
    e->trk[2].p[P_SYNC] = SYNC_FREE;
    fill_sine(st, 7000, 600, 0.2f);
    eng_set_buffer(e, 2, st, 7000);
    T(eng_track_synced(e, 1) && e->trk[1].cycles == 3 && !eng_track_synced(e, 2), "a 3-bar file loads as 3 bars; Free stays free");
    /* a file that is whole bars already (a saved mix) loads exactly, no varispeed */
    fill_sine(st, 2 * bar, 500, 0.2f);
    eng_set_buffer(e, 3, st, 2 * bar);
    int ls, le; eng_loop_range(e, 3, &ls, &le);
    T(e->trk[3].cycles == 2 && le - ls == 2 * bar && e->trk[3].cyc_rec == bar, "a whole-bars file loads at exactly its length");
    eng_clear(e, 3);
    e->trk[1].p[P_MUTE] = 1;
    e->trk[0].p[P_PAN] = 1;
    Mixdown m;
    int n = eng_mix_begin(e, &m, 1 << 26);
    char msg[120]; snprintf(msg, sizeof msg, "mix of 1 + 3 bars is 3 bars (%d frames)", n);
    T(n == 3 * bar, msg);
    float *mix = malloc(sizeof(float) * 2 * n), *stems[CD_TRACKS] = { 0 };
    for (int k = 0; k < 3; k++) stems[k] = malloc(sizeof(float) * 2 * n);
    eng_mix_render(e, &m, mix, stems, n);
    eng_mix_end(&m);
    double err = 0, s1 = 0, l0 = 0;
    for (int i = 0; i < n; i++)
        for (int c = 0; c < 2; c++) err = fmax(err, fabs(mix[2 * i + c] - (stems[0][2 * i + c] + stems[2][2 * i + c])));
    for (int i = 0; i < 2 * n; i++) s1 = fmax(s1, fabs(stems[1][i]));
    for (int i = 0; i < n; i++) l0 = fmax(l0, fabs(stems[0][2 * i]));
    T(err < 1e-6, "the mix is the sum of the unmuted tracks (FX off)");
    T(s1 > 0.1, "a muted track still gets its own file");
    T(l0 < 1e-6, "tracks are saved with their pan (hard right: nothing on the left)");
    for (int k = 0; k < 3; k++) free(stems[k]);
    free(mix); free(st);
    eng_free(e); free(e);
}

/* MIDI clock: the transport finds the tempo, starts on Start (a take armed
 * before it starts on bar 1), follows tempo changes, stops on Stop */
static void test_midi_clock(void)
{
    Engine *e = calloc(1, sizeof *e);
    eng_init(e, 8);
    e->now = fake_now; fake_t = 100.0; e->lat_frames = 0;
    e->p[P_CLOCK] = CLOCK_MIDI;
    srand(7);
    float out[1024];
    eng_rec_button(e, 0);
    clocked(e, 40, NULL);
    T(e->trk[0].rec_state == ST_ARMED && !e->tr.running, "no clock: a synced take waits");
    double start = fake_t;
    char msg[160];
    eng_midi_clock(e, 0xFA, start);
    tick_iv = 60.0 / (120 * CD_PPQ); tick_next = start + 0.001;
    clocked(e, 10, NULL);   /* ~100 ms: a few ticks to find the tempo */
    T(e->trk[0].rec_state == ST_REC && e->trk[0].phase0 == 0 && e->tr.phase < 0.06, "Start: the armed take starts on bar 1");
    clocked(e, 200, NULL);
    snprintf(msg, sizeof msg, "tempo %.2f BPM (120), bar %.0f frames (96000)", e->tr.bpm, e->tr.cyc);
    T(e->tr.running && fabs(e->tr.bpm - 120) < 0.3 && fabs(e->tr.cyc - 96000) < 300, msg);
    /* how far the transport is from the clock (ticks since Start / 96) */
    double worst = 0;
    for (int k = 0; k < 400; k++) {
        clocked(e, 1, NULL);
        double truth = (fake_t - 512.0 / CD_SR - (start + 0.001)) / (tick_iv * 96);
        double err = fabs(e->tr.phase - 512.0 / 96000 - truth) * 2000;   /* ms */
        if (err > worst) worst = err;
    }
    snprintf(msg, sizeof msg, "the transport stays within %.2f ms of the clock (jitter +-1 ms)", worst);
    T(worst < 4, msg);
    eng_rec_button(e, 0);
    while (e->trk[0].rec_state == ST_REC) clocked(e, 1, NULL);
    int ls, le; eng_loop_range(e, 0, &ls, &le);
    snprintf(msg, sizeof msg, "the take is %.0f bars long, %.3f%% off that at the clock's tempo", e->trk[0].cycles,
             fabs(le - ls - 96000 * e->trk[0].cycles) / (960 * e->trk[0].cycles));
    T(e->trk[0].cycles >= 2 && fabs(le - ls - 96000 * e->trk[0].cycles) < 0.003 * 96000 * e->trk[0].cycles, msg);

    /* tempo up to 125: the loop speeds up with it */
    tick_iv = 60.0 / (125 * CD_PPQ);
    clocked(e, 600, NULL);
    double sp = e->trk[0].cyc_rec * e->tr.rate;
    snprintf(msg, sizeof msg, "the clock speeds up to 125: tempo %.2f, loop speed x%.4f (want x1.0417)", e->tr.bpm, sp);
    T(fabs(e->tr.bpm - 125) < 0.3 && fabs(sp - 125.0 / 120) < 0.004, msg);

    /* Stop: it fades out and holds; Start again: from bar 1 */
    eng_midi_clock(e, 0xFC, fake_t);
    clocked(e, 20, out);
    float pk = 0; for (int i = 0; i < 1024; i++) pk = fmaxf(pk, fabsf(out[i]));
    T(!e->tr.running && pk < 1e-6f, "Stop: the transport stops, the loop goes quiet");
    eng_midi_clock(e, 0xFA, fake_t); tick_next = fake_t + 0.001;
    clocked(e, 3, NULL);
    snprintf(msg, sizeof msg, "Start again: running from bar 1 (phase %.4f)", e->tr.phase);
    T(e->tr.running && e->tr.phase >= 0 && e->tr.phase < 0.02, msg);

    /* IN DIV 1/2: the loops at half the clock's tempo (125 -> 62.5), a bar twice as long */
    e->p[P_IN_DIV] = 2;
    clocked(e, 300, NULL);
    snprintf(msg, sizeof msg, "IN DIV 1/2: tempo %.2f (62.5), bar %.0f frames (184320)", e->tr.bpm, e->tr.cyc);
    T(e->tr.running && fabs(e->tr.bpm - 62.5) < 0.2 && fabs(e->tr.cyc - 184320) < 600, msg);
    tick_iv = 0;
    eng_free(e); free(e);
}

/* The USB link and the clock out: a leading Brick's positions hold the
 * transport within a fraction of a millisecond at any tempo; Auto follows
 * them (or a clock) while they come, else the first loop; Start / Stop can
 * be ignored; the clock out sends 24 ticks a beat, Start or song position
 * and Continue, and Stop; the link's USB plumbing */
static void test_link_sync(void)
{
    char msg[200];
    static const double tempos[] = { 137.37, 200.0, 224.5, 250.0 };
    double worst_ms[4];
    int all_follow = 1, exact = 1;
    for (int k = 0; k < 4; k++) {
        Engine *e = calloc(1, sizeof *e);
        eng_init(e, 8);
        e->now = fake_now; fake_t = 200.0; e->lat_frames = 0;
        e->p[P_CLOCK] = CLOCK_AUTO;
        double bpm = tempos[k], ts0 = fake_t, next_send = fake_t, lead0 = 37.25, worst = 0;
        float in[512 * 2] = { 0 }, out[512 * 2];
        srand(11);
        for (int b = 0; b < 800; b++) {   /* ~8.5 s */
            double t0 = fake_t, t1 = fake_t + 512.0 / CD_SR;
            /* the leader sends every 20 ms; each arrives 0.15 to 0.45 ms later, at random */
            while (next_send < t1) {
                double arrive = next_send + 0.00015 + (rand() % 301) * 1e-6;
                double lead = lead0 + (next_send - ts0) * bpm / 15.0;
                if (arrive < t1) eng_link_pos(e, lead, bpm, 1, arrive);
                next_send += 0.02;
            }
            eng_push_input(e, in, 512);
            eng_render(e, out, 512);
            fake_t = t1;
            (void)t0;
            if (b > 300) {   /* settled: the transport against the leader's sound at the block's end */
                double truth = (lead0 + (t1 - ts0) * bpm / 15.0) / 16.0;
                double err = fabs(e->tr.phase - truth) * (60.0 / bpm * 4) * 1000;
                if (err > worst) worst = err;
            }
        }
        worst_ms[k] = worst;
        all_follow &= e->tr.following && e->tr.linked;
        exact &= fabs(e->tr.bpm - bpm) < 0.001;
        if (k == 3) {
            /* the leader goes quiet: after half a second Auto is back on the first loop */
            for (int b = 0; b < 60; b++) { eng_push_input(e, in, 512); eng_render(e, out, 512); fake_t += 512.0 / CD_SR; }
            T(!e->tr.following, "link: Auto goes back to the first loop when the leader goes quiet");
        }
        eng_free(e); free(e);
    }
    snprintf(msg, sizeof msg, "link: the transport within %.3f / %.3f / %.3f / %.3f ms of the leader's sound at "
             "137.37 / 200 / 224.5 / 250 BPM, its exact tempo, messages up to 0.45 ms late",
             worst_ms[0], worst_ms[1], worst_ms[2], worst_ms[3]);
    T(all_follow && exact && worst_ms[0] < 0.25 && worst_ms[1] < 0.25 && worst_ms[2] < 0.25 && worst_ms[3] < 0.25, msg);

    /* Start / Stop ignored: the clock alone runs the transport, Stop doesn't stop it */
    {
        Engine *e = calloc(1, sizeof *e);
        eng_init(e, 8);
        e->now = fake_now; fake_t = 300.0; e->lat_frames = 0;
        e->p[P_CLOCK] = CLOCK_MIDI; e->p[P_CLOCK_START] = START_IGNORE;
        eng_midi_clock(e, 0xFC, fake_t);
        tick_iv = 60.0 / (120 * CD_PPQ); tick_next = fake_t + 0.001;
        clocked(e, 60, NULL);
        int runs = e->tr.running;
        eng_midi_clock(e, 0xFC, fake_t);
        clocked(e, 20, NULL);
        T(runs && e->tr.running, "Start/Stop ignored: the clock runs the transport, Stop passes by");
        tick_iv = 0;
        eng_free(e); free(e);
    }

    /* Auto with nothing coming: the first loop leads, and eng_heard says where its sound is */
    {
        Engine *e = calloc(1, sizeof *e);
        eng_init(e, 8);
        e->now = fake_now; fake_t = 400.0; e->lat_frames = 0;
        e->p[P_CLOCK] = CLOCK_AUTO;
        e->tr.cyc = 2.0 * CD_SR; e->tr.phase = 0; e->tr.running = 1;   /* a 2 s bar from a first loop */
        float in[512 * 2] = { 0 }, out[512 * 2];
        for (int b = 0; b < 10; b++) { eng_push_input(e, in, 512); eng_render(e, out, 512); fake_t += 512.0 / CD_SR; }
        double pos, bpm; int run, fol;
        int ok = eng_heard(e, fake_t, &pos, &bpm, &run, &fol);
        snprintf(msg, sizeof msg, "Auto with no clock: leads from the first loop (%.1f BPM, %.3f 16ths heard)", bpm, pos);
        T(ok && run && !fol && fabs(bpm - 120) < 0.01 && fabs(pos - (fake_t - 400.0) * 8) < 0.1, msg);
        eng_free(e); free(e);
    }

    /* the clock out: 4 s at 120 BPM from the top, then started mid-bar, then stopped */
    {
        MidiClockOut co = { 0 };
        uint8_t out[32];
        int ticks = 0, starts = 0, first_start = -1, k0 = 0;
        for (int ms = 0; ms <= 4000; ms++) {
            double pos = ms * 0.001 * 120 / 15.0;
            int n = cm_clock_out(&co, pos, 1, 1, out, sizeof out);
            for (int i = 0; i < n; i++) {
                if (out[i] == 0xFA) { starts++; if (first_start < 0) first_start = k0; }
                ticks += out[i] == 0xF8;
                k0++;
            }
        }
        int n = cm_clock_out(&co, 32.0, 0, 1, out, sizeof out);
        int stops = n == 1 && out[0] == 0xFC;
        snprintf(msg, sizeof msg, "clock out: Start first, %d ticks in 4 s at 120 BPM (want 192), Stop", ticks);
        T(starts == 1 && first_start == 0 && ticks == 192 && stops, msg);
        memset(&co, 0, sizeof co);
        n = cm_clock_out(&co, 5.3, 1, 1, out, sizeof out);
        int spp = n == 3 && out[0] == 0xF2 && out[1] == 6 && out[2] == 0;
        int early = cm_clock_out(&co, 5.9, 1, 1, out, sizeof out) == 0;
        n = cm_clock_out(&co, 6.01, 1, 1, out, sizeof out);
        int cont = n >= 1 && out[0] == 0xFB;
        n = cm_clock_out(&co, 6.2, 1, 1, out, sizeof out);
        T(spp && early && cont && n == 1 && out[0] == 0xF8, "clock out: started mid-bar, song position 6, Continue on the 16th, then ticks");
        /* START OUT off: the ticks alone, mid-bar too, and nothing when it stops */
        memset(&co, 0, sizeof co);
        int other = 0; ticks = 0;
        for (int ms = 0; ms <= 1000; ms++) {
            n = cm_clock_out(&co, 5.3 + ms * 0.001 * 120 / 15.0, 1, 0, out, sizeof out);
            for (int i = 0; i < n; i++) { ticks += out[i] == 0xF8; other += out[i] != 0xF8; }
        }
        n = cm_clock_out(&co, 40.0, 0, 0, out, sizeof out);
        snprintf(msg, sizeof msg, "clock out without Start/Stop: %d ticks in 1 s (want 48), no Start, Continue, song position or Stop", ticks);
        T(ticks >= 47 && ticks <= 48 && !other && n == 0, msg);
    }

    /* the follower's USB descriptors, and the leader finding a linked Brick in a
     * stand-in sysfs, not a mass-storage gadget with the same ids */
    {
        uint8_t d[256];
        int dn = link_descriptors(d, sizeof d);
        T(dn == 52 && d[0] == 3 && d[25] == 0xff && d[26] == LINK_SUBCLASS && d[27] == LINK_PROTOCOL && d[31] == 1 &&
          d[32] == 2 && d[49] == 0 && d[50] == 2 && link_strings(d, sizeof d) > 16,
          "link: the FunctionFS descriptors (vendor interface, one bulk OUT endpoint)");
        char fs[] = "build/fakeusb-XXXXXX";
        if (!mkdtemp(fs)) { T(0, "link: a stand-in sysfs"); return; }
        const char *const tree[][2] = {
            { "1-1.3/idVendor", "1d6b" }, { "1-1.3/idProduct", "0104" }, { "1-1.3/busnum", "1" }, { "1-1.3/devnum", "5" },
            { "1-1.3/1-1.3:1.0/bInterfaceClass", "ff" }, { "1-1.3/1-1.3:1.0/bInterfaceSubClass", "42" },
            { "1-1.3/1-1.3:1.0/bInterfaceProtocol", "4c" }, { "1-1.3/1-1.3:1.0/ep_02/direction", "out" },
            { "1-1.3/1-1.3:1.0/ep_02/type", "Bulk" }, { "1-1.3/1-1.3:1.0/ep_02/bEndpointAddress", "02" },
            { "1-1.4/idVendor", "1d6b" }, { "1-1.4/idProduct", "0104" }, { "1-1.4/busnum", "1" }, { "1-1.4/devnum", "6" },
            { "1-1.4/1-1.4:1.0/bInterfaceClass", "08" },
        };
        char fp[600];
        for (size_t k = 0; k < sizeof tree / sizeof tree[0]; k++) {
            snprintf(fp, sizeof fp, "%s/%s", fs, tree[k][0]);
            for (char *c = fp + strlen(fs) + 1; *c; c++)
                if (*c == '/') { *c = 0; mkdir(fp, 0755); *c = '/'; }
            FILE *f = fopen(fp, "w");
            if (f) { fprintf(f, "%s\n", tree[k][1]); fclose(f); }
        }
        LinkDev ld[4];
        int found = link_find(fs, ld, 4);
        T(found == 1 && ld[0].bus == 1 && ld[0].dev == 5 && ld[0].ep == 2,
          "link: a linked Brick found on the hub, the mass-storage gadget with its ids passed over");
    }
}

/* a stand-in for the TrimUI's sound cards: brickio's midi.c looks in /dev/snd and /proc/asound, which are this folder
 * while it's set (the Makefile links glob, open and fopen through these) */
static const char *fake_snd;
int __real_glob(const char *pat, int flags, int (*err)(const char *, int), glob_t *g);
int __real_open(const char *path, int flags, ...);
FILE *__real_fopen(const char *path, const char *mode);
static const char *moved(const char *path, char *buf, size_t n)
{
    static const char *const from[] = { "/dev/snd/", "/proc/asound/" };
    for (int i = 0; i < 2 && fake_snd; i++)
        if (!strncmp(path, from[i], strlen(from[i]))) { snprintf(buf, n, "%s/%s", fake_snd, path + strlen(from[i])); return buf; }
    return path;
}
int __wrap_glob(const char *pat, int flags, int (*err)(const char *, int), glob_t *g)
{
    char b[300];
    const char *p = moved(pat, b, sizeof b);
    int rc = __real_glob(p, flags, err, g);
    for (size_t i = 0; !rc && p != pat && i < g->gl_pathc; i++) {   /* the names as the TrimUI has them */
        char dev[300];
        snprintf(dev, sizeof dev, "/dev/snd%s", strrchr(g->gl_pathv[i], '/'));
        free(g->gl_pathv[i]);
        g->gl_pathv[i] = strdup(dev);
    }
    return rc;
}
int __wrap_open(const char *path, int flags, ...)
{
    char b[300];
    va_list ap; va_start(ap, flags);
    int mode = flags & O_CREAT ? va_arg(ap, int) : 0;
    va_end(ap);
    return __real_open(moved(path, b, sizeof b), flags, mode);
}
FILE *__wrap_fopen(const char *path, const char *mode) { char b[300]; return __real_fopen(moved(path, b, sizeof b), mode); }

/* the reader has the ports open (their names say so) within a few seconds, or has let them go */
static int port_is(const char *want)
{
    char names[64] = "";
    for (int i = 0; i < 300; i++, usleep(10000)) { cm_devices(names, sizeof names); if (!strcmp(names, want)) return 1; }
    return 0;
}

/* the events the engine has been sent since the last call: how many of msg, and the last one */
static int engine_got(Engine *e, uint8_t msg, ClockEv *last, uint32_t *from)
{
    int n = 0;
    uint32_t w = __atomic_load_n(&e->ev_w, __ATOMIC_ACQUIRE);
    for (; *from != w; ++*from) {
        const ClockEv *ev = &e->evq[*from & (CD_EVQ - 1)];
        if (ev->msg == msg) n++, *last = *ev;
    }
    return n;
}

/* the ports through brickio's reader: what the UI and the engine get of it, the clock sent, and USB MIDI: OFF for one
 * interface (its port let go and not opened again, and taken back when it's on) */
static void test_midi_ports(void)
{
    char dir[] = "build/fakesnd-XXXXXX", p[2][100], cmd[600];
    if (!mkdtemp(dir)) { T(0, "MIDI: a stand-in sound card"); return; }
    /* two cards: one to leave alone, one not */
    snprintf(cmd, sizeof cmd, "cd %s && mkdir card91 card92 && echo 368e:0018 > card91/usbid && echo 0582:012a > card92/usbid && "
             "echo BLUEBOX > card91/id && echo KEYS > card92/id", dir);
    int fd[2] = { -1, -1 };
    int ok = system(cmd) == 0;
    for (int i = 0; i < 2; i++) {
        snprintf(p[i], sizeof p[i], "%s/midiC%dD0", dir, 91 + i);
        ok = ok && mkfifo(p[i], 0600) == 0 && (fd[i] = open(p[i], O_RDWR | O_NONBLOCK)) >= 0;
    }
    setenv("CONDUIT_LINK", "0", 1);
    fake_snd = dir;
    static Engine e;   /* (only its clock is touched) */
    midi_ignore("368E:0018", 1);   /* before the start, as audio.txt is read */
    ok = ok && cm_start(&e) == 0;
    T(ok && port_is("KEYS"), "USB MIDI off, as audio.txt has it: that interface isn't opened, the other is");
    midi_ignore("368e:0018", 0);
    T(ok && port_is("KEYS, BLUEBOX"), "USB MIDI on again: its port is opened");

    /* running status, a clock tick inside a message, a SysEx and a song position passed by, the link's position */
    uint8_t bytes[64] = { 0x90, 60, 100, 62, 0, 0xB0, 7, 0xF8, 64, 0xE0, 0x00, 0x40,
                          0xF0, 1, 2, 3, 0xF7, 0x80, 60, 5, 0xC0, 9, 0xF2, 1, 2, 0xFA, 0xFE, 0xB1, 10, 127 };
    int len = 30;
    len += linkpos_encode(bytes + len, (int)sizeof bytes - len, 123.456, 174.321, 1);
    bytes[len++] = 0xB0, bytes[len++] = 8, bytes[len++] = 99;
    uint32_t seen = e.ev_w;
    double t0 = eng_clock();
    ok = ok && write(fd[0], bytes, (size_t)len) == len;
    MidiMsg got[16]; int n = 0;
    for (int i = 0; i < 200 && n < 7; i++, usleep(5000)) while (n < 16 && cm_poll(&got[n])) n++;
    usleep(20000);
    while (n < 16 && cm_poll(&got[n])) n++;
    T(ok && n == 7, "MIDI: 7 messages for the UI; the clock, a program change and a SysEx aren't among them");
    T(got[0].type == MM_NOTE && got[0].num == 60 && got[0].val == 100, "MIDI: note on");
    T(got[1].type == MM_NOTE_OFF && got[1].num == 62, "MIDI: running status, velocity 0 is note off");
    T(got[2].type == MM_CC && got[2].num == 7 && got[2].val == 64, "MIDI: a clock tick inside a CC doesn't break it");
    T(got[3].type == MM_PB && got[3].num == 0 && got[3].val == 8192, "MIDI: pitch bend centre = 8192");
    T(got[4].type == MM_NOTE_OFF && got[4].num == 60, "MIDI: note off, after a SysEx");
    T(got[5].type == MM_CC && got[5].ch == 1 && got[5].num == 10 && got[5].val == 127, "MIDI: song position skipped, channel 2 CC");
    T(got[6].type == MM_CC && got[6].num == 8 && got[6].val == 99, "MIDI: a CC after the link's position");
    ClockEv ev = { 0 }; uint32_t a = seen, b = seen, c = seen;
    int ticks = engine_got(&e, 0xF8, &ev, &a), starts = engine_got(&e, 0xFA, &ev, &b);
    double late = ev.t - t0;
    int link = engine_got(&e, 0xF0, &ev, &c);
    T(ticks == 1 && starts == 1 && late >= 0 && late < 1.0 && e.ev_w - seen == 3, "MIDI: the tick and Start reach the engine, with when they came");
    T(link == 1 && fabs(ev.pos - 123.456) < 1e-4 && fabs(ev.bpm - 174.321) < 1e-3, "link: a leader's position message reaches the engine");

    midi_ignore("368e:0018", 1);
    int gone = port_is("KEYS");
    usleep(2300000);   /* past the next look for devices */
    T(ok && gone && port_is("KEYS"), "USB MIDI off: its port is let go and stays so, the other is kept");

    midi_ignore("0582:012a", 1);
    T(ok && port_is(""), "USB MIDI off for both: no port left");
    cm_stop();
    midi_ignore("368e:0018", 0), midi_ignore("0582:012a", 0);
    fake_snd = NULL;
    unsetenv("CONDUIT_LINK");
    for (int i = 0; i < 2; i++) if (fd[i] >= 0) close(fd[i]);

    /* the clock sent: a pseudo-terminal is a port whose two ways are apart, as a real one's are */
    int pt = posix_openpt(O_RDWR | O_NOCTTY | O_NONBLOCK);
    ok = pt >= 0 && grantpt(pt) == 0 && unlockpt(pt) == 0;
    int keep = ok ? open(ptsname(pt), O_RDWR | O_NOCTTY) : -1;
    struct termios tio;
    ok = keep >= 0 && tcgetattr(keep, &tio) == 0;
    if (ok) cfmakeraw(&tio), ok = tcsetattr(keep, TCSANOW, &tio) == 0;
    static Engine o;
    o.p[P_CLOCK_OUT] = 1, o.p[P_START_OUT] = 1, o.p[P_OUT_DIV] = CLKDIV_X1;
    o.tr.snap_beats = 4, o.tr.snap_run = 1, o.tr.snap_rate = 0.25;   /* a bar in 4 s: 60 BPM, 24 ticks a second */
    if (ok) setenv("CONDUIT_MIDI_DEV", ptsname(pt), 1);
    setenv("CONDUIT_LINK", "0", 1);
    ok = ok && cm_start(&o) == 0;
    for (int i = 0; ok && i < 300 && !midi_count(); i++) usleep(10000);
    double st = eng_clock();
    o.tr.snap_t = st;
    __atomic_store_n(&o.tr.snap_seq, 2, __ATOMIC_RELEASE);
    int first = -1, f8 = 0, stops = 0, others = 0;
    for (int phase = 0; phase < 2; phase++) {
        if (phase) cm_stop();
        for (int i = 0; ok && i < (phase ? 1 : 100); i++) {
            uint8_t in[256];
            if (!phase) usleep(10000);
            ssize_t r = read(pt, in, sizeof in);
            for (ssize_t k = 0; k < r; k++) {
                if (first < 0) first = in[k];
                f8 += in[k] == 0xF8, stops += in[k] == 0xFC, others += in[k] != 0xF8 && in[k] != 0xFC && in[k] != 0xFA;
            }
        }
    }
    double ran = eng_clock() - st;
    snprintf(cmd, sizeof cmd, "MIDI clock out of a port: Start first, %d ticks in %.2f s at 60 BPM (want %.0f), Stop as it closes", f8, ran, ran * 24);
    T(ok && first == 0xFA && fabs(f8 - ran * 24) <= 2 && stops == 1 && !others, cmd);
    unsetenv("CONDUIT_MIDI_DEV"), unsetenv("CONDUIT_LINK");
    if (keep >= 0) close(keep);
    if (pt >= 0) close(pt);
}

/* FX send: 0 keeps a track dry (past the FX), 1 puts it all through, and
 * between them it's a blend; the mixdown does the same */
static void test_fx_send(void)
{
    Engine *e = calloc(1, sizeof *e);
    eng_init(e, 2);
    int n = 24000 + CD_XFADE;
    float *st = malloc(sizeof(float) * 2 * n);
    fill_sine(st, n, 3000, 0.5f);
    eng_set_buffer(e, 0, st, n);
    e->p[P_FILT_MODE] = 1; e->p[P_CUTOFF] = 0.1f; e->p[P_RESO] = 0;   /* low-pass ~40 Hz: kills 3 kHz */
    eng_play_toggle(e, 0);
    float pk, lev[3];
    float sends[3] = { 1.f, 0.f, 0.5f };
    for (int k = 0; k < 3; k++) {
        e->trk[0].p[P_FX_SEND] = sends[k];
        run_silence(e, 8192, &pk);
        run_silence(e, 8192, &pk);
        lev[k] = pk;
    }
    char msg[160];
    snprintf(msg, sizeof msg, "FX send 100%%: through the low-pass (%.3f); off: dry (%.3f); 50%%: half (%.3f)", lev[0], lev[1], lev[2]);
    T(lev[0] < 0.02f && fabsf(lev[1] - 0.45f) < 0.01f && fabsf(lev[2] - 0.225f) < 0.02f, msg);
    int m; float *b;
    e->trk[0].p[P_FX_SEND] = 0;
    b = bounce(e, &m);
    float top = 0; for (int i = 0; b && i < 2 * m; i++) top = fmaxf(top, fabsf(b[i]));
    free(b);
    e->trk[0].p[P_FX_SEND] = 1;
    b = bounce(e, &m);
    float top1 = 0; for (int i = 0; b && i < 2 * m; i++) top1 = fmaxf(top1, fabsf(b[i]));
    free(b);
    snprintf(msg, sizeof msg, "the saved mix follows the send too (dry %.3f, through the FX %.3f)", top, top1);
    T(fabsf(top - 0.45f) < 0.01f && top1 < 0.02f, msg);
    free(st);
    eng_free(e); free(e);
}

/* The live input through the reverb: heard with the monitor off, the take
 * dry by default; with Record live input: With the live FX, the reverb is
 * in the take (and heard once, not twice) */
static void live_burst(Engine *e, float *tail_out, float *dry_out)
{
    float in[512 * 2], out[512 * 2];
    double ph = 0;
    *tail_out = 0; *dry_out = 0;
    for (int b = 0; b < 60; b++) {          /* 0.25 s of 440 Hz, then 0.4 s of silence */
        for (int i = 0; i < 512; i++) {
            float s = b < 24 ? 0.4f * (float)sin(ph) : 0.f; ph += 2 * M_PI * 440 / CD_SR;
            in[2 * i] = s; in[2 * i + 1] = s;
        }
        eng_push_input(e, in, 512);
        eng_render(e, out, 512);
        float pk = 0; for (int i = 0; i < 1024; i++) pk = fmaxf(pk, fabsf(out[i]));
        if (b >= 12 && b < 20 && pk > *dry_out) *dry_out = pk;
        if (b >= 36 && pk > *tail_out) *tail_out = pk;
    }
}

static void test_live_fx(void)
{
    char msg[200];
    for (int mode = 0; mode < 2; mode++) {
        Engine *e = calloc(1, sizeof *e);
        eng_init(e, 4);
        e->p[P_MONITOR] = 0;
        e->p[P_IN_VERB_SEND] = 1.f;
        e->p[P_IN_PRINT] = mode;
        float pk, tail, during;
        run_silence(e, 8192, &pk);          /* the FIFO primed */
        eng_rec_button(e, 0);
        live_burst(e, &tail, &during);
        eng_rec_button(e, 0);
        run_silence(e, 512, &pk);
        Track *t = &e->trk[0];
        /* the take after the burst: 0.35 s .. 0.6 s */
        int a = (int)(0.35 * CD_SR), b = (int)(0.6 * CD_SR);
        double take_tail = t->len > b ? rms(t->buf + 2 * a, b - a) : -1;
        double take_burst = t->len > b ? rms(t->buf + 2 * (int)(0.05 * CD_SR), (int)(0.15 * CD_SR)) : -1;
        if (mode == 0) {
            snprintf(msg, sizeof msg, "live reverb heard with the monitor off (tail %.3f), the take dry (burst %.3f, after %.4f)",
                     tail, take_burst, take_tail);
            T(tail > 0.01f && take_burst > 0.2 && take_tail >= 0 && take_tail < 1e-4, msg);
        } else {
            snprintf(msg, sizeof msg, "live reverb printed: the take has the tail (%.4f) and the burst (%.3f); heard tail %.3f",
                     take_tail, take_burst, tail);
            T(tail > 0.01f && take_tail > 0.005 && take_burst > 0.2, msg);
        }
        eng_free(e); free(e);
    }
    /* the live FX send takes the input off the dry and through the master FX */
    Engine *e = calloc(1, sizeof *e);
    eng_init(e, 2);
    e->p[P_MONITOR] = 1.f; e->p[P_IN_FX_SEND] = 1.f;
    e->p[P_FILT_MODE] = 1; e->p[P_CUTOFF] = 0.1f; e->p[P_RESO] = 0;   /* low-pass ~40 Hz */
    float pk;
    run_silence(e, 8192, &pk);
    feed_sine(e, 3000, 0.5f, 16384);
    float out[512 * 2], in[512 * 2]; double ph = 0; float top = 0;
    for (int b = 0; b < 16; b++) {
        for (int i = 0; i < 512; i++) { float s = 0.5f * (float)sin(ph); ph += 2 * M_PI * 3000 / CD_SR; in[2 * i] = s; in[2 * i + 1] = s; }
        eng_push_input(e, in, 512); eng_render(e, out, 512);
        for (int i = 0; i < 1024; i++) top = fmaxf(top, fabsf(out[i]));
    }
    snprintf(msg, sizeof msg, "live FX send 100%%: the input only through the low-pass (%.3f)", top);
    T(top < 0.05f, msg);
    e->p[P_IN_FX_SEND] = 0.f;
    feed_sine(e, 3000, 0.5f, 16384);
    top = 0;
    for (int b = 0; b < 16; b++) {
        for (int i = 0; i < 512; i++) { float s = 0.5f * (float)sin(ph); ph += 2 * M_PI * 3000 / CD_SR; in[2 * i] = s; in[2 * i + 1] = s; }
        eng_push_input(e, in, 512); eng_render(e, out, 512);
        for (int i = 0; i < 1024; i++) top = fmaxf(top, fabsf(out[i]));
    }
    snprintf(msg, sizeof msg, "live FX send off: the input heard dry at the monitor (%.3f)", top);
    T(top > 0.4f, msg);
    eng_free(e); free(e);
}

/* Scatter: slices on the beat of the bar, a pattern that repeats, and no
 * clicks where it jumps or gates */
static double play_bar(Engine *e, int frames, float *maxstep, double *energy)
{
    float in[512 * 2] = { 0 }, out[512 * 2], prev[2] = { 0, 0 };
    *maxstep = 0; *energy = 0;
    int first = 1;
    for (int done = 0; done < frames; done += 512) {
        eng_push_input(e, in, 512); eng_render(e, out, 512);
        if (first) { prev[0] = out[0]; prev[1] = out[1]; first = 0; }
        float m = max_step(out, 512, prev); if (m > *maxstep) *maxstep = m;
        for (int i = 0; i < 1024; i++) *energy += out[i] * out[i];
    }
    return *energy;
}

static void test_scatter(void)
{
    char msg[200];
    float tp[P_TRACK_N]; eng_default_track(tp);
    tp[P_SC_DIV] = SC_SZ_16;
    T(sc_steps(tp, 48000, 48000, 4) == 16 && sc_steps(tp, 96000, 48000, 4) == 32 && sc_steps(tp, 30000, 0, 4) == 16
      && sc_steps(tp, 12000, 48000, 4) == 4, "scatter: 16 slices a bar of 4 beats (2 bars 32, a quarter bar 4, no bar: the window)");
    tp[P_SC_DIV] = SC_SZ_4;
    T(sc_steps(tp, 48000, 48000, 3) == 3, "scatter: a beat a slice in 3/4");
    tp[P_SC_DIV] = SC_SZ_BAR;
    T(sc_steps(tp, 96000, 48000, 4) == 2 && sc_steps(tp, 30000, 0, 4) == 1, "scatter: a bar a slice");
    tp[P_SC_DIV] = SC_SZ_2;
    T(sc_steps(tp, 48000, 48000, 4) == 2, "scatter: half notes");
    tp[P_SC_DIV] = SC_SZ_8T;
    T(sc_steps(tp, 48000, 48000, 4) == 12 && sc_bar_steps(tp, 4) == 12, "scatter: 8th triplets, 12 a bar");
    tp[P_SC_DIV] = SC_SZ_16D;    /* 3/64 of a bar: 64 of them in 3 bars */
    T(sc_steps(tp, 144000, 48000, 4) == 32 && fabs(sc_bar_stepsf(tp, 4) - 32.0 / 3) < 1e-9, "scatter: dotted 16ths, 32 in 3 bars");
    tp[P_SC_DIV] = SC_SZ_64;
    T(sc_steps(tp, 48000, 48000, 4) == 64, "scatter: 64ths");
    tp[P_SC_DIV] = SC_SZ_16;

    /* random picks: the same each time round, Amount 0 leaves the loop as it is */
    int same = 1, changed = 0, id = 1;
    tp[P_SC_TRIG] = SC_TRIG_RANDOM;
    for (int mode = SC_SHUFFLE; mode < SC_N; mode++) {
        if (mode == SC_CHOP) continue;
        tp[P_SC_MODE] = mode; tp[P_SC_AMOUNT] = 1.f; tp[P_SC_BARS] = 1;   /* 2 bars */
        for (long g = 0; g < 64; g++) {
            int h1, s1, r1, p1, m1, h2, s2, r2, p2, m2; double w1, w2;
            sc_decide(tp, 1, g, (int)(g % 16), 16, 4, &h1, &s1, &w1, &r1, &p1, &m1);
            sc_decide(tp, 1, g + 32, (int)(g % 16), 16, 4, &h2, &s2, &w2, &r2, &p2, &m2);
            same &= h1 == h2 && s1 == s2 && w1 == w2 && r1 == r2 && p1 == p2 && m1 == m2;
            changed |= s1 != (int)(g % 16) || w1 >= 0 || r1 || p1 > 1 || m1;
        }
        tp[P_SC_AMOUNT] = 0.f;
        for (long g = 0; g < 64; g++) {
            int h1, s1, r1, p1, m1; double w1;
            sc_decide(tp, 1, g, (int)(g % 16), 16, 4, &h1, &s1, &w1, &r1, &p1, &m1);
            id &= !h1 && s1 == (int)(g % 16) && w1 < 0 && !r1 && p1 == 1 && !m1;
        }
    }
    T(same && changed && id, "scatter: every mode changes the loop, repeats with the pattern, Amount 0 plays it as it is");
    /* Euclidean picks: Hits spread evenly over Steps, turned by Rotate, Chop sounds only them */
    tp[P_SC_TRIG] = SC_TRIG_EUCLID; tp[P_SC_MODE] = SC_CHOP; tp[P_SC_HITS] = 4; tp[P_SC_STEPS] = 0; tp[P_SC_ROT] = 0; tp[P_SC_BARS] = 0;
    char row[64] = "";
    for (long g = 0; g < 16; g++) {
        int h, s1, r1, p1, m1; double w1;
        sc_decide(tp, 0, g, (int)g, 16, 4, &h, &s1, &w1, &r1, &p1, &m1);
        row[g] = m1 ? '.' : 'x'; row[g + 1] = 0;
    }
    snprintf(msg, sizeof msg, "scatter Euclid 4 of 16, Chop: %s", row);
    T(!strcmp(row, "x...x...x...x..."), msg);
    tp[P_SC_HITS] = 3; tp[P_SC_STEPS] = 8; tp[P_SC_ROT] = 2;
    for (long g = 0; g < 16; g++) {
        int h, s1, r1, p1, m1; double w1;
        sc_decide(tp, 0, g, (int)g, 16, 4, &h, &s1, &w1, &r1, &p1, &m1);
        row[g] = h ? 'x' : '.'; row[g + 1] = 0;
    }
    snprintf(msg, sizeof msg, "scatter Euclid 3 of 8, rotated 2: %s", row);
    T(!strcmp(row, "x.x..x..x.x..x.."), msg);   /* x..x..x. turned 2 steps later */
    tp[P_SC_HITS] = 5; tp[P_SC_STEPS] = 13; tp[P_SC_ROT] = 0;
    int hits = 0;
    for (long g = 0; g < 13 * 16; g++) {
        int h, s1, r1, p1, m1; double w1;
        sc_decide(tp, 0, g, (int)(g % 16), 16, 4, &h, &s1, &w1, &r1, &p1, &m1);
        hits += h;
    }
    T(hits == 5 * 16, "scatter Euclid 5 of 13 runs on across the bar (a polyrhythm): 5 hits every 13 steps");
    tp[P_SC_STEPS] = 0;

    /* in the engine: a synced 1-bar loop of a sine */
    Engine *e = calloc(1, sizeof *e);
    eng_init(e, 4);
    int n = 48000 + CD_XFADE;
    float *st = malloc(sizeof(float) * 2 * n);
    fill_sine(st, n, 220, 0.4f);
    eng_set_buffer(e, 0, st, n);
    e->trk[0].p[P_FX_SEND] = 0;
    eng_play_toggle(e, 0);
    float ms; double en0, en;
    play_bar(e, 48128, &ms, &en0);
    play_bar(e, 48128, &ms, &en0);
    float ms0 = ms;
    Track *t = &e->trk[0];
    t->p[P_SC_MODE] = SC_SHUFFLE; t->p[P_SC_TRIG] = SC_TRIG_RANDOM; t->p[P_SC_AMOUNT] = 1.f;
    play_bar(e, 4 * 48128, &ms, &en);
    snprintf(msg, sizeof msg, "scatter Shuffle: jumps crossfaded, no clicks (largest step %.4f, the plain loop %.4f)", ms, ms0);
    T(ms < 2.5f * ms0 && t->sc_pos_i >= 0, msg);
    t->p[P_SC_MODE] = SC_STUTTER; t->p[P_SC_GATE] = 0.5f;
    play_bar(e, 2 * 48128, &ms, &en);
    snprintf(msg, sizeof msg, "scatter Stutter with a 50%% gate: no clicks (largest step %.4f)", ms);
    T(ms < 2.5f * ms0, msg);
    t->p[P_SC_MODE] = SC_CHOP; t->p[P_SC_TRIG] = SC_TRIG_EUCLID; t->p[P_SC_HITS] = 4; t->p[P_SC_GATE] = 1.f;
    play_bar(e, 48128, &ms, &en);
    play_bar(e, 48000, &ms, &en);
    snprintf(msg, sizeof msg, "scatter Chop, Euclid 4 of 16: a quarter of the bar sounds (energy %.2f of the loop's)", en / en0);
    T(fabs(en / en0 - 0.25) < 0.04 && ms < 2.5f * ms0, msg);
    /* the steps sit on the bar: the bar's first 16th is the loop's first */
    t->p[P_SC_MODE] = SC_OFF;
    play_bar(e, 4096, &ms, &en);
    snprintf(msg, sizeof msg, "scatter off: back to the loop without a click (largest step %.4f)", ms);
    T(ms < 2.5f * ms0 && t->sc_pos_i == -1, msg);
    /* the saved mix plays the pattern too: 2-bar pattern, so 2 bars */
    t->p[P_SC_MODE] = SC_CHOP; t->p[P_SC_BARS] = 1;
    int m; float *b = bounce(e, &m);
    double eb = 0; for (int i = 0; b && i < 2 * m; i++) eb += b[i] * b[i];
    free(b);
    snprintf(msg, sizeof msg, "the saved mix has the scatter pattern, whole (%d frames, energy %.2f of 2 loops)", m, eb / (2 * en0));
    T(m == 96000 && fabs(eb / (2 * en0) - 0.25) < 0.05, msg);
    free(st);
    eng_free(e); free(e);
}

/* Master scatter: the whole mix in slices of the bar, from what was just
 * heard; the saved mix has it too */
static void test_master_scatter(void)
{
    char msg[200];
    Engine *e = calloc(1, sizeof *e);
    eng_init(e, 4);
    int n = 48000 + CD_XFADE;
    float *st = malloc(sizeof(float) * 2 * n);
    fill_sine(st, n, 220, 0.4f);
    eng_set_buffer(e, 0, st, n);
    fill_sine(st, n, 330, 0.2f);
    eng_set_buffer(e, 1, st, n);
    e->trk[0].p[P_FX_SEND] = 0; e->trk[1].p[P_FX_SEND] = 0;
    eng_play_toggle(e, 0); eng_play_toggle(e, 1);
    float ms, ms0; double en0, en;
    play_bar(e, 48128, &ms, &en0);
    play_bar(e, 48000, &ms0, &en0);
    e->p[P_MSC_MODE] = SC_SHUFFLE; e->p[P_MSC_TRIG] = SC_TRIG_RANDOM; e->p[P_MSC_AMOUNT] = 1.f;
    play_bar(e, 4 * 48000, &ms, &en);
    snprintf(msg, sizeof msg, "master scatter Shuffle: the mix in slices from the bar before, no clicks (largest step %.4f, plain %.4f), reading %d frames back",
             ms, ms0, e->msc.pos_ago);
    T(ms < 2.5f * ms0 && e->msc.pos_ago >= 0 && fabs(en / (4 * en0) - 1) < 0.1, msg);
    e->p[P_MSC_MODE] = SC_CHOP; e->p[P_MSC_TRIG] = SC_TRIG_EUCLID; e->p[P_MSC_HITS] = 4;
    play_bar(e, 48000, &ms, &en);
    play_bar(e, 48000, &ms, &en);
    snprintf(msg, sizeof msg, "master scatter Chop 4 of 16: a quarter of the mix sounds (energy %.2f)", en / en0);
    T(fabs(en / en0 - 0.25) < 0.04 && ms < 2.5f * ms0, msg);
    /* the tracks' own scatter and the master's together */
    e->trk[1].p[P_SC_MODE] = SC_STUTTER; e->trk[1].p[P_SC_TRIG] = SC_TRIG_RANDOM; e->trk[1].p[P_SC_AMOUNT] = 1.f;
    play_bar(e, 2 * 48000, &ms, &en);
    snprintf(msg, sizeof msg, "a track's scatter under the master's: no clicks (largest step %.4f)", ms);
    T(ms < 2.5f * ms0, msg);
    e->trk[1].p[P_SC_MODE] = SC_OFF;
    int m; float *b = bounce(e, &m);
    double eb = 0; for (int i = 0; b && i < 2 * m; i++) eb += b[i] * b[i];
    free(b);
    snprintf(msg, sizeof msg, "the saved mix has the master scatter (%d frames, energy %.2f of the mix)", m, eb / en0);
    T(m == 48000 && fabs(eb / en0 - 0.25) < 0.05, msg);
    e->p[P_MSC_MODE] = SC_OFF;
    play_bar(e, 4096, &ms, &en);
    snprintf(msg, sizeof msg, "master scatter off: the mix as it is, without a click (largest step %.4f)", ms);
    T(ms < 2.5f * ms0 && e->msc.pos_ago == -1, msg);
    free(st);
    eng_free(e); free(e);
}

/* Mosaics: Evolve changes a share of the pattern each time round; the
 * master's Feedback cuts up its own output, Freeze keeps going on it */
static double bar_out(Engine *e, float *keep, int frames)
{
    /* 480 frames at a time: a bar (48000) is exactly 100 of them */
    float in[480 * 2] = { 0 }, out[480 * 2];
    double en = 0;
    for (int done = 0; done < frames; done += 480) {
        eng_push_input(e, in, 480); eng_render(e, out, 480);
        for (int i = 0; i < 960; i++) { en += out[i] * out[i]; if (keep && 2 * done + i < 2 * frames) keep[2 * done + i] = out[i]; }
    }
    return en;
}

static void test_mosaic(void)
{
    char msg[200];
    /* Evolve */
    float tp[P_TRACK_N]; eng_default_track(tp);
    tp[P_SC_MODE] = SC_SHUFFLE; tp[P_SC_TRIG] = SC_TRIG_RANDOM; tp[P_SC_AMOUNT] = 1.f; tp[P_SC_BARS] = 0;
    int ch[3] = { 0 }; float evs[3] = { 0.f, 0.25f, 1.f };
    for (int k = 0; k < 3; k++) {
        tp[P_SC_EVOLVE] = evs[k];
        for (long gen = 1; gen <= 20; gen++)
            for (int i = 0; i < 16; i++) {
                int h, s1, r1, p1, m1, h2, s2, r2, p2, m2; double w1, w2;
                sc_decide(tp, 0, (gen - 1) * 16 + i, i, 16, 4, &h, &s1, &w1, &r1, &p1, &m1);
                sc_decide(tp, 0, gen * 16 + i, i, 16, 4, &h2, &s2, &w2, &r2, &p2, &m2);
                ch[k] += s1 != s2;
            }
    }
    snprintf(msg, sizeof msg, "Evolve: steps changed from one round to the next: 0%% %d, 25%% %d, 100%% %d of 320", ch[0], ch[1], ch[2]);
    T(ch[0] == 0 && ch[1] > 50 && ch[1] < 110 && ch[2] > 250, msg);

    Engine *e = calloc(1, sizeof *e);
    eng_init(e, 4);
    int n = 48000 + CD_XFADE;
    float *st = malloc(sizeof(float) * 2 * n);
    fill_sine(st, n, 220, 0.4f);
    for (int i = 0; i < 24000; i++) { st[2 * i] *= 0.25f; st[2 * i + 1] *= 0.25f; }   /* a quiet half bar, then a loud one */
    eng_set_buffer(e, 0, st, n);
    e->trk[0].p[P_FX_SEND] = 0;
    eng_play_toggle(e, 0);
    double en0 = bar_out(e, NULL, 48000); en0 = bar_out(e, NULL, 48000);
    /* Feedback with nothing picked is a bar echo: stop the loop and it rings on, fading */
    e->p[P_MSC_MODE] = SC_SHUFFLE; e->p[P_MSC_TRIG] = SC_TRIG_RANDOM; e->p[P_MSC_AMOUNT] = 0.f; e->p[P_MSC_FB] = 0.5f;
    bar_out(e, NULL, 4 * 48000);
    e->trk[0].p[P_MUTE] = 1;
    bar_out(e, NULL, 48000);
    double e1 = bar_out(e, NULL, 48000), e2 = bar_out(e, NULL, 48000);
    snprintf(msg, sizeof msg, "master Feedback 50%%: the mosaic rings on a bar at a time, halving (%.3f then %.3f of the mix)", e1 / en0, e2 / en0);
    T(e1 > 0.01 * en0 && fabs(e2 / e1 - 0.25) < 0.05, msg);
    /* Freeze: no more of the mix, the last bar held exactly */
    e->trk[0].p[P_MUTE] = 0;
    e->p[P_MSC_FB] = 0.f;
    bar_out(e, NULL, 3 * 48000);
    e->p[P_MSC_FREEZE] = 1;
    bar_out(e, NULL, 48000);
    e->trk[0].p[P_MUTE] = 1;
    float *b1 = malloc(sizeof(float) * 2 * 48128), *b2 = malloc(sizeof(float) * 2 * 48128);
    bar_out(e, NULL, 48000);
    double f1 = bar_out(e, b1, 48000);
    bar_out(e, b2, 48000);
    float diff = 0; for (int i = 0; i < 2 * 47000; i++) diff = fmaxf(diff, fabsf(b1[i] - b2[i]));
    snprintf(msg, sizeof msg, "master Freeze: the loop muted, the last bar goes on as it was (energy %.2f of the mix, bar to bar %.4f)", f1 / en0, diff);
    T(fabs(f1 / en0 - 1) < 0.05 && diff < 0.02, msg);
    /* Feedback and Freeze with the pattern cutting: it keeps changing and stays in bounds */
    e->p[P_MSC_MODE] = SC_SCATTER; e->p[P_MSC_AMOUNT] = 1.f; e->p[P_MSC_EVOLVE] = 0.5f;
    bar_out(e, b1, 48000);
    bar_out(e, b2, 48000);
    diff = 0; float top = 0;
    for (int i = 0; i < 2 * 47000; i++) { diff = fmaxf(diff, fabsf(b1[i] - b2[i])); top = fmaxf(top, fabsf(b2[i])); }
    e->p[P_MSC_FREEZE] = 0; e->p[P_MSC_FB] = 0.97f; e->trk[0].p[P_MUTE] = 0;
    float pk; run_silence(e, 20 * 48000, &pk);
    snprintf(msg, sizeof msg, "a frozen mosaic, cut up again: each bar differs (%.3f), feedback 97%% for 20 bars stays finite (peak %.3f)", diff, pk);
    T(diff > 0.05f && top <= 1.f && isfinite(pk) && pk <= 1.f, msg);
    /* Resample takes what was heard: the last bar up to the bar line */
    e->p[P_MSC_FB] = 0.f; e->p[P_MSC_MODE] = SC_OFF; e->p[P_MSC_EVOLVE] = 0;
    bar_out(e, NULL, 2 * 48000);
    float *cap = malloc(sizeof(float) * 2 * 96000);
    e->p[P_MSC_MODE] = SC_CHOP; e->p[P_MSC_TRIG] = SC_TRIG_EUCLID; e->p[P_MSC_HITS] = 4;
    bar_out(e, NULL, 2 * 48000 + 480 * 20);
    int nc = eng_msc_capture(e, cap, 96000);
    double ec = 0; for (int i = 0; i < 2 * nc; i++) ec += cap[i] * cap[i];
    snprintf(msg, sizeof msg, "the master scatter's output captured: a bar (%d frames), as heard (energy %.2f of the mix)", nc, ec / en0);
    T(nc == 48000 && fabs(ec / en0 - 0.25) < 0.05, msg);
    free(cap); free(b1); free(b2); free(st);
    eng_free(e); free(e);
}

/* The X/Y mix's gain sits on top of the volume, in what's heard and in the
 * saved mix, and fades rather than steps */
static void test_xy_gain(void)
{
    Engine *e = calloc(1, sizeof *e);
    eng_init(e, 2);
    int n = 24000 + CD_XFADE;
    float *st = malloc(sizeof(float) * 2 * n);
    fill_sine(st, n, 300, 0.5f);
    eng_set_buffer(e, 0, st, n);
    e->trk[0].p[P_FX_SEND] = 0;
    eng_play_toggle(e, 0);
    float pk, lev[3], gains[3] = { 1.f, 0.5f, 0.f };
    for (int k = 0; k < 3; k++) {
        e->trk[0].xy = gains[k];
        run_silence(e, 8192, &pk);
        run_silence(e, 8192, &pk);
        lev[k] = pk;
    }
    char msg[160];
    snprintf(msg, sizeof msg, "X/Y gain 1: the volume (%.3f); 0.5: half (%.3f); 0: silent (%.4f)", lev[0], lev[1], lev[2]);
    T(fabsf(lev[0] - 0.45f) < 0.01f && fabsf(lev[1] - 0.225f) < 0.01f && lev[2] < 1e-4f, msg);
    /* a jump from 0 to 1 is smoothed: no step bigger than the sine's own */
    float in[512 * 2] = { 0 }, out[512 * 2], prev[2] = { 0, 0 };
    e->trk[0].xy = 1.f;
    eng_push_input(e, in, 512); eng_render(e, out, 512);
    float step = max_step(out, 512, prev);
    snprintf(msg, sizeof msg, "X/Y gain changes fade in (largest step %.4f)", step);
    T(step < 0.02f, msg);
    int m; float *b;
    e->trk[0].xy = 0.5f;
    b = bounce(e, &m);
    float top = 0; for (int i = 0; b && i < 2 * m; i++) top = fmaxf(top, fabsf(b[i]));
    free(b);
    snprintf(msg, sizeof msg, "the saved mix follows the X/Y gain (%.3f)", top);
    T(fabsf(top - 0.225f) < 0.01f, msg);
    free(st);
    eng_free(e); free(e);
}

/* Volume past 100%: clean gain until it would distort, then a warm soft
 * clip (rounded, a little asymmetric, no DC left), never a hard clip */
static void test_warm_clip(void)
{
    Engine *e = calloc(1, sizeof *e);
    eng_init(e, 2);
    int n = 24000 + CD_XFADE;
    float *st = malloc(sizeof(float) * 2 * n);
    e->p[P_MASTER] = 1; e->trk[0].p[P_FX_SEND] = 0;
    float in[512 * 2] = { 0 }, out[512 * 2];
    char msg[200];
    for (int pass = 0; pass < 2; pass++) {
        float amp = pass == 0 ? 0.4f : 0.9f;   /* x1.5: 0.6 (fine), 1.35 (would clip) */
        fill_sine(st, n, 200, amp);
        eng_set_buffer(e, 0, st, n);
        e->trk[0].p[P_VOLUME] = 1.5f;
        eng_play_toggle(e, 0);
        float pk;
        run_silence(e, 24000, &pk);
        double sum = 0; float hi = 0, lo = 0, even = 0; int flat = 0, cnt = 0; float prev = 0;
        static float hist[94 * 512];
        for (int k = 0; k < 94; k++) {
            eng_push_input(e, in, 512); eng_render(e, out, 512);
            for (int i = 0; i < 512; i++) {
                float v = out[2 * i];
                hist[cnt] = v;
                /* odd harmonics only (symmetric): v(t) = -v(t + half a period) */
                if (cnt >= 120) even = fmaxf(even, fabsf(v + hist[cnt - 120]));
                sum += v; cnt++;
                hi = fmaxf(hi, v); lo = fminf(lo, v);
                if (fabsf(v) > 0.5f && v == prev) flat++;
                prev = v;
            }
        }
        if (pass == 0) {
            snprintf(msg, sizeof msg, "150%% of a 0.4 sine: clean gain, peak %.4f (want 0.6000)", hi);
            T(fabsf(hi - 0.6f) < 0.002f && fabsf(lo + 0.6f) < 0.002f, msg);
        } else {
            snprintf(msg, sizeof msg, "150%% of a 0.9 sine (1.35): rounded off at +%.3f / %.3f, warm (even harmonics %.3f), mean %.4f, no flat tops",
                     hi, lo, even, sum / cnt);
            T(hi < 1.0f && hi > 0.85f && -lo < 1.05f && even > 0.01f && fabs(sum / cnt) < 0.005 && flat == 0, msg);
        }
        eng_play_toggle(e, 0);
        run_silence(e, 4096, &pk);
    }
    free(st);
    eng_free(e); free(e);
}

/* Reverb: its own send (0 by default), the Bloom swells then rings out for
 * about the Reverb time, wide (left and right differ), Bloom 2 starts 85 ms
 * later, it stays stable at the longest time, and the saved mix has it */
static double verb_run(Engine *e, int type, float time, double *onset_ms, double *db_at4, double *corr, int *swell)
{
    int n = 4800 + CD_XFADE;
    float *st = calloc((size_t)n * 2, sizeof(float));
    srand(5);
    for (int i = 0; i < 2400; i++) st[2 * i] = st[2 * i + 1] = 0.3f * ((rand() % 20001) / 10000.f - 1);
    eng_set_buffer(e, 0, st, n);
    free(st);
    e->p[P_VERB_TYPE] = (float)type; e->p[P_VERB_TIME] = time; e->p[P_VERB_LEVEL] = 1;
    e->trk[0].p[P_FX_SEND] = 0; e->trk[0].p[P_VERB_SEND] = 1;
    verb_reset(&e->verb);
    float in[512 * 2] = { 0 }, out[512 * 2];
    float pk;
    run_silence(e, 8192, &pk);                       /* the FIFO primes, nothing plays */
    eng_play_toggle(e, 0);
    /* one pass of the burst, then stop: what's left is the reverb */
    double e100[80] = { 0 }, lr = 0, ll = 0, rr = 0;
    int first = -1, frames = 0;
    for (int k = 0; k < 750; k++) {                  /* 8 s */
        if (k == 9) eng_play_toggle(e, 0);           /* ~0.1 s in: the burst has played */
        eng_push_input(e, in, 512); eng_render(e, out, 512);
        for (int i = 0; i < 512; i++, frames++) {
            float l = out[2 * i], r = out[2 * i + 1];
            if (frames > 4800 + 240 && first < 0 && fabsf(l) + fabsf(r) > 1e-3f) first = frames;
            if (frames / 4800 < 80) e100[frames / 4800] += l * l + r * r;
            if (frames > 9600 && frames < 4 * 48000) { lr += l * r; ll += l * l; rr += r * r; }
        }
    }
    double top = 0; int at = 0;
    for (int s = 2; s < 80; s++) if (e100[s] > top) { top = e100[s]; at = s; }
    *onset_ms = first / 48.0;
    *db_at4 = 10 * log10(e100[40] / top + 1e-30);
    *corr = lr / sqrt(ll * rr + 1e-30);
    *swell = at;
    return top;
}

static void test_reverb(void)
{
    Engine *e = calloc(1, sizeof *e);
    eng_init(e, 2);
    char msg[200];
    double on1, on2, d8, d2, c, c2, dummy;
    int sw, sw2;
    /* send 0: nothing reaches it */
    {
        int n = 4800 + CD_XFADE;
        float *st = calloc((size_t)n * 2, sizeof(float));
        for (int i = 0; i < 2400; i++) st[2 * i] = st[2 * i + 1] = 0.3f;
        eng_set_buffer(e, 0, st, n); free(st);
        e->p[P_VERB_LEVEL] = 1;
        float pk; run_silence(e, 8192, &pk);
        eng_play_toggle(e, 0); run_silence(e, 4800, &pk);
        eng_play_toggle(e, 0); run_silence(e, 4800, &pk);
        run_silence(e, 48000, &pk);
        snprintf(msg, sizeof msg, "reverb send 0 (the default): no reverb (%.6f after the loop stops)", pk);
        T(pk < 1e-6f, msg);
    }
    verb_run(e, VERB_ADJ_1, 8, &on1, &d8, &c, &sw);
    snprintf(msg, sizeof msg, "adjustable Bloom 1: swells to its peak at %.1f s, %.0f dB 4 s on (8 s time), wide (L/R correlation %.2f)", sw * 0.1, d8, c);
    T(sw >= 3 && sw <= 12 && d8 > -40 && d8 < -15 && fabs(c) < 0.3, msg);
    verb_run(e, VERB_ADJ_1, 2, &dummy, &d2, &c2, &sw2);
    snprintf(msg, sizeof msg, "Reverb time 2 s: %.0f dB 4 s on (8 s: %.0f dB)", d2, d8);
    T(d2 < d8 - 30, msg);
    verb_run(e, VERB_ADJ_2, 7, &on2, &dummy, &c2, &sw2);
    snprintf(msg, sizeof msg, "adjustable Bloom 2 starts %.0f ms after Bloom 1 (its 85 ms pre-delay)", on2 - on1);
    T(on2 - on1 > 75 && on2 - on1 < 95, msg);
    /* the exact ones: the unit's own decay, the same swell, the same pre-delay */
    double x1, x2, dx;
    verb_run(e, VERB_EXACT_1, 8, &x1, &dx, &c, &sw);
    snprintf(msg, sizeof msg, "exact Bloom 1: swells to %.1f s, %.0f dB 4 s on, wide (%.2f)", sw * 0.1, dx, c);
    T(sw >= 3 && sw <= 12 && dx < -10 && dx > -70 && fabs(c) < 0.3, msg);
    verb_run(e, VERB_EXACT_2, 8, &x2, &dx, &c, &sw);
    snprintf(msg, sizeof msg, "exact Bloom 2 starts %.0f ms after exact Bloom 1 (85 ms)", x2 - x1);
    T(x2 - x1 > 75 && x2 - x1 < 95, msg);
    /* Pre-delay: everything comes 200 ms later */
    e->p[P_VERB_PRE] = 200;
    verb_run(e, VERB_EXACT_1, 8, &x2, &dx, &c, &sw);
    e->p[P_VERB_PRE] = 0;
    snprintf(msg, sizeof msg, "Pre-delay 200 ms: starts %.0f ms later", x2 - x1);
    T(fabs(x2 - x1 - 200) < 10, msg);   /* onset of a quantized swell: within 10 ms */
    /* Width 0: mono */
    e->p[P_VERB_WIDTH] = 0;
    verb_run(e, VERB_EXACT_1, 8, &x2, &dx, &c, &sw);
    e->p[P_VERB_WIDTH] = 1;
    snprintf(msg, sizeof msg, "Width 0: left and right the same (correlation %.3f)", c);
    T(c > 0.999, msg);

    /* the longest time, fed for a minute: stays bounded */
    {
        Bloom b; bloom_init(&b, 1.024);
        float x[512 * 2], y[512 * 2], top = 0;
        srand(9);
        for (int k = 0; k < 6000; k++) {
            for (int i = 0; i < 1024; i++) x[i] = k < 3000 ? 0.5f * ((rand() % 20001) / 10000.f - 1) : 0;
            bloom_process(&b, 0, expf(-4.2f / 30) / 0.75f, x, y, 512);
            for (int i = 0; i < 1024; i++) { if (!isfinite(y[i])) top = 1e9f; top = fmaxf(top, fabsf(y[i])); }
        }
        snprintf(msg, sizeof msg, "30 s reverb fed loud noise for 32 s: stays bounded (peak %.2f)", top);
        T(top < 4.f, msg);
        bloom_free(&b);
    }
    /* the adjustable one at its extremes: a big, dark, dense room and a small, bright, grainy one */
    {
        double on, d4, cc; int pk;
        e->p[P_VERB_SIZE] = 1.5f; e->p[P_VERB_DAMP] = 1; e->p[P_VERB_DIFF] = 1;
        verb_run(e, VERB_ADJ_1, 30, &on, &d4, &cc, &pk);
        int big = pk;
        e->p[P_VERB_SIZE] = 0.5f; e->p[P_VERB_DAMP] = 0; e->p[P_VERB_DIFF] = 0;
        verb_run(e, VERB_ADJ_1, 30, &on, &d4, &cc, &pk);
        snprintf(msg, sizeof msg, "Size: the big room swells later (peak %.1f s) than the small one (%.1f s)", big * 0.1, pk * 0.1);
        T(big > pk, msg);
        e->p[P_VERB_SIZE] = 1; e->p[P_VERB_DAMP] = 0.5f; e->p[P_VERB_DIFF] = 0.5f;
    }

    /* the saved mix has the reverb; the saved track doesn't */
    {
        int n = 24000 + CD_XFADE;
        float *st = calloc((size_t)n * 2, sizeof(float));
        for (int i = 0; i < 1200; i++) st[2 * i] = st[2 * i + 1] = 0.3f * sinf(i * 0.3f);
        eng_set_buffer(e, 0, st, n); free(st);
        e->p[P_VERB_TYPE] = 0; e->p[P_VERB_TIME] = 8;
        e->trk[0].p[P_VERB_SEND] = 1;
        Mixdown m;
        int len = eng_mix_begin(e, &m, 1 << 26);
        float *mix = malloc(sizeof(float) * 2 * len), *stem = malloc(sizeof(float) * 2 * len), *stems[CD_TRACKS] = { stem };
        eng_mix_render(e, &m, mix, stems, len);
        eng_mix_end(&m);
        double tm = 0, ts = 0;
        for (int i = 2 * 4800; i < 2 * len; i++) { tm += fabs(mix[i]); ts += fabs(stem[i]); }
        snprintf(msg, sizeof msg, "the saved mix carries the reverb tail (%.1f), the saved track is dry (%.4f)", tm, ts);
        T(tm > 10 && ts < 1e-6, msg);
        free(mix); free(stem);
    }
    eng_free(e); free(e);
}

/* The exact MidiVerb II programs, written out line by line as decompiled
 * (program 45), against the table-driven port: the same numbers, bit for bit */
static int16_t ref45(int16_t input, int16_t *outl, int16_t *outr, int16_t *DRAM, int ptr)
{
#define LINE(w, r) (DRAM[(ptr + (w) - (r)) & 0x3fff])
#define WL(w) (DRAM[(ptr + (w)) & 0x3fff])
    int16_t Acc, t3, t5;
    WL(0) = input;
    Acc = LINE(2190, 1); t3 = -Acc;
    Acc = LINE(2187, 1); t5 = -Acc;
    Acc = LINE(2193, 1) / 2 + LINE(0, 1) / 2; WL(2193) = Acc;
    Acc = -LINE(11, 1) / 4 + LINE(2184, 1) / 2; WL(2184) = Acc;
    Acc = Acc * 3 / 2 + LINE(2193, 1) + LINE(16381, 13) / 2; WL(16381) = -Acc;
    Acc = -Acc / 2 + LINE(16381, 13) + LINE(16366, 83) / 2; WL(16366) = -Acc;
    Acc = -Acc / 2 + LINE(16366, 83) + LINE(16281, 116) / 2; WL(16281) = -Acc;
    Acc = -Acc / 2 + LINE(16281, 116) + LINE(16163, 239) / 2; WL(16163) = -Acc;
    Acc = -Acc / 2 + LINE(16163, 239) + LINE(15922, 339) / 2; WL(15922) = -Acc;
    Acc = -Acc / 2 + LINE(15922, 339) + LINE(15581, 481) / 2; WL(15581) = -Acc;
    Acc = -Acc / 2 + LINE(15581, 481) + LINE(15098, 555) / 2; WL(15098) = -Acc;
    Acc = -Acc / 2 + LINE(15098, 555) + LINE(14541, 823) / 2; WL(14541) = -Acc;
    Acc = -Acc / 2 + LINE(14541, 823) + LINE(13716, 999) / 2; WL(13716) = -Acc;
    Acc = -Acc / 2 + LINE(13716, 999) + LINE(12715, 1100) / 2; WL(12715) = -Acc;
    Acc = -Acc / 2 + LINE(12715, 1100) + LINE(11613, 1347) / 2; WL(11613) = -Acc;
    Acc = -Acc / 2 + LINE(11613, 1347) + LINE(10264, 1563) / 2; WL(10264) = -Acc;
    Acc = -Acc / 2 + LINE(10264, 1563) + LINE(8699, 1841) / 2; WL(8699) = -Acc;
    Acc = -Acc / 2 + LINE(8699, 1841) + LINE(6856, 2001) / 2; WL(6856) = -Acc;
    Acc = -Acc / 2 + LINE(6856, 2001) + LINE(4853, 2083) / 2; WL(4853) = -Acc;
    Acc = -Acc / 2 + LINE(4853, 2083); WL(11) = -Acc;
    Acc = LINE(11, 0) + LINE(2666, 147) / 2; WL(2666) = -Acc;
    Acc = -Acc / 2 + LINE(2666, 147) + LINE(2768, 43) / 2; WL(2768) = -Acc;
    Acc = -Acc / 2 + LINE(2768, 43) + LINE(2723, 55) / 2; WL(2723) = -Acc;
    Acc = -Acc / 2 + LINE(2723, 55); WL(2190) = -Acc;
    Acc = LINE(11, 0) + LINE(2444, 249) / 2; WL(2444) = -Acc;
    *outl = t5;
    Acc = -Acc / 2 + LINE(2444, 249) + LINE(2494, 48) / 2; WL(2494) = -Acc;
    Acc = -Acc / 2 + LINE(2494, 48) + LINE(2517, 21) / 2; WL(2517) = -Acc;
    Acc = -Acc / 2 + LINE(2517, 21); WL(2187) = -Acc;
    *outr = t3;
    return 0;
#undef LINE
#undef WL
}

static void test_exact_bloom(void)
{
    static MV2 m;
    static int16_t dram[0x4000];
    mv2_init(&m);
    srand(11);
    long diff = 0, nonzero = 0, last = 0;
    for (int n = 0; n < 23437 * 30; n++) {
        /* loud bursts (to reach the 16-bit wrap), then silence */
        int16_t x = (n % 117187) < 9000 ? (int16_t)((rand() % 8192) - 4096) : 0;
        int16_t a, b, c, d;
        mv2_tick(&m, 45, x, &a, &b);
        ref45(x, &c, &d, dram, n);
        if (a != c || b != d) diff++;
        if (a || b) { nonzero++; last = n; }
    }
    char msg[160];
    snprintf(msg, sizeof msg, "exact Bloom 1 matches the decompiled program bit for bit over 30 s (%ld differing, %ld non-zero samples)", diff, nonzero);
    T(diff == 0 && nonzero > 100000, msg);
    (void)last;
}

/* The delay's new controls each do what they say */
static double dly_energy(float tone, float lowcut, float wow, float drive, double *lo_part, int *finite)
{
    FxState f; fx_init(&f);
    float p[P_COUNT]; eng_default_params(p);
    p[P_DLY_MIX] = 1; p[P_DLY_FB] = 0.7f; p[P_DLY_TIME] = 100;
    p[P_DLY_TONE] = tone; p[P_DLY_LOWCUT] = lowcut; p[P_DLY_WOW] = wow; p[P_DLY_DRIVE] = drive;
    fx_reset(&f, p);
    float blk[256 * 2];
    double hi = 0, lo = 0, prev = 0; *finite = 1;
    srand(4);
    for (int k = 0; k < 400; k++) {
        for (int i = 0; i < 256; i++) {
            float x = k < 4 ? 0.5f * ((rand() % 20001) / 10000.f - 1) : 0;
            blk[2 * i] = blk[2 * i + 1] = x;
        }
        fx_block(&f, p, 0, blk, 256);
        for (int i = 0; i < 256; i++) {
            float y = blk[2 * i];
            if (!isfinite(y)) *finite = 0;
            if (k > 40) { hi += (y - prev) * (y - prev); lo += y * y; }
            prev = y;
        }
    }
    fx_free(&f);
    *lo_part = lo;
    return hi;
}

static void test_delay_controls(void)
{
    double lo1, lo2, lo3; int ok1, ok2, ok3;
    double bright = dly_energy(1, 20, 0, 0, &lo1, &ok1), dark = dly_energy(0, 20, 0, 0, &lo2, &ok2);
    char msg[200];
    snprintf(msg, sizeof msg, "delay tone: dark repeats lose their top (%.3g vs %.3g)", dark, bright);
    T(dark < bright * 0.3, msg);
    double h3 = dly_energy(0.5, 800, 0, 0, &lo3, &ok3), lo0; int ok0;
    dly_energy(0.5, 20, 0, 0, &lo0, &ok0);
    (void)h3;
    snprintf(msg, sizeof msg, "delay low-cut 800 Hz: thinner repeats (%.3g vs %.3g)", lo3, lo0);
    T(lo3 < lo0 * 0.7, msg);
    double lw; int okw; dly_energy(0.5, 20, 1, 0, &lw, &okw);
    double ld; int okd; dly_energy(0.5, 20, 0, 1, &ld, &okd);
    snprintf(msg, sizeof msg, "delay wow and saturation run clean (wow %.3g, saturated %.3g)", lw, ld);
    T(okw && okd && lw > 0 && ld > 0 && ld < lo0, msg);
}

/* Input channels: a source on the left side only is taken as it comes,
 * summed, or from one side; Output Mono puts the same on both sides. */
static void test_channels(void)
{
    static const char *const nm[] = { "Stereo", "Mono", "Left", "Right" };
    /* expected left / right peaks for a 0.5 sine on the left input only */
    static const float want[4][2] = { { 0.5f, 0 }, { 0.25f, 0.25f }, { 0.5f, 0.5f }, { 0, 0 } };
    for (int mono = 0; mono < 2; mono++)
        for (int ch = 0; ch < 4; ch++) {
            Engine *e = calloc(1, sizeof *e);
            eng_init(e, 1);
            e->p[P_MONITOR] = 1; e->in_block = 512;
            e->p[P_IN_CHAN] = (float)ch; e->p[P_OUT_MONO] = (float)mono;
            float in[512 * 2], out[512 * 2], pk[2] = { 0, 0 };
            double ph = 0;
            for (int k = 0; k < 60; k++) {
                for (int i = 0; i < 512; i++) { in[2 * i] = 0.5f * (float)sin(ph); in[2 * i + 1] = 0; ph += 2 * M_PI * 220 / CD_SR; }
                eng_push_input(e, in, 512);
                eng_render(e, out, 512);
                if (k >= 20) for (int i = 0; i < 512; i++)
                    for (int c = 0; c < 2; c++) if (fabsf(out[2 * i + c]) > pk[c]) pk[c] = fabsf(out[2 * i + c]);
            }
            float wl = want[ch][0], wr = want[ch][1];
            if (mono) wl = wr = (wl + wr) * 0.5f;
            char msg[140];
            snprintf(msg, sizeof msg, "input %s, output %s: L %.3f R %.3f (want %.2f %.2f)",
                     nm[ch], mono ? "Mono" : "Stereo", pk[0], pk[1], wl, wr);
            /* the output's soft clip takes a little off the top */
            T(fabsf(pk[0] - wl) < 0.04f && fabsf(pk[1] - wr) < 0.04f, msg);
            eng_free(e); free(e);
        }
}

/* the sharpest turn in n frames (the second difference), carried across blocks in pv */
static float max_turn(const float *o, int n, float pv[2][2])
{
    float m = 0;
    for (int i = 0; i < n; i++)
        for (int c = 0; c < 2; c++) {
            float x = o[2 * i + c], d = fabsf(x - 2 * pv[c][1] + pv[c][0]);
            pv[c][0] = pv[c][1]; pv[c][1] = x;
            if (d > m) m = d;
        }
    return m;
}

/* render frames and give the sharpest turn after the first skip frames */
static float turn_run(Engine *e, int frames, int skip)
{
    float in[512 * 2] = { 0 }, out[512 * 2], pv[2][2] = { { 0, 0 }, { 0, 0 } }, worst = 0;
    for (int done = 0; done < frames; done += 512) {
        eng_push_input(e, in, 512); eng_render(e, out, 512);
        float m = max_turn(out, 512, pv);
        if (done >= skip && m > worst) worst = m;
    }
    return worst;
}

/* Scatter's cuts are smooth in every mode and slice size, on a track and on
 * the master: a sine through them turns no more sharply than a few times the
 * sine itself (a pop: a jump, or a turn backwards on the spot, is 10-500
 * times). Slice attack makes the cuts softer still. */
static void test_scatter_clicks(void)
{
    char msg[200];
    static const int divs[] = { SC_SZ_4, SC_SZ_8T, SC_SZ_16, SC_SZ_32, SC_SZ_64 };
    const float plain = 0.5f * powf(2 * (float)M_PI * 220 / CD_SR, 2);   /* the sine's own sharpest turn */
    float worst = 0; int wm = 0, wd = 0;
    for (int mode = SC_SHUFFLE; mode < SC_N; mode++)
        for (size_t d = 0; d < sizeof divs / sizeof divs[0]; d++) {
            Engine *e = calloc(1, sizeof *e); eng_init(e, 4);
            int n = 2 * CD_SR;
            float *b = malloc(sizeof(float) * 2 * n);
            fill_sine(b, n, 220, 0.5f);
            eng_set_buffer(e, 0, b, n); free(b);
            Track *t = &e->trk[0];
            t->p[P_SYNC] = SYNC_FREE; t->p[P_FX_SEND] = 0;
            t->p[P_SC_MODE] = mode; t->p[P_SC_DIV] = divs[d]; t->p[P_SC_TRIG] = SC_TRIG_RANDOM; t->p[P_SC_AMOUNT] = 1.f;
            float pk; run_silence(e, 8192, &pk);
            eng_play_toggle(e, 0);
            float w = turn_run(e, 4 * CD_SR, 16384);
            if (w > worst) { worst = w; wm = mode; wd = divs[d]; }
            eng_free(e); free(e);
        }
    snprintf(msg, sizeof msg, "track scatter: no pops in any mode or slice size (sharpest turn %.1fx the sine's, mode %d, size %d)",
             worst / plain, wm, wd);
    T(worst < 6 * plain, msg);

    /* the master: the mix of a synced loop, through each mode */
    worst = 0; wm = 0;
    for (int mode = SC_SHUFFLE; mode < SC_N; mode++) {
        Engine *e = calloc(1, sizeof *e); eng_init(e, 4);
        int n = 48000 + CD_XFADE;
        float *b = malloc(sizeof(float) * 2 * n);
        fill_sine(b, n, 220, 0.5f);
        eng_set_buffer(e, 0, b, n); free(b);
        e->trk[0].p[P_FX_SEND] = 0;
        eng_play_toggle(e, 0);
        float ms, en; double enb;
        play_bar(e, 2 * 48000, &ms, &enb); (void)en;
        e->p[P_MSC_MODE] = mode; e->p[P_MSC_DIV] = SC_SZ_16; e->p[P_MSC_TRIG] = SC_TRIG_RANDOM; e->p[P_MSC_AMOUNT] = 1.f;
        float w = turn_run(e, 4 * 48000, 48000);
        if (w > worst) { worst = w; wm = mode; }
        eng_free(e); free(e);
    }
    snprintf(msg, sizeof msg, "master scatter: no pops in any mode (sharpest turn %.1fx the sine's, mode %d)", worst / plain, wm);
    T(worst < 6 * plain, msg);

    /* a long Slice attack: a cut swells in (quiet just after it, full by the end of the attack) */
    {
        Engine *e = calloc(1, sizeof *e); eng_init(e, 4);
        int n = 2 * CD_SR;
        float *b = malloc(sizeof(float) * 2 * n);
        fill_sine(b, n, 220, 0.5f);
        eng_set_buffer(e, 0, b, n); free(b);
        Track *t = &e->trk[0];
        t->p[P_SYNC] = SYNC_FREE; t->p[P_FX_SEND] = 0; t->p[P_VOLUME] = 1.f;
        /* every step reversed: each starts with a cut */
        t->p[P_SC_MODE] = SC_REVERSE; t->p[P_SC_DIV] = SC_SZ_4; t->p[P_SC_TRIG] = SC_TRIG_RANDOM; t->p[P_SC_AMOUNT] = 1.f;
        t->p[P_SC_ATTACK] = 50.f;
        float pk; run_silence(e, 8192, &pk);
        eng_play_toggle(e, 0);
        run_silence(e, 4096, &pk);
        /* wait for the next step's start (4 slices in the 2 s window: one every ~24000 frames) */
        float in[64 * 2] = { 0 }, out[64 * 2];
        int guard = 0, st0 = t->sc.step;
        while (t->sc.step == st0 && guard++ < 30000) { eng_push_input(e, in, 1); eng_render(e, out, 1); }
        float early = 0, late = 0;
        for (int i = 0; i < 4800; i++) {   /* 100 ms after the cut */
            eng_push_input(e, in, 1); eng_render(e, out, 1);
            float a = fabsf(out[0]);
            if (i >= 480 && i < 720 && a > early) early = a;        /* 10-15 ms in: swelling */
            if (i >= 3600 && a > late) late = a;                    /* 75-100 ms: full */
        }
        snprintf(msg, sizeof msg, "Slice attack 50 ms: a cut swells in (peak %.2f at 10-15 ms, %.2f after 75 ms)", early, late);
        T(early < 0.5f * late && late > 0.3f, msg);
        eng_free(e); free(e);
    }
}

int main(void)
{
    test_channels();
    test_scatter_clicks();
    test_rate_mismatch();
    test_xy_gain();
    test_live_fx();
    test_scatter();
    test_master_scatter();
    test_mosaic();
    test_overdub_monitor();
    Engine *e = calloc(1, sizeof *e);
    T(eng_init(e, 10) == 0, "engine init");
    float pk;

    /* record 1 s of 440 Hz */
    eng_rec_button(e, 0);
    feed_sine(e, 440, 0.5f, CD_SR);
    eng_rec_button(e, 0);
    run_silence(e, 512, &pk);
    T(e->trk[0].len >= CD_SR - 1024 && e->trk[0].len <= CD_SR + 1024, "record length ~1s");
    T(e->trk[0].playing, "auto-play after record");
    T(fabs(rms(e->trk[0].buf, e->trk[0].len) - 0.3536) < 0.02, "recorded level matches input (rms 0.354)");

    run_silence(e, CD_SR / 2, &pk);
    T(pk > 0.4f && pk <= 1.f, "loop plays back while input is silent");

    /* pitch up 12 st => loop plays twice as fast */
    e->trk[0].p[P_PITCH] = 12;
    T(fabs(eng_rate(e->trk[0].p, 0) - 2.0) < 1e-6, "pitch +12 st = rate 2.0");
    int a = e->trk[0].pos_i; run_silence(e, 4096, &pk); int b = e->trk[0].pos_i;
    int ls, le; eng_loop_range(e, 0, &ls, &le);
    int L = le - ls;
    int moved = ((b - a) % L + L) % L;
    T(abs(moved - 8192) < 64, "playhead advances at 2x");
    e->trk[0].p[P_PITCH] = 0;

    /* reverse */
    e->trk[0].p[P_REVERSE] = 1;
    run_silence(e, 512, &pk);   /* a synced track mirrors in place when reversed */
    a = e->trk[0].pos_i; run_silence(e, 4096, &pk); b = e->trk[0].pos_i;
    moved = ((a - b) % L + L) % L;
    T(abs(moved - 4096) < 64, "reverse moves playhead backwards");
    e->trk[0].p[P_REVERSE] = 0;

    /* loop range clamps */
    e->trk[0].p[P_LOOP_START] = 0.25f; e->trk[0].p[P_LOOP_END] = 0.5f;
    run_silence(e, CD_SR, &pk);
    eng_loop_range(e, 0, &ls, &le);
    T(e->trk[0].pos_i >= ls && e->trk[0].pos_i < le, "playhead stays inside loop region");

    /* FX stability: extreme settings never produce NaN / runaway */
    e->p[P_FILT_MODE] = 1; e->p[P_CUTOFF] = 0.3f; e->p[P_RESO] = 0.97f;
    e->p[P_DRIVE] = 1; e->p[P_BITS] = 3; e->p[P_DOWNS] = 12;
    e->p[P_DLY_FB] = 0.95f; e->p[P_DLY_MIX] = 1; e->p[P_PINGPONG] = 1; e->p[P_DLY_SYNC] = 2;
    run_silence(e, CD_SR * 4, &pk);
    T(isfinite(pk) && pk <= 1.f, "extreme FX stay finite and clipped");
    for (int m = 0; m < 4; m++) {
        e->p[P_FILT_MODE] = (float)m; run_silence(e, 8192, &pk);
        T(isfinite(pk), m == 0 ? "filter off ok" : m == 1 ? "low-pass ok" : m == 2 ? "high-pass ok" : "band-pass ok");
    }
    /* low-pass actually attenuates */
    {
        FxState f; fx_init(&f); float p[P_COUNT]; eng_default_params(p);
        p[P_FILT_MODE] = 1; p[P_CUTOFF] = 0.2f; p[P_RESO] = 0;  /* ~80 Hz */
        fx_reset(&f, p);
        float blk[256 * 2]; double sum = 0; double ph = 0;
        for (int k = 0; k < 200; k++) {
            for (int i = 0; i < 256; i++) { float s = (float)sin(ph); ph += 2 * M_PI * 5000 / CD_SR; blk[2 * i] = blk[2 * i + 1] = s; }
            fx_block(&f, p, 0, blk, 256);
            if (k > 100) sum += rms(blk, 256);
        }
        T(sum / 99 < 0.01, "low-pass @~80Hz kills 5 kHz");
        fx_free(&f);
    }
    eng_reset_fx_params(e->p);
    e->trk[0].p[P_LOOP_START] = 0; e->trk[0].p[P_LOOP_END] = 1;

    /* overdub + undo */
    float *copy = malloc(sizeof(float) * 2 * e->trk[0].len);
    memcpy(copy, e->trk[0].buf, sizeof(float) * 2 * e->trk[0].len);
    eng_overdub_toggle(e, 0);
    feed_sine(e, 660, 0.3f, CD_SR / 2);
    eng_overdub_toggle(e, 0);
    run_silence(e, 512, &pk);
    T(memcmp(copy, e->trk[0].buf, sizeof(float) * 2 * e->trk[0].len) != 0, "overdub changed buffer");
    T(eng_undo(e, 0) == 1, "undo available");
    T(memcmp(copy, e->trk[0].buf, sizeof(float) * 2 * e->trk[0].len) == 0, "undo restores exactly");
    T(eng_undo(e, 0) == 0, "second undo is a no-op");

    /* three layers, undone one at a time back to the original */
    {
        float *lay[3];
        for (int k = 0; k < 3; k++) {
            eng_overdub_toggle(e, 0);
            feed_sine(e, 330 + 110 * k, 0.1f, CD_SR / 3);
            eng_overdub_toggle(e, 0);
            run_silence(e, 512, &pk);
            lay[k] = malloc(sizeof(float) * 2 * e->trk[0].len);
            memcpy(lay[k], e->trk[0].buf, sizeof(float) * 2 * e->trk[0].len);
        }
        T(eng_undo_count(e, 0) == 3, "three overdubs, three undo steps");
        T(eng_undo(e, 0) == UNDO_DUB && !memcmp(lay[1], e->trk[0].buf, sizeof(float) * 2 * e->trk[0].len), "undo 1 of 3: back to two layers");
        T(eng_undo(e, 0) == UNDO_DUB && !memcmp(lay[0], e->trk[0].buf, sizeof(float) * 2 * e->trk[0].len), "undo 2 of 3: back to one layer");
        T(eng_undo(e, 0) == UNDO_DUB && !memcmp(copy, e->trk[0].buf, sizeof(float) * 2 * e->trk[0].len), "undo 3 of 3: back to the take");
        for (int k = 0; k < 3; k++) free(lay[k]);
    }
    /* more overdubs than levels: the oldest go, the newest 16 stay */
    for (int k = 0; k < CD_UNDO_LEVELS + 4; k++) { eng_overdub_toggle(e, 0); run_silence(e, 1024, &pk); eng_overdub_toggle(e, 0); run_silence(e, 512, &pk); }
    T(eng_undo_count(e, 0) == CD_UNDO_LEVELS, "undo keeps the newest 16 steps");
    while (eng_undo(e, 0)) {}
    /* erase is undoable until a new take is recorded */
    {
        int len0 = e->trk[0].len;
        float *pre = malloc(sizeof(float) * 2 * len0);
        memcpy(pre, e->trk[0].buf, sizeof(float) * 2 * len0);
        eng_erase(e, 0); run_silence(e, 2048, &pk);
        T(e->trk[0].len == 0, "erase empties the loop");
        T(eng_undo(e, 0) == UNDO_ERASE && e->trk[0].len == len0 && !memcmp(pre, e->trk[0].buf, sizeof(float) * 2 * len0),
          "undo brings the erased loop back");
        free(pre);
        eng_erase(e, 0); run_silence(e, 2048, &pk);
        eng_rec_button(e, 0); feed_sine(e, 200, 0.2f, 8192); eng_rec_button(e, 0); run_silence(e, 512, &pk);
        T(eng_undo_count(e, 0) == 0, "a new take clears the undo steps");
        eng_set_buffer(e, 0, copy, len0);
        eng_play_toggle(e, 0); run_silence(e, 512, &pk);
    }

    /* overdub at 2x speed has no holes */
    e->trk[0].p[P_PITCH] = 12; e->trk[0].p[P_DECAY] = 1;
    eng_overdub_toggle(e, 0);
    feed_sine(e, 300, 0.2f, CD_SR / 2 + 2048);
    eng_overdub_toggle(e, 0);
    run_silence(e, 512, &pk);
    int zeros = 0; for (int i = 0; i < e->trk[0].len; i++) if (e->trk[0].buf[2 * i] == 0.f && copy[2 * i] != 0.f) zeros++;
    T(zeros < 50, "2x overdub writes every frame (no gaps)");
    T(eng_undo(e, 0) == UNDO_DUB, "undo the 2x overdub");
    e->trk[0].p[P_PITCH] = 0; e->trk[0].p[P_DECAY] = 0;
    free(copy);

    /* bounce: seamless and length-correct */
    eng_loop_range(e, 0, &ls, &le); L = le - ls;
    e->trk[0].p[P_PITCH] = -12;
    int n; float *bo = bounce(e, &n);
    T(bo && abs(n - 2 * L) < 4, "bounce at -12 st doubles length");
    free(bo);
    e->trk[0].p[P_PITCH] = 0; e->p[P_DLY_MIX] = 0.6f; e->p[P_DLY_SYNC] = 3;
    bo = bounce(e, &n);
    T(bo && abs(n - L) < 4, "bounce with delay keeps loop length");
    T(bo && rms(bo, 4800) > 0.05, "bounce start already has delay tail (primed)");

    /* WAV roundtrip */
    T(wav_write("/tmp/conduit_t16.wav", bo, n, CD_SR, 16) == 0, "write 16-bit wav");
    T(wav_write("/tmp/conduit_t32.wav", bo, n, CD_SR, 32) == 0, "write float wav");
    int n16, n32;
    float *r16 = wav_read("/tmp/conduit_t16.wav", CD_SR, 1 << 30, &n16);
    float *r32 = wav_read("/tmp/conduit_t32.wav", CD_SR, 1 << 30, &n32);
    T(r16 && n16 == n, "read 16-bit wav length");
    T(r32 && n32 == n && memcmp(r32, bo, sizeof(float) * 2 * n) == 0, "float wav is bit exact");
    double err = 0; for (int i = 0; r16 && i < 2 * n; i++) err = fmax(err, fabs(r16[i] - bo[i]));
    T(err < 1.0 / 16000, "16-bit wav error < 1 LSB");
    int n44; float *r44 = wav_read("/tmp/conduit_t16.wav", 44100, 1 << 30, &n44);
    T(r44 && abs(n44 - (int)((long)n * 44100 / 48000)) < 3, "resample 48k->44.1k length");
    free(r16); free(r32); free(r44); free(bo);

    /* threshold trigger */
    eng_clear(e, 0);
    run_silence(e, 8192, &pk);  /* let older input in the FIFO play out */
    e->p[P_TRIGGER] = 1; e->p[P_THRESH] = -20;
    eng_rec_button(e, 0);
    feed_sine(e, 440, 0.01f, 4096);  /* -40 dB: stays armed */
    T(e->trk[0].rec_state == ST_ARMED, "quiet input keeps recorder armed");
    feed_sine(e, 440, 0.5f, 4096);
    T(e->trk[0].rec_state == ST_REC, "loud input starts recording");
    eng_rec_button(e, 0); run_silence(e, 512, &pk);
    T(e->trk[0].len > 2048, "threshold take captured");

    /* buffer full stops recording */
    e->p[P_TRIGGER] = 0; eng_clear(e, 0);
    eng_rec_button(e, 0);
    feed_sine(e, 100, 0.2f, e->trk[0].cap + 8192);
    T(e->trk[0].rec_state == ST_IDLE && e->trk[0].len == e->trk[0].cap, "recording stops at buffer capacity");

    eng_free(e); free(e);

    test_drift();
    test_seam_and_fades();
    test_overdub_timing();
    test_erase();
    test_decay();
    test_wear();
    test_sync();
    test_mixdown();
    test_midi_clock();
    test_midi_ports();
    test_link_sync();
    test_fx_send();
    test_warm_clip();
    test_reverb();
    test_exact_bloom();
    test_delay_controls();

    printf(fails ? "\n%d FAILED\n" : "\nall tests passed\n", fails);
    return fails != 0;
}
