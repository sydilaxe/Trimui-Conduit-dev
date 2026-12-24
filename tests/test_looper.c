/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Unit tests for what the looper does with takes: redo, multiply, copy, swap, capture, scenes, the set
 * tempo with its metronome and count-in, time-stretch, the tracks' EQ and the glue compressor (ASan/UBSan). */
#include "../src/dsp.h"
#include "../src/session.h"
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails;
#define T(c, msg) do { if (c) printf("ok   %s\n", msg); else { printf("FAIL %s\n", msg); fails++; } } while (0)
#define B 256

static Engine *mk(int sec) { Engine *e = calloc(1, sizeof *e); if (eng_init(e, sec)) exit(2); return e; }
static void rm(Engine *e) { eng_free(e); free(e); }

/* frames of nothing coming in; the output kept in keep (stereo) when given */
static void run(Engine *e, int frames, float *keep)
{
    static const float in[B * 2]; float out[B * 2];
    for (int d = 0; d < frames; d += B) {
        eng_push_input(e, in, B); eng_render(e, out, B);
        if (keep) memcpy(keep + 2 * d, out, sizeof(float) * 2 * (size_t)(frames - d < B ? frames - d : B));
    }
}
static float *sine(int n, double hz, float amp)
{
    float *s = malloc(sizeof(float) * 2 * (size_t)n);
    for (int i = 0; i < n; i++) s[2 * i] = s[2 * i + 1] = amp * (float)sin(2 * M_PI * hz * i / CD_SR);
    return s;
}
static void load(Engine *e, int t, int n, double hz, float amp) { float *s = sine(n, hz, amp); eng_set_buffer(e, t, s, n); free(s); e->trk[t].playing = 1; }
static double rms(const float *s, int n) { double a = 0; for (int i = 0; i < n; i++) a += (double)s[2 * i] * s[2 * i]; return sqrt(a / n); }
static double power(const float *s, int n, double hz)
{
    double re = 0, im = 0;
    for (int i = 0; i < n; i++) { double w = 0.5 - 0.5 * cos(2 * M_PI * i / n), a = 2 * M_PI * hz * i / CD_SR; re += w * s[2 * i] * cos(a); im += w * s[2 * i] * sin(a); }
    return 4 * sqrt(re * re + im * im) / n;   /* the sine's amplitude */
}
static float step(const float *s, int n) { float m = 0; for (int i = 1; i < n; i++) m = fmaxf(m, fabsf(s[2 * i] - s[2 * i - 2])); return m; }
static uint32_t sum(const Engine *e, int t) { uint32_t h = 2166136261u; const unsigned char *b = (const unsigned char *)e->trk[t].buf; for (size_t i = 0; i < (size_t)e->trk[t].len * 8; i++) h = (h ^ b[i]) * 16777619u; return h; }

static void test_redo(void)
{
    Engine *e = mk(5); load(e, 0, 48000, 300, 0.2f); run(e, 4800, NULL);
    uint32_t h[4]; h[0] = sum(e, 0);
    float in[B * 2], out[B * 2]; for (int i = 0; i < 2 * B; i++) in[i] = 0.05f;
    for (int k = 1; k < 4; k++) {
        eng_overdub_toggle(e, 0); for (int i = 0; i < 40; i++) { eng_push_input(e, in, B); eng_render(e, out, B); }
        eng_overdub_toggle(e, 0); run(e, 9600, NULL); h[k] = sum(e, 0);
    }
    T(h[0] != h[1] && h[1] != h[2] && h[2] != h[3], "redo: three layers");
    int ok = eng_undo_count(e, 0) == 3;
    for (int k = 2; k >= 0; k--) ok &= eng_undo(e, 0) == UNDO_DUB && sum(e, 0) == h[k];
    T(ok && eng_redo_count(e, 0) == 3 && !eng_undo_count(e, 0), "redo: undone to the take, three to redo");
    for (int k = 1; k < 4; k++) ok &= eng_redo(e, 0) == UNDO_DUB && sum(e, 0) == h[k];
    T(ok && !eng_redo(e, 0) && eng_undo_count(e, 0) == 3, "redo: each layer back exactly, then no more");
    eng_undo(e, 0); eng_overdub_toggle(e, 0); run(e, 4800, NULL); eng_overdub_toggle(e, 0); run(e, 4800, NULL);
    T(!eng_redo_count(e, 0) && eng_undo_count(e, 0) == 3, "redo: a new layer drops what was undone");
    uint32_t b = sum(e, 0); int len = e->trk[0].len;
    eng_erase(e, 0); run(e, 9600, NULL);
    ok = e->trk[0].len == 0 && eng_undo(e, 0) == UNDO_ERASE && e->trk[0].len == len && sum(e, 0) == b;
    ok &= eng_redo(e, 0) == UNDO_ERASE; run(e, 9600, NULL);
    T(ok && e->trk[0].len == 0 && eng_undo(e, 0) == UNDO_ERASE && sum(e, 0) == b, "redo: an erase, both ways");
    eng_ui_tick(e); T(e->ndead == 0, "dropped buffers are freed by the UI thread");
    rm(e);
}

static void test_multiply(void)
{
    Engine *e = mk(10); e->p[P_TEMPO_ON] = 1; e->p[P_TEMPO] = 240;   /* a bar of 48000 */
    load(e, 0, 48000, 220, 0.4f); run(e, 48000 * 2 + 12000, NULL);
    static float a[48000 * 2 * 2], b[48000 * 2 * 2];
    run(e, 96000 / B * B, a);
    Take k; int r = eng_take_double(e, 0, &k); T(r == 1 && k.synced && fabs(k.cycles - 2) < 1e-6, "multiply: two bars of one");
    int len = e->trk[0].len; uint32_t h = sum(e, 0);
    eng_take_put(e, 0, &k); run(e, 96000 / B * B, b);
    double d = 0; for (int i = 0; i < 95000 * 2; i++) d = fmax(d, fabs(a[i] - b[i]));
    printf("     differs by %.6f\n", d);
    T(e->trk[0].len > 2 * 47000 && d < 0.004, "multiply: heard, nothing changes");
    T(eng_undo(e, 0) == UNDO_TAKE && e->trk[0].len == len && sum(e, 0) == h, "multiply: undone");
    T(eng_redo(e, 0) == UNDO_TAKE && e->trk[0].len > 2 * 47000 && fabs(e->trk[0].cycles - 2) < 1e-6, "multiply: redone");
    r = 1; while (r == 1) { r = eng_take_double(e, 0, &k); if (r == 1) eng_take_put(e, 0, &k); }
    T(r == -1 && e->trk[0].len <= e->trk[0].cap, "multiply: stops at the longest take");
    T(eng_take_double(e, 1, &k) == 0, "multiply: nothing on an empty track");
    rm(e);
}

static void test_copy_swap(void)
{
    Engine *e = mk(5); load(e, 0, 48000, 220, 0.4f); load(e, 1, 48000, 330, 0.3f);
    e->trk[0].p[P_VOLUME] = 0.5f; e->trk[1].p[P_PAN] = 0.7f; run(e, 9600, NULL);
    uint32_t h0 = sum(e, 0), h1 = sum(e, 1);
    Take k; T(eng_take_copy(e, 0, &k) == 1, "copy: taken");
    eng_take_put(e, 1, &k);
    T(sum(e, 1) == h0 && e->trk[1].p[P_VOLUME] == 0.5f && e->trk[1].pos == e->trk[0].pos, "copy: the take, its settings, in step");
    T(eng_undo(e, 1) == UNDO_PASTE && sum(e, 1) == h1 && e->trk[1].p[P_PAN] == 0.7f && e->trk[1].p[P_VOLUME] != 0.5f, "copy: undone, settings too");
    T(eng_swap(e, 0, 1) && sum(e, 0) == h1 && sum(e, 1) == h0 && e->trk[0].p[P_PAN] == 0.7f, "swap: takes and settings");
    T(eng_redo_count(e, 0) == 1 && eng_undo_count(e, 1) == 0, "swap: their undo steps go with them");
    e->trk[0].rec_state = ST_REC; T(!eng_swap(e, 0, 1), "swap: not while one records"); e->trk[0].rec_state = ST_IDLE;
    rm(e);
}

static void push_tone(Engine *e, int frames, double hz, float amp, double *ph)
{
    float in[B * 2], out[B * 2];
    for (int d = 0; d < frames; d += B) {
        for (int i = 0; i < B; i++) { in[2 * i] = in[2 * i + 1] = amp * (float)sin(*ph); *ph += 2 * M_PI * hz / CD_SR; }
        eng_push_input(e, in, B); eng_render(e, out, B);
    }
}

static void test_capture(void)
{
    Engine *e = mk(20); double ph = 0; CapReq r; Take k;
    T(!eng_capture_ask(e, 0, 2, &r), "capture: not right at the start");
    run(e, 96000, NULL); push_tone(e, 96000, 440, 0.3f, &ph); run(e, 24000, NULL);
    int ok = eng_capture_ask(e, 0, 2, &r) && eng_capture_ready(e, &r) && eng_capture_take(e, &r, &k) == 1;
    printf("     %d frames\n", ok ? k.len : 0);
    T(ok && abs(k.len - 96000) < 48 * 150 && !k.synced, "capture: no bar yet, what was just played");
    if (ok) { eng_take_put(e, 0, &k); T(e->trk[0].playing && e->trk[0].len > 90000 && eng_undo(e, 0) == UNDO_TAKE && !e->trk[0].len, "capture: into the track, undoable"); }
    rm(e);

    /* clicks played in time with a set tempo, half a bar in: they must land there */
    e = mk(20); e->p[P_TEMPO_ON] = 1; e->p[P_TEMPO] = 120;   /* a bar of 96000 */
    float in[B * 2], out[B * 2]; long f = 0;
    run(e, B, NULL); double bar = e->tr.cyc; T(fabs(bar - 96000) < 1e-6 && e->tr.running, "set tempo: the bar without a loop");
    int comp = 0;
    while (e->tr.phase < 4.02 + e->lat_frames / bar) {
        comp = e->cap_comp;
        for (int i = 0; i < B; i++, f++) {
            /* what's played to the half bar comes in lat_frames after it went out, and a
             * block plays while the next one is made (as in test_dsp.c's clap_along); the engine's FIFO adds the rest */
            double at = (double)(f - e->lat_frames) / bar, fr = at - floor(at) - 0.5;
            float v = fr >= 0 && fr < 0.002 ? 0.8f : 0.0f; in[2 * i] = in[2 * i + 1] = v;
        }
        eng_push_input(e, in, B); eng_render(e, out, B);
    }
    ok = eng_capture_ask(e, 1, 2, &r);
    T(ok && r.bars == 2 && fabs(r.b1 - 4) < 1e-9, "capture: two bars, up to the last line");
    while (ok && !eng_capture_ready(e, &r)) run(e, B, NULL);
    ok = ok && eng_capture_take(e, &r, &k) == 1;
    int at = -1; for (int i = 0; ok && i < k.len; i++) if (k.buf[2 * i] > 0.5f) { at = i; break; }
    printf("     the click at %d of 48000 (round trip %d)\n", at, comp);
    T(ok && k.synced && k.cycles == 2 && abs(at - 48000) < 100, "capture: played on the half, it lands on the half");
    if (ok) eng_take_put(e, 1, &k);
    run(e, 9600, NULL); T(e->trk[1].playing && e->trk[1].synced, "capture: it plays with the bar");
    T(eng_capture_ask(e, 2, 8, &r) && r.bars == 4, "capture: fewer bars when there aren't that many");
    while (!eng_capture_ready(e, &r)) run(e, B, NULL);
    run(e, 48000 * 45 / B * B, NULL); CapReq q; T(eng_capture_ask(e, 2, 1, &q), "capture: asked over silence");
    while (!eng_capture_ready(e, &q)) run(e, B, NULL);
    T(!eng_capture_take(e, &q, &k), "capture: silence isn't taken");
    rm(e);
}

static void test_scenes(void)
{
    Engine *e = mk(5); e->p[P_TEMPO_ON] = 1; e->p[P_TEMPO] = 240; float *dc = malloc(48000 * 8);
    for (int i = 0; i < 96000; i++) dc[i] = 0.25f;
    eng_set_buffer(e, 0, dc, 48000); free(dc); e->trk[0].playing = 1;
    e->trk[0].p[P_VOLUME] = 1; e->trk[0].p[P_PITCH] = 0; eng_scene_store(e, 0);
    e->trk[0].p[P_VOLUME] = 0.25f; e->p[P_MASTER] = 0.9f; eng_scene_store(e, 1);
    e->trk[0].p[P_PITCH] = 0; T(!eng_scene_recall(e, 3), "scenes: an empty one does nothing");
    run(e, 12032, NULL); eng_scene_recall(e, 0); run(e, B, NULL);
    T(e->trk[0].p[P_VOLUME] == 0.25f && e->scene_req == 0, "scenes: waits for the bar");
    double before = e->tr.phase; while (e->scene_req >= 0 && e->tr.phase < 5) { before = e->tr.phase; run(e, B, NULL); }
    T(e->trk[0].p[P_VOLUME] == 1 && floor(before) + 1 >= e->tr.phase - B * e->tr.rate - 1e-9 && e->tr.phase >= floor(before) + 1, "scenes: in on the bar line");
    T(e->p[P_MASTER] == 0.9f, "scenes: the master volume is left alone");
    e->p[P_SCENE_WHEN] = 1; eng_scene_recall(e, 1); run(e, B, NULL); T(e->trk[0].p[P_VOLUME] == 0.25f && e->scene_cur == 1, "scenes: or at once");
    rm(e);
}

/* Buttons wait: what is pressed goes in on the frame its beat or bar starts */
static void test_wait(void)
{
    enum { BAR = 48000, N = BAR * 5 };
    Engine *e = mk(5); e->p[P_TEMPO_ON] = 1; e->p[P_TEMPO] = 240; Track *t = &e->trk[0], *u = &e->trk[1];
    T(eng_later(e, 0, LT_MUTE, 1) == 0, "wait: off, nothing waits");
    e->p[P_WAIT] = 2; T(eng_later(e, 0, LT_MUTE, 1) == 0, "wait: no bar yet, nothing to wait for");
    float *dc = malloc(BAR * 8), *out = malloc(N * 8); for (int i = 0; i < 2 * BAR; i++) dc[i] = 0.25f;
    eng_set_buffer(e, 0, dc, BAR); eng_set_buffer(e, 1, dc, BAR); free(dc); t->playing = 1; u->p[P_VOLUME] = 0;
    run(e, 9 * B, NULL); T(e->tr.running && eng_wait_bars(e->p) == 1, "wait: for the bar");
    /* stopped: whole till the bar, gone right after it, wherever the blocks fall */
    double ph = e->tr.phase; int to = (int)lround((floor(ph) + 1 - ph) / e->tr.rate);
    T(eng_later(e, 0, LT_PLAY, 0) == 1 && t->playing, "wait: a stop waits"); run(e, to + 4 * B, out);
    int last = 0; for (int i = 0; i < to + 4 * B; i++) if (fabsf(out[2 * i] - out[0]) < 1e-3f * fabsf(out[0])) last = i;
    printf("     the bar at %d, whole till %d\n", to, last);
    T(!t->playing && abs(last - to) <= 4 && fabsf(out[2 * (to + 3 * B)]) < 1e-6f, "wait: it stops on the bar's own frame");
    T(!t->later.on, "wait: ... once");
    /* pressed twice: called off */
    T(eng_later(e, 0, LT_PLAY, 0) == 1 && eng_later(e, 0, LT_PLAY, 0) == 2, "wait: a second press calls it off"); run(e, BAR + B, NULL); T(!t->playing, "wait: ... and it stays stopped");
    /* several at once, a track's and the master's */
    eng_later(e, 0, LT_PLAY, 0); eng_later(e, 0, LT_REVERSE, 1); eng_later(e, 0, LT_FX, 0); eng_later(e, 1, LT_MUTE, 1); eng_later(e, CD_TRACKS, LT_SCATTER, SC_REVERSE);
    run(e, B, NULL); T(!t->playing && t->p[P_REVERSE] == 0 && e->p[P_MSC_MODE] == SC_OFF, "wait: several wait together"); run(e, BAR + B, NULL);
    T(t->playing && t->p[P_REVERSE] == 1 && t->p[P_FX_SEND] == 0 && u->p[P_MUTE] == 1 && e->p[P_MSC_MODE] == SC_REVERSE, "wait: ... and come in together");
    e->p[P_MSC_MODE] = 0; t->p[P_REVERSE] = 0;
    /* each length, on its own line */
    int ok = 1; static const double len[] = { 0, 0.25, 1, 2, 4 };
    for (int w = 1; w <= 4; w++) {
        e->p[P_WAIT] = w; ok &= eng_wait_bars(e->p) == len[w];
        run(e, 7 * B, NULL); float want = !t->p[P_MUTE]; double line = (floor(e->tr.phase / len[w] + 1e-9) + 1) * len[w], before = e->tr.phase;
        ok &= eng_later(e, 0, LT_MUTE, want) == 1;
        while (t->p[P_MUTE] != want && e->tr.phase < line + 1) { before = e->tr.phase; run(e, B, NULL); }
        ok &= before <= line + 1e-9 && e->tr.phase >= line && e->tr.phase - line <= B * e->tr.rate + 1e-9;
    }
    T(ok, "wait: the beat, 1, 2 and 4 bars, each on its line");
    /* turned by hand meanwhile, stopped, switched off, erased */
    e->p[P_WAIT] = 4; eng_later(e, 0, LT_FX, 1); t->p[P_FX_SEND] = 0.5f; eng_later_drop(e, 0, P_FX_SEND); run(e, 5 * BAR, NULL); T(t->p[P_FX_SEND] == 0.5f, "wait: a setting changed by hand stays");
    float m = t->p[P_MUTE]; eng_later(e, 0, LT_MUTE, !m); e->p[P_WAIT] = 0; run(e, B, NULL); T(t->p[P_MUTE] == !m, "wait: switched off, what waited is done");
    e->p[P_WAIT] = 4; t->playing = 1; eng_later(e, 0, LT_PLAY, 0); eng_erase(e, 0); run(e, 4 * B, NULL); T(!t->later.on && !t->len, "wait: an erased track waits for nothing");
    free(out); rm(e);
}

/* a window is a part of the bars: a quarter of four is a bar, and is still on it many bars later */
static void test_window(void)
{
    Engine *e = mk(20); e->p[P_TEMPO_ON] = 1; e->p[P_TEMPO] = 120; load(e, 0, 96000 * 4, 200, 0.2f); int ls, le;
    eng_loop_range(e, 0, &ls, &le); T(ls == 0 && le == 96000 * 4, "window: open, the whole take");
    e->trk[0].p[P_LOOP_START] = 0.5f; e->trk[0].p[P_LOOP_END] = 0.75f; eng_loop_range(e, 0, &ls, &le); T(ls == 96000 * 2 && le == 96000 * 3, "window: a quarter of four bars, the third bar");
    float far = 0; for (int i = 0; i < 24; i++) { run(e, 96000 / B * B, NULL); double d = e->trk[0].pos - 96000 * 2 - fmod(e->tr.phase, 1) * 96000; d = fabs(d); far = fmaxf(far, (float)fmin(d, 96000 - d)); }
    T(far < 2, "window: on the bar 24 bars later");
    /* moved while it plays, wherever it is: a crossfade, never a click */
    float worst = 0; static float o[4096 * 2];
    for (int i = 0; i < 40; i++) { e->trk[0].p[P_LOOP_START] = 0.25f * (float)(i * 7 % 4); e->trk[0].p[P_LOOP_END] = e->trk[0].p[P_LOOP_START] + (i & 1 ? 0.25f : 0.125f); run(e, 4096, o); worst = fmaxf(worst, step(o, 4096)); run(e, 5120, NULL); }
    printf("     biggest step %.3f\n", worst); T(worst < 0.012f, "window: no click when it moves"); e->trk[0].p[P_LOOP_START] = 0.5f;
    e->trk[0].p[P_LOOP_END] = 0.5f; eng_loop_range(e, 0, &ls, &le); T(le > ls && ls >= 0 && le <= 96000 * 4, "window: never empty");
    e->trk[0].p[P_LOOP_START] = e->trk[0].p[P_LOOP_END] = 1; eng_loop_range(e, 0, &ls, &le); T(le > ls && le <= 96000 * 4, "window: ... at the end either");
    rm(e);
}

static void test_tempo(void)
{
    Engine *e = mk(10); e->p[P_TEMPO_ON] = 1; e->p[P_TEMPO] = 120; static float o[96000 * 2 * 2];
    e->p[P_CLICK] = CLICK_ON; run(e, 96000, o);
    int n = 0, first = -1, last = -9999, even = 1;
    for (int i = 0; i < 96000; i++) if (fabsf(o[2 * i]) > 0.05f) { if (i - last > 4000) { if (n && abs(i - first - n * 24000) > 40) even = 0; if (!n) first = i; n++; } last = i; }
    T(n == 4 && even, "metronome: four even clicks to the bar at 120");
    e->p[P_CLICK] = CLICK_REC; run(e, 48000 / B * B, o); T(rms(o, 47000) < 1e-4, "metronome: Recording: silent otherwise");
    /* count-in: from nothing, one bar, then it records */
    e->p[P_COUNT_IN] = 1; eng_rec_button(e, 0);
    run(e, 90000 / B * B, o); T(e->trk[0].rec_state == ST_ARMED && rms(o, 80000) > 0.005, "count-in: counts a bar first");
    run(e, 9000, NULL); T(e->trk[0].rec_state == ST_REC, "count-in: then records");
    double ph = 0; push_tone(e, 96000, 300, 0.3f, &ph); eng_rec_button(e, 0); push_tone(e, 100000, 300, 0.3f, &ph);
    T(e->trk[0].len > 0 && e->trk[0].synced && fabs(e->tr.cyc - 96000) < 1e-6 && fabs(e->trk[0].cycles - round(e->trk[0].cycles)) < 1e-9, "set tempo: the first loop fits the bar, doesn't set it");
    /* a second one: counted over the bar left, the first plays on */
    double p0 = e->tr.phase; eng_rec_button(e, 1); run(e, B, NULL);
    T(e->tr.phase > p0 && e->trk[1].rec_state == ST_ARMED && e->trk[1].arm_cyc == floor(p0) + 1, "count-in: with a loop playing the bars go on");
    rm(e);
}

static void test_stretch(void)
{
    static float o[96000 * 2];
    double worst = 0, off = 0; float st = 0;
    static const float semis[] = { -12, -5, 3, 7, 12 };
    for (int s = 0; s < 5; s++) {
        Engine *e = mk(5); e->p[P_TEMPO_ON] = 1; e->p[P_TEMPO] = 240; load(e, 0, 48000, 220, 0.4f);
        e->trk[0].p[P_STRETCH] = 1; e->trk[0].p[P_PITCH] = semis[s]; run(e, 48128, NULL); run(e, 96000, o);
        double want = 220 * pow(2, semis[s] / 12), a = power(o, 48000, want), all = rms(o, 48000) * sqrt(2);
        printf("     %+3.0f st: %.3f of %.3f at %.0f Hz, step %.4f\n", semis[s], a, all, want, step(o, 48000));
        worst = fmax(worst, 1 - a / 0.4); st = fmaxf(st, step(o, 48000) / (float)(0.4 * 2 * M_PI * want / CD_SR));
        int ls, le; eng_loop_range(e, 0, &ls, &le);
        off = fmax(off, fabs(remainder(e->tr.phase * e->trk[0].cyc_rec - e->trk[0].pos, le - ls)));
        rm(e);
    }
    T(worst < 0.25, "time-stretch: the pitch asked for, at its level");
    T(st < 2.0f, "time-stretch: no clicks");
    printf("     off the bar by %.1f frames\n", off); T(off < 8, "time-stretch: still locked to the bar");
    /* a tempo twice as slow: the pitch stays */
    Engine *e = mk(5); e->p[P_TEMPO_ON] = 1; e->p[P_TEMPO] = 240; load(e, 0, 48000, 220, 0.4f); run(e, 4800, NULL);
    e->p[P_TEMPO] = 180; run(e, 9600, NULL); run(e, 48000 / B * B, o); double tape = power(o, 47000, 165);
    e->trk[0].p[P_STRETCH] = 1; run(e, 9600, NULL); run(e, 48000 / B * B, o); double str = power(o, 47000, 220);
    printf("     tape at 165 Hz %.3f, stretched at 220 Hz %.3f\n", tape, str);
    T(tape > 0.3 && str > 0.3, "time-stretch: follows the tempo at its own pitch (tape goes down with it)");
    rm(e);
}

static void test_eq(void)
{
    static float o[24000 * 2]; Engine *e = mk(5); load(e, 0, 48000, 100, 0.2f); run(e, 9600, NULL); run(e, 24000 / B * B, o);
    double flat = rms(o, 23000);
    e->trk[0].p[P_EQ_LOW] = -12; run(e, 9600, NULL); run(e, 24000 / B * B, o); double db = 20 * log10(rms(o, 23000) / flat);
    printf("     low -12: %.1f dB at 100 Hz\n", db); T(db < -7 && db > -13, "EQ: the low shelf");
    e->trk[0].p[P_EQ_LOW] = 0; e->trk[0].p[P_EQ_HIGH] = 12; run(e, 9600, NULL); run(e, 24000 / B * B, o);
    db = 20 * log10(rms(o, 23000) / flat); printf("     high +12: %.1f dB at 100 Hz\n", db); T(fabs(db) < 0.3, "EQ: the high shelf leaves the lows");
    e->trk[0].p[P_EQ_HIGH] = 0; e->trk[0].p[P_TFILT] = 0.6f; run(e, 9600, NULL); run(e, 24000 / B * B, o);
    T(rms(o, 23000) < flat * 0.1, "filter: high-pass to the right");
    e->trk[0].p[P_TFILT] = -0.3f; run(e, 9600, NULL); run(e, 24000 / B * B, o); T(fabs(rms(o, 23000) / flat - 1) < 0.05, "filter: low-pass to the left lets lows by");
    e->trk[0].p[P_TFILT] = 0; run(e, 9600, NULL); run(e, 24000 / B * B, o); T(fabs(rms(o, 23000) / flat - 1) < 5e-3 && !e->trk[0].eq.f_on, "filter: off again");
    rm(e);
}

static void test_glue(void)
{
    static float o[48000 * 2]; double lv[2][2];
    for (int q = 0; q < 2; q++)
        for (int g = 0; g < 2; g++) {
            Engine *e = mk(5); load(e, 0, 48000, 440, q ? 0.05f : 0.7f); e->p[P_GLUE] = g ? 0.6f : 0; run(e, 48000 * 2, NULL); run(e, 48000 / B * B, o);
            lv[q][g] = 20 * log10(rms(o, 47000)); if (!q && g) T(step(o, 47000) < 0.06f, "glue: smooth");
            rm(e);
        }
    printf("     loud %.1f -> %.1f dB, quiet %.1f -> %.1f dB\n", lv[0][0], lv[0][1], lv[1][0], lv[1][1]);
    T((lv[0][0] - lv[1][0]) - (lv[0][1] - lv[1][1]) > 5, "glue: loud and quiet closer together");
}

/* MIXDOWN is the same as what is heard, with all of it on */
static void test_mix(void)
{
    Engine *e = mk(5); e->p[P_TEMPO_ON] = 1; e->p[P_TEMPO] = 240; load(e, 0, 48000, 220, 0.3f);
    e->trk[0].p[P_STRETCH] = 1; e->trk[0].p[P_PITCH] = 5; e->trk[0].p[P_EQ_LOW] = 6; e->trk[0].p[P_TFILT] = -0.2f; e->p[P_GLUE] = 0.5f;
    static float o[48000 * 2]; run(e, 96000, NULL); run(e, 48000 / B * B, o);
    static Mixdown m; memset(&m, 0, sizeof m); int n = eng_mix_begin(e, &m, 48000 * 5);
    float *x = calloc((size_t)(n > 0 ? n : 1), 8); float *st[CD_TRACKS] = { NULL }; int d = 0; while (n > 0 && d < n) { int k = n - d > 4096 ? 4096 : n - d; eng_mix_render(e, &m, x + 2 * d, st, k); d += k; }
    printf("     live %.4f, mixdown %.4f\n", rms(o, 47000), rms(x, n));
    T(n > 40000 && fabs(20 * log10(rms(o, 47000) / rms(x, n))) < 0.7, "mixdown: stretch, EQ and glue in it");
    T(fabs(power(o, 47000, 220 * pow(2, 5 / 12.)) / power(x, 47000, 220 * pow(2, 5 / 12.)) - 1) < 0.15, "mixdown: at the same pitch");
    free(x); eng_mix_end(&m); rm(e);
}

/* found in review: a bar left over from an erased loop, and a phase left over from it */
static void test_leftovers(void)
{
    Engine *e = mk(20); double ph = 0; CapReq r; Take k;
    eng_rec_button(e, 0); push_tone(e, 48000, 300, 0.3f, &ph); eng_rec_button(e, 0); push_tone(e, 48000 * 6, 300, 0.3f, &ph);
    T(e->tr.phase > 4 && eng_bar_used(e), "leftovers: a first loop's bar"); eng_erase(e, 0); run(e, 96000, NULL);
    T(!eng_bar_used(e) && e->tr.cyc > 0, "leftovers: erased, nothing is on it"); push_tone(e, 70000, 440, 0.3f, &ph); run(e, 9600, NULL);
    int ok = eng_capture_ask(e, 0, 2, &r) && !r.bars && eng_capture_take(e, &r, &k) == 1; T(ok && abs(k.len - 70000) < 7000 && !k.synced, "capture: not cut to an erased loop's bar"); if (ok) eng_take_drop(&k);
    /* track 2 armed with a count-in while the first loop records: the bars start again at its end */
    e->p[P_COUNT_IN] = 1; eng_rec_button(e, 0); push_tone(e, 24000, 300, 0.3f, &ph); eng_rec_button(e, 1); push_tone(e, 24000, 300, 0.3f, &ph);
    T(e->trk[1].rec_state == ST_ARMED && e->trk[0].rec_state == ST_REC, "count-in: armed during the first loop"); eng_rec_button(e, 0); push_tone(e, 48000 * 3 / 2, 300, 0.3f, &ph);
    T(e->trk[1].rec_state == ST_REC, "count-in: ... starts a bar after it, not at the old bar number");
    rm(e);
    /* decay Always writes to the loop all the time: it can still be saved */
    e = mk(5); load(e, 0, 48000, 220, 0.3f); e->trk[0].p[P_DECAY] = 0.1f; e->trk[0].p[P_DECAY_MODE] = 1; for (int i = 0; i < 20; i++) { eng_ui_tick(e); run(e, 4800, NULL); }
    T(e->trk[0].writing && sess_steady(e), "autosave: a loop that only fades can be saved");
    e->trk[0].overdub = 1; T(!sess_steady(e), "autosave: not one being overdubbed"); e->trk[0].overdub = 0;
    uint32_t ed = e->trk[0].edit; run(e, 4800, NULL); T(e->trk[0].edit == ed, "autosave: fading isn't a change to save again");
    rm(e);
}

static const char *names[P_COUNT]; static char nbuf[P_COUNT][16];
static float same(int id, float v) { (void)id; return v; }
static int wavs(const char *dir) { DIR *d = opendir(dir); int n = 0; struct dirent *f; while (d && (f = readdir(d))) n += strstr(f->d_name, ".wav") != NULL; if (d) closedir(d); return n; }
static void autosave(Engine *e, int want) { static SessSnap s; int err = 1; float secs; sess_snap(e, &s); sess_auto_save(&s); for (int i = 0; i < 2000 && !sess_auto_result(&err, &secs); i++) usleep(1000); T(err == want, "autosave: written"); }

static void test_session(void)
{
    for (int i = 0; i < P_COUNT; i++) { snprintf(nbuf[i], sizeof nbuf[i], "k%d", i); names[i] = nbuf[i]; }
    sess_setup(names, same);
    char root[] = "/tmp/conduit_sess_XXXXXX", dir[200], p[600]; if (!mkdtemp(root)) { T(0, "session: a folder"); return; }
    snprintf(dir, sizeof dir, "%s/ONE", root);
    Engine *e = mk(5); e->p[P_TEMPO_ON] = 1; e->p[P_TEMPO] = 173.3f; load(e, 0, 48000, 220, 1.7f); load(e, 2, 30000, 330, 0.2f);
    e->trk[0].p[P_PITCH] = 3; e->trk[2].p[P_SC_MODE] = 2; e->trk[2].p[P_EQ_LOW] = 4.5f; e->p[P_DRIVE] = 0.35f; e->trk[2].p[P_MV1_TO] = 4; e->trk[2].p[P_MV2_DEPTH] = -0.7f; e->p[P_FMV_TO] = 3; eng_scene_store(e, 1); e->trk[0].p[P_VOLUME] = 0.123f; e->p[P_IN_GAIN] = 6;
    run(e, 9600, NULL); e->trk[2].p[P_SYNC] = 1;
    static SessSnap s; static SessLoad l; sess_snap(e, &s);
    T(sess_any(&s) && sess_steady(e) && !sess_write(e, &s, dir, NULL) && wavs(dir) == 2, "session: written, a WAV a take");
    Engine *f = mk(5); load(f, 1, 9999, 100, 0.1f); f->trk[1].playing = 1;
    T(!sess_read(f, dir, &l) && l.tracks == 2, "session: read back"); sess_put(f, &l);
    int ok = 1; for (int k = 0; k < 4; k++) ok &= f->trk[k].len == e->trk[k].len && (!e->trk[k].len || (sum(f, k) == sum(e, k) && f->trk[k].synced == e->trk[k].synced && f->trk[k].phase0 == e->trk[k].phase0 && f->trk[k].cyc_rec == e->trk[k].cyc_rec)) && !memcmp(f->trk[k].p, e->trk[k].p, sizeof e->trk[k].p);
    T(ok, "session: every take (past full scale too), its place and its settings, exactly");
    T(f->p[P_DRIVE] == 0.35f && f->p[P_TEMPO] == 173.3f && fabs(f->tr.cyc - e->tr.cyc) < 1e-9 && f->p[P_IN_GAIN] == 0, "session: the effects and the bar, not the input's gain");
    ok = 1; for (int k = 0; k < 4; k++) for (int i = 0; i < P_TRACK_N; i++) if (eng_scene_param(i)) ok &= f->scene[1].t[k][i] == e->scene[1].t[k][i];
    T(ok && f->scene[1].used && !f->scene[0].used && f->scene[1].g[P_DRIVE] == 0.35f, "session: the scenes");
    T(f->trk[2].p[P_MV1_TO] == 4 && f->trk[2].p[P_MV2_DEPTH] == -0.7f && f->p[P_FMV_TO] == 3 && f->scene[1].t[2][P_MV1_TO] == 4 && f->scene[1].g[P_FMV_TO] == 3, "session: the moves");
    /* one from before there were moves: none, whatever is on now */
    { char cmd[900]; snprintf(cmd, sizeof cmd, "sed -i -E '/(^|_)k%d=/d' %s/session.txt", P_FMV_TO, dir); if (system(cmd)) {} }
    T(!sess_read(f, dir, &l), "session: an old one"); sess_put(f, &l); T(f->p[P_FMV_TO] == 0 && f->scene[1].g[P_FMV_TO] == 0, "session: ... has no effects move"); eng_ui_tick(f);
    T(!eng_undo_count(f, 0) && !eng_undo_count(f, 1) && !f->trk[0].playing, "session: opens stopped, nothing to undo");
    eng_ui_tick(f);
    /* saved again over itself, then a save that fails: the one there stays */
    T(!sess_write(e, &s, dir, NULL) && wavs(dir) == 2, "session: saved over, the old takes gone");
    s.edit[2]++; T(sess_write(e, &s, dir, NULL) == -1 && wavs(dir) == 2 && !sess_read(f, dir, &l) && l.tracks == 2, "session: a save that fails leaves the one there"); sess_drop(&l);
    /* saved again by name: only what changed is written, and an opened one's takes are there already */
    int nw = -1; sess_snap(e, &s); T(!sess_write(e, &s, dir, &nw) && nw == 0 && wavs(dir) == 2, "session: nothing changed, nothing written");
    eng_swap(e, 0, 1); sess_snap(e, &s); T(!sess_write(e, &s, dir, &nw) && nw == 0, "session: ... nor for a swap"); eng_swap(e, 0, 1);
    load(e, 2, 31000, 200, 0.2f); sess_snap(e, &s); T(!sess_write(e, &s, dir, &nw) && nw == 1 && wavs(dir) == 2, "session: one loop changed, one written");
    T(!sess_read(f, dir, &l), "session: ... reads back"); sess_put(f, &l); T(sum(f, 0) == sum(e, 0) && sum(f, 2) == sum(e, 2) && f->trk[2].len == 31000, "session: ... both as they are");
    f->p[P_DRIVE] = 0.9f; f->trk[0].p[P_VOLUME] = 0.6f; sess_snap(f, &s); T(!sess_write(f, &s, dir, &nw) && nw == 0, "session: opened, only the mix changed: no loop written");
    f->trk[0].p[P_DECAY] = 0.1f; f->trk[0].p[P_DECAY_MODE] = 1; f->trk[0].playing = 1; for (int i = 0; i < 5; i++) { eng_ui_tick(f); run(f, 4800, NULL); }
    sess_snap(f, &s); T(!sess_write(f, &s, dir, &nw) && nw == 1, "session: a loop that has faded is written"); f->trk[0].playing = 0; f->trk[0].p[P_DECAY] = 0; run(f, 9600, NULL);
    sess_snap(f, &s); snprintf(p, sizeof p, "%s/OTHER", root); T(!sess_write(f, &s, p, &nw) && nw == 2 && wavs(dir) == 2, "session: another name: all of it"); sess_delete(p);
    T(!sess_write(f, &s, dir, &nw) && nw == 2, "session: ... and back to the first");
    { DIR *d = opendir(dir); struct dirent *q; while (d && (q = readdir(d))) if (strstr(q->d_name, ".wav")) { snprintf(p, sizeof p, "%s/%s", dir, q->d_name); break; } if (d) closedir(d); if (truncate(p, 100)) {} }
    T(!sess_write(f, &s, dir, &nw) && nw == 1 && !sess_read(f, dir, &l), "session: a take cut short on the card is written again"); sess_drop(&l);
    sess_room_kb = 65536 + 300; T(sess_read(f, dir, &l) == ENOMEM && f->trk[0].len == e->trk[0].len, "session: no room for it: refused, what is loaded stays");
    sess_room_kb = 65536 + 800; T(!sess_read(f, dir, &l), "session: just enough"); sess_drop(&l); sess_room_kb = -1;
    eng_ui_tick(f);
    /* cut short: refused, not half opened */
    snprintf(p, sizeof p, "%s/session.txt", dir); struct stat st; stat(p, &st); if (truncate(p, st.st_size - 8)) {} T(sess_read(f, dir, &l) != 0, "session: a cut-off file is refused");
    T(!sess_delete(dir) && access(dir, F_OK), "session: deleted, its folder too");

    /* the autosave */
    T(!sess_auto_begin(e, root), "autosave: none before"); T(sess_auto_due(e), "autosave: due"); autosave(e, 0); T(!sess_auto_due(e), "autosave: then not, until something changes");
    snprintf(dir, sizeof dir, "%s/" SESS_AUTO, root); struct stat w0, w1; snprintf(p, sizeof p, "%s/take1_1.wav", dir); stat(p, &w0);
    e->trk[0].p[P_PAN] = 0.5f; T(sess_auto_due(e), "autosave: a setting changed"); autosave(e, 0); stat(p, &w1); T(w0.st_ino == w1.st_ino && wavs(dir) == 2, "autosave: the takes not written again");
    eng_swap(e, 0, 2); T(sess_auto_due(e), "autosave: two tracks swapped"); autosave(e, 0); stat(p, &w1); T(w0.st_ino == w1.st_ino && w0.st_mtime == w1.st_mtime && wavs(dir) == 2, "autosave: ... the same files");
    T(!sess_read(f, dir, &l), "autosave: ... read back"); sess_put(f, &l); T(f->trk[0].len == e->trk[0].len && f->trk[2].len == e->trk[2].len && sum(f, 0) == sum(e, 0) && sum(f, 2) == sum(e, 2), "autosave: ... each on its new track");
    eng_swap(e, 0, 2); autosave(e, 0);
    eng_erase(e, 0); run(e, 9600, NULL); autosave(e, 0); T(wavs(dir) == 1, "autosave: an erased take goes"); eng_undo(e, 0);
    static SessSnap z; sess_snap(e, &z); sess_auto_end(&z); T(wavs(dir) == 2, "autosave: one last on the way out");
    T(sess_auto_begin(e, root) == 1, "autosave: kept as LAST at the next start"); sess_snap(e, &z); sess_auto_same(&z); T(!sess_auto_due(e), "autosave: LAST opened, nothing to keep yet"); sess_auto_end(&z); T(access(dir, F_OK), "autosave: ... nor on the way out");
    SessInfo in[8]; int n = sess_list(root, in, 8); T(n == 1 && !strcmp(in[0].name, SESS_LAST) && in[0].tracks == 2, "session: listed");
    snprintf(dir, sizeof dir, "%s/" SESS_LAST, root); T(!sess_read(f, dir, &l), "autosave: LAST opens"); sess_put(f, &l); T(f->trk[0].len == e->trk[0].len && sum(f, 0) == sum(e, 0), "autosave: with what was there");
    sess_delete(dir); T(!rmdir(root), "session: nothing left behind");
    rm(e); rm(f);
}

int main(void)
{
    test_redo(); test_multiply(); test_copy_swap(); test_capture(); test_scenes(); test_wait(); test_window(); test_tempo();
    test_stretch(); test_eq(); test_glue(); test_mix(); test_leftovers(); test_session();
    printf("\n%d failed\n", fails);
    return fails != 0;
}
