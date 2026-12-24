/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Unit tests for the moves (src/motion.c, and what the engine does with them, live and in a mixdown) and
 * for scenes that glide in (ASan/UBSan). */
#include "../src/dsp.h"
#include "../src/motion.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define T(c, msg) do { if (c) printf("ok   %s\n", msg); else { printf("FAIL %s\n", msg); fails++; } } while (0)
#define B 256
#define BAR 48000   /* 240 BPM, 4 beats */

static double clk;
static double now(void) { return clk; }
static float inl;   /* what comes in: this level */

/* a looper at 240 BPM (a bar a second) with a loop of n frames in track 1, playing */
static Engine *mk(const float *s, int n)
{
    Engine *e = calloc(1, sizeof *e); if (eng_init(e, 9)) exit(2);
    e->now = now; e->p[P_TEMPO_ON] = 1; e->p[P_TEMPO] = 240; e->trk[0].p[P_VOLUME] = 1; e->trk[0].p[P_FX_SEND] = 0;
    eng_set_buffer(e, 0, s, n); e->trk[0].playing = 1;
    return e;
}
static void rm(Engine *e) { eng_free(e); free(e); }
static void run(Engine *e, int frames, float *keep)
{
    float in[B * 2], out[B * 2];
    for (int i = 0; i < 2 * B; i++) in[i] = inl;
    for (int d = 0; d < frames; d += B) {
        eng_push_input(e, in, B); eng_render(e, out, B); clk += (double)B / CD_SR;
        if (keep) memcpy(keep + 2 * d, out, sizeof(float) * 2 * (size_t)(frames - d < B ? frames - d : B));
    }
}
/* on to the start of every nth bar */
static void on_bar(Engine *e, int n) { while (fmod(e->tr.phase, n) > 0.01) run(e, B, NULL); }
static float *sine(int n, double hz, float amp)
{
    float *s = malloc(sizeof(float) * 2 * (size_t)n);
    for (int i = 0; i < n; i++) s[2 * i] = s[2 * i + 1] = amp * (float)(hz > 0 ? sin(2 * M_PI * hz * i / CD_SR) : 1);
    return s;
}
static void move(float *mp, int to, int shape, int rate, float depth) { mp[0] = (float)to; mp[1] = (float)shape; mp[2] = (float)rate; mp[3] = depth; }
static float most(const float *s, int n) { float m = -9; for (int i = 0; i < n; i++) m = fmaxf(m, s[2 * i]); return m; }
static float least(const float *s, int n) { float m = 9; for (int i = 0; i < n; i++) m = fminf(m, s[2 * i]); return m; }
static float step(const float *s, int n) { float m = 0; for (int i = 1; i < n; i++) m = fmaxf(m, fabsf(s[2 * i] - s[2 * i - 2])); return m; }
/* rising zero crossings a second */
static double hz_of(const float *s, int n) { int c = 0, a = -1, b = 0; for (int i = 1; i < n; i++) if (s[2 * i - 2] < 0 && s[2 * i] >= 0) { if (a < 0) a = i; else c++; b = i; } return c ? (double)c * CD_SR / (b - a) : 0; }
static float buf[BAR * 40 * 2];

static void test_shapes(void)
{
    int ok = 1, same = 1; float lo[MV_SHAPES], hi[MV_SHAPES];
    for (int s = 0; s < MV_FOLLOW; s++) {
        lo[s] = 9; hi[s] = -9;
        for (int i = 0; i < 4000; i++) { float v = mv_shape(s, 3, i * 0.013); lo[s] = fminf(lo[s], v); hi[s] = fmaxf(hi[s], v); same &= v == mv_shape(s, 3, i * 0.013); }
        ok &= lo[s] >= -1.0001f && hi[s] <= 1.0001f && hi[s] - lo[s] > 0.9f;
    }
    T(ok, "shapes: each within -1..1, and using it"); T(same, "shapes: the same every time");
    T(mv_shape(MV_RANDOM, 1, 5.2) != mv_shape(MV_RANDOM, 2, 5.2), "shapes: two tracks' random ones differ");
    T(fabsf(mv_shape(MV_DRIFT, 1, 6.9999) - mv_shape(MV_DRIFT, 1, 7.0001)) < 0.01f, "shapes: drift has no steps");
    T(mv_bars(0) == 16 && mv_bars(4) == 1 && mv_bars(8) == 1 / 16. && mv_hz(MV_SYNCED) == 0.02f && mv_hz(MV_RATES - 1) == 8, "rates: 16 bars to 1/16, 0.02 to 8 Hz");
    float a[P_TRACK_N]; eng_default_track(a); a[P_LOOP_START] = 0; a[P_LOOP_END] = 0.25f; ok = 1;
    for (float by = -2; by <= 2; by += 0.01f) { float b[P_TRACK_N]; memcpy(b, a, sizeof b); mv_put_window(b, by); ok &= b[P_LOOP_START] >= 0 && b[P_LOOP_END] <= 1.0001f && fabsf(b[P_LOOP_END] - b[P_LOOP_START] - 0.25f) < 1e-5f; }
    T(ok, "window: always inside the take, as long as it was");
}

static void test_track(void)
{
    float *dc = sine(BAR * 4, 0, 0.25f); Engine *e = mk(dc, BAR * 4); float *mp = e->trk[0].p + P_MV1_TO;
    run(e, BAR, NULL); run(e, BAR, buf); float lev = most(buf, BAR); T(lev > 0.2f && lev - least(buf, BAR) < 0.01f, "nothing moving: level");
    move(mp, MV_VOLUME, MV_SINE, 4, 1); run(e, BAR, NULL); run(e, BAR, buf);
    T(fabsf(most(buf, BAR) - lev) < 0.01f && least(buf, BAR) < 0.02f, "volume: down to nothing, never over where it's set"); T(step(buf, BAR) < 0.005f, "volume: no steps in it");
    T(e->trk[0].p[P_VOLUME] == 1, "the setting itself isn't touched");
    /* on the bar: the sine's bottom is 3/4 of a bar in */
    on_bar(e, 1); run(e, BAR, buf); int at = 0; for (int i = 0; i < BAR; i++) if (buf[2 * i] < buf[2 * at]) at = i;
    T(abs(at - BAR * 3 / 4) < 1500, "volume: in time with the bar");
    move(mp, MV_VOLUME, MV_SQUARE, 8, 1); run(e, BAR, NULL); run(e, BAR, buf); T(step(buf, BAR) < 0.01f && least(buf, BAR) < 0.03f, "volume: a fast square chops without a click");
    move(mp, MV_VOLUME, MV_FOLLOW, 17, -1); inl = 0; run(e, BAR, NULL); run(e, BAR, buf); T(fabsf(most(buf, BAR) - lev) < 0.01f, "follow: nothing played, all of the loop");
    inl = 0.7f; run(e, BAR, NULL); run(e, BAR, buf); T(most(buf, BAR) < lev * 0.3f, "follow: playing pushes the loop down"); inl = 0; run(e, BAR, NULL); run(e, BAR, buf); T(fabsf(most(buf, BAR) - lev) < 0.01f, "follow: ... and it comes back");
    move(mp, MV_PAN, MV_SINE, 4, 1); run(e, BAR, NULL); run(e, BAR, buf); float d0 = 9, d1 = -9; for (int i = 0; i < BAR; i++) { float d = buf[2 * i + 1] - buf[2 * i]; d0 = fminf(d0, d); d1 = fmaxf(d1, d); }
    T(d0 < -0.15f && d1 > 0.15f, "pan: from side to side");
    mp[0] = 0; run(e, BAR, NULL); run(e, BAR, buf); T(most(buf, BAR) - least(buf, BAR) < 0.01f && e->trk[0].mv[0].out == 0, "off again: level");
    rm(e); free(dc);
}

static void test_pitch(void)
{
    float *s = sine(BAR * 4, 440, 0.25f);
    for (int st = 0; st < 2; st++) {
        Engine *e = mk(s, BAR * 4); e->trk[0].p[P_STRETCH] = (float)st; move(e->trk[0].p + P_MV2_TO, MV_PITCH, MV_SQUARE, 5, 1); run(e, BAR * 2, NULL);
        on_bar(e, 1); run(e, BAR / 2, buf);
        double up = hz_of(buf + 2 * 2000, 9000), dn = hz_of(buf + 2 * (BAR / 4 + 2000), 9000); printf("     %s: %.1f, %.1f Hz\n", st ? "stretched" : "tape", up, dn);
        T(up > 455 && up < 472 && dn > 408 && dn < 425, st ? "pitch, stretched: up and down by a semitone" : "pitch, tape: up and down by a semitone");
        /* a slow one for a long time: still on the bar when it stops */
        move(e->trk[0].p + P_MV2_TO, MV_PITCH, MV_DRIFT, 3, 1); double far = 0;
        for (int i = 0; i < 300; i++) { run(e, BAR / 4 / B * B, NULL); far = fmax(far, fabs(e->trk[0].wob)); }
        printf("     at most %.0f ms from its place\n", far / 48);
        T(st ? far == 0 : far > 100 && far < CD_SR * 0.07, st ? "pitch, stretched: never off its place" : "pitch, tape: wanders, but never far from the bar");
        e->trk[0].p[P_MV2_TO] = 0; run(e, BAR * 25, NULL);
        double el = fmod((e->tr.phase - e->trk[0].phase0) * e->trk[0].cyc_rec, BAR * 4), off = fabs(el - e->trk[0].pos); if (off > BAR * 2) off = BAR * 4 - off;
        T(e->trk[0].wob == 0 && off < 3, "pitch: off, it's exactly on the bar again");
        run(e, BAR, buf); T(fabs(hz_of(buf, BAR) - 440) < 1 && step(buf, BAR) < 0.02f, "pitch: ... at its own pitch");
        rm(e);
    }
    free(s);
}

/* a take of four bars, each a different level; a window of one bar moving over them */
static void test_window(void)
{
    float *s = malloc(BAR * 4 * 8); for (int i = 0; i < BAR * 4; i++) s[2 * i] = s[2 * i + 1] = 0.1f * (1 + i / BAR);
    Engine *e = mk(s, BAR * 4); e->trk[0].p[P_LOOP_END] = 0.25f; move(e->trk[0].p + P_MV1_TO, MV_WINDOW, MV_RANDOM, 4, 1);
    int seen = 0, inside = 1; float w = -9; int same = 1, turns = 0;
    for (int i = 0; i < 24 * BAR / B; i++) {
        run(e, B, NULL); int ls, le; eng_play_range(e, 0, &ls, &le); inside &= e->trk[0].pos_i >= ls - 1 && e->trk[0].pos_i <= le + CD_XFADE; seen |= 1 << (e->trk[0].pos_i / BAR);
        if (e->trk[0].win != w) { turns++; w = e->trk[0].win; }
    }
    T(seen == 15, "window: goes over the whole take"); T(inside, "window: plays inside where it is"); T(turns >= 20 && turns <= 26, "window: goes on once each time round"); printf("     %d turns\n", turns);
    double el = fmod((e->tr.phase - e->trk[0].phase0) * BAR, BAR); { double d = fabs(fmod(e->trk[0].pos, BAR) - el); same = fmin(d, BAR - d) < 3; } T(same, "window: the loop keeps its place in the bar");
    T(e->trk[0].p[P_LOOP_START] == 0 && e->trk[0].p[P_LOOP_END] == 0.25f, "window: as it was set");
    /* a smooth take, so any step is the window's */
    for (int i = 0; i < BAR * 4; i++) s[2 * i] = s[2 * i + 1] = 0.25f + 0.15f * (float)sin(2 * M_PI * i / (BAR * 4.)); 
    eng_set_buffer(e, 0, s, BAR * 4); e->trk[0].p[P_LOOP_END] = 0.25f; e->trk[0].playing = 1; run(e, BAR * 2, NULL);
    run(e, BAR * 8, buf); T(step(buf, BAR * 8) < 0.01f, "window: no click where it moves");
    e->trk[0].p[P_REVERSE] = 1; run(e, BAR * 2, NULL); run(e, BAR * 8, buf); T(step(buf, BAR * 8) < 0.01f && least(buf, BAR * 8) > 0.05f, "window: nor backwards");
    e->trk[0].p[P_REVERSE] = 0; e->trk[0].p[P_SYNC] = SYNC_FREE; run(e, BAR, NULL); turns = 0;
    for (int i = 0; i < 12 * BAR / B; i++) { run(e, B, NULL); if (e->trk[0].win != w) { turns++; w = e->trk[0].win; } } T(turns >= 9 && turns <= 14, "window: a free loop's too");
    rm(e); free(s);
}

static void test_fx(void)
{
    float *s = sine(BAR, 3000, 0.25f); Engine *e = mk(s, BAR); e->trk[0].p[P_FX_SEND] = 1; e->p[P_FILT_MODE] = 1; e->p[P_CUTOFF] = 0.6f;
    move(e->p + P_FMV_TO, FMV_CUTOFF, MV_SINE, 4, 0.4f); run(e, BAR * 2, NULL); on_bar(e, 1); run(e, BAR, buf);
    float hi = most(buf + 2 * (BAR / 4 - 1000), 2000), lo = most(buf + 2 * (BAR * 3 / 4 - 1000), 2000); T(hi > 0.2f && lo < 0.03f, "effects: the filter opens and closes with the bar"); T(e->p[P_CUTOFF] == 0.6f, "effects: the setting isn't touched");
    e->p[P_FILT_MODE] = 0; e->p[P_DLY_TIME] = 200; e->p[P_DLY_FB] = 0; move(e->p + P_FMV_TO, FMV_DLY_MIX, MV_SINE, MV_RATES - 1, 1); run(e, BAR, NULL);
    float *z = sine(BAR, 0, 0.2f); eng_set_buffer(e, 0, z, BAR); e->trk[0].playing = 1; run(e, BAR * 2, NULL); run(e, BAR, buf); T(most(buf, BAR) > 0.3f && step(buf, BAR) < 0.002f, "effects: a fast move of the delay's mix isn't heard as steps");
    move(e->p + P_FMV_TO, FMV_VERB, MV_SINE, MV_RATES - 1, 1); run(e, BAR, buf); T(isfinite(most(buf, BAR)), "effects: the reverb's level");
    e->p[P_DLY_SYNC] = 3; e->p[P_DLY_MIX] = 0.5f; move(e->p + P_FMV_TO, FMV_DLY_TIME, MV_TRIANGLE, 4, 0.5f); float a = 1e9, b = 0; for (int i = 0; i < 400; i++) { run(e, B, NULL); a = fminf(a, e->fx.dly_time_s); b = fmaxf(b, e->fx.dly_time_s); }
    T(a > BAR / 4 * 0.68f && a < BAR / 4 * 0.85f && b < BAR / 4 * 1.44f && b > BAR / 4 * 1.2f, "effects: the delay's time around its place on the bar");
    rm(e); free(s); free(z);
}

/* scatter's random picks: a move on Amount changes how many, never one that's playing */
static void test_scatter(void)
{
    float *s = sine(BAR, 200, 0.25f); Engine *e = mk(s, BAR); float *p = e->trk[0].p; p[P_SC_MODE] = SC_CHOP; p[P_SC_TRIG] = SC_TRIG_RANDOM; p[P_SC_DIV] = SC_SZ_8; p[P_SC_AMOUNT] = 0.5f; p[P_SC_BARS] = 3;
    move(p + P_MV1_TO, MV_AMOUNT, MV_SINE, 7, 1); run(e, BAR, NULL); long g = -1; int hit = 0, held = 1, hits = 0, n = 0;
    for (int i = 0; i < 8 * BAR / 32; i++) { float in[64] = { 0 }, o[64]; eng_push_input(e, in, 32); eng_render(e, o, 32); clk += 32. / CD_SR; Scatter *sc = &e->trk[0].sc; if (sc->cg != g) { g = sc->cg; hit = sc->c_hit; hits += hit; n++; } else held &= sc->c_hit == hit; }
    T(held && n > 50 && hits > 5 && hits < n - 5, "scatter: a step keeps its choice while Amount moves"); rm(e); free(s);
}

static int mixdown(Engine *e, Mixdown *m, int max)
{
    memset(m, 0, sizeof *m); int n = eng_mix_begin(e, m, max); float *st[CD_TRACKS] = { NULL };
    for (int d = 0; d < n; d += 1000) eng_mix_render(e, m, buf + 2 * d, st, n - d < 1000 ? n - d : 1000);
    eng_mix_end(m); return n;
}
static void test_mixdown(void)
{
    static Mixdown m; static float live[BAR * 4 * 2]; float *dc = sine(BAR, 0, 0.25f); Engine *e = mk(dc, BAR); float *mp = e->trk[0].p + P_MV1_TO;
    T(mixdown(e, &m, BAR * 40) == BAR, "mixdown: a bar's loop, a bar");
    move(mp, MV_VOLUME, MV_SINE, 2, 1); run(e, BAR, NULL); on_bar(e, 4); double ph = fmod(e->tr.phase, 4); run(e, BAR * 4, live);
    int n = mixdown(e, &m, BAR * 40); T(n == BAR * 4, "mixdown: long enough for the move to come round"); float dev = 0; int o = (int)(ph * BAR); for (int i = 0; i + o < n; i++) dev = fmaxf(dev, fabsf(live[2 * i] - buf[2 * (i + o)])); printf("     apart by %.4f\n", dev); T(dev < 0.01f, "mixdown: as live");
    T(fabsf(buf[0] - buf[2 * (n - 1)]) < 0.003f, "mixdown: goes round without a seam");
    move(mp, MV_VOLUME, MV_RANDOM, 4, 1); T(mixdown(e, &m, BAR * 40) == BAR * 8, "mixdown: a random one gets eight goes");
    mp[0] = 0; move(e->p + P_FMV_TO, FMV_CUTOFF, MV_SINE, 1, 0.5f); T(mixdown(e, &m, BAR * 40) == BAR * 8, "mixdown: the effects' move too"); e->p[P_FMV_TO] = 0; rm(e);
    float *hiss = sine(BAR, 3000, 0.25f); e = mk(hiss, BAR); e->trk[0].p[P_FX_SEND] = 1; e->p[P_FILT_MODE] = 1; e->p[P_CUTOFF] = 0.6f; move(e->p + P_FMV_TO, FMV_CUTOFF, MV_SINE, 4, 0.4f); run(e, B, NULL);
    mixdown(e, &m, BAR * 40); T(most(buf + 2 * (BAR / 4 - 1000), 2000) > 0.2f && most(buf + 2 * (BAR * 3 / 4 - 1000), 2000) < 0.03f, "mixdown: ... and is heard in it"); rm(e); free(hiss);
    float *s = sine(BAR * 4, 300, 0.25f); e = mk(s, BAR * 4); mp = e->trk[0].p + P_MV1_TO; move(mp, MV_PITCH, MV_SINE, 2, 0.5f); run(e, B, NULL); n = mixdown(e, &m, BAR * 40);
    printf("     %d, step %.4f, seam %.4f\n", n, step(buf, n), buf[0] - buf[2 * (n - 1)]); T(n == BAR * 4 && step(buf, n) < 0.02f && fabsf(buf[0] - buf[2 * (n - 1)]) < 0.03f, "mixdown: the pitch pulled about, no seam");
    e->trk[0].p[P_LOOP_END] = 0.25f; move(mp, MV_WINDOW, MV_RANDOM, 4, 1); n = mixdown(e, &m, BAR * 40); printf("     %d, step %.4f\n", n, step(buf, n)); T(n == BAR * 8 && step(buf, n) < 0.03f, "mixdown: the window moving, no click");
    rm(e); free(s); free(dc);
}

static void to_bar(Engine *e) { while (e->scene_req >= 0) run(e, B, NULL); }
static void test_glide(void)
{
    float *dc = sine(BAR, 0, 0.25f); Engine *e = mk(dc, BAR); eng_set_buffer(e, 1, dc, BAR); eng_set_buffer(e, 2, dc, BAR); float *t = e->trk[0].p;
    e->trk[1].p[P_MUTE] = 1; e->trk[1].p[P_VOLUME] = 1; e->trk[2].p[P_VOLUME] = 0.8f; e->p[P_CUTOFF] = 1; t[P_SC_MODE] = 0; eng_scene_store(e, 0);
    t[P_VOLUME] = 0.2f; e->trk[1].p[P_MUTE] = 0; e->trk[2].p[P_MUTE] = 1; e->p[P_CUTOFF] = 0.2f; e->p[P_BITS] = 8; t[P_SC_MODE] = 2; e->p[P_SCENE_GLIDE] = 4; eng_scene_store(e, 1);
    e->p[P_SCENE_WHEN] = 1; e->p[P_SCENE_GLIDE] = 0; eng_scene_recall(e, 0); run(e, B, NULL); T(!e->glide.on && t[P_VOLUME] == 1, "glide: off, all at once"); e->p[P_SCENE_WHEN] = 0;
    e->p[P_SCENE_GLIDE] = 4; T(eng_glide_bars(e->p) == 4, "glide: over four bars"); run(e, BAR / 3, NULL); eng_scene_recall(e, 1); run(e, B, NULL); T(t[P_VOLUME] == 1 && !e->glide.on, "glide: waits for the bar"); to_bar(e);
    double b0 = e->tr.phase; T(e->glide.on && e->scene_cur == 1 && b0 - floor(b0) < 0.01, "glide: starts on it"); run(e, BAR, NULL);
    T(fabsf(t[P_VOLUME] - 0.8f) < 0.01f && fabsf(e->p[P_CUTOFF] - 0.8f) < 0.01f && e->p[P_BITS] == 14 && t[P_SC_MODE] == 0, "glide: a quarter of the way after a bar, switches not yet");
    T(e->trk[1].p[P_MUTE] == 0 && fabsf(e->trk[1].p[P_VOLUME] - 0.25f) < 0.01f && e->trk[2].p[P_MUTE] == 0 && fabsf(e->trk[2].p[P_VOLUME] - 0.6f) < 0.01f, "glide: a mute fades in, another out");
    e->p[P_CUTOFF] = 0.95f; run(e, BAR + B * 8, NULL); T(e->p[P_CUTOFF] == 0.95f, "glide: what's changed by hand stays"); T(t[P_SC_MODE] == 2, "glide: switches change half way");
    while (e->glide.on) run(e, B, NULL);
    double took = e->tr.phase - floor(b0); printf("     took %.3f bars\n", took); T(fabs(took - 4) < 0.02, "glide: there after four bars");
    T(t[P_VOLUME] == 0.2f && e->trk[2].p[P_MUTE] == 1 && e->trk[2].p[P_VOLUME] == 0.8f && e->trk[1].p[P_VOLUME] == 1 && e->p[P_BITS] == 8 && e->p[P_CUTOFF] == 0.95f, "glide: exactly the scene, but for that");
    eng_scene_recall(e, 0); to_bar(e); run(e, BAR * 2, NULL); float mid = t[P_VOLUME]; e->p[P_SCENE_WHEN] = 1; eng_scene_recall(e, 1); run(e, B, NULL); T(fabsf(t[P_VOLUME] - mid) < 0.02f && e->glide.on && e->glide.at < 0.01f, "glide: another scene from wherever it is");
    e->p[P_SCENE_GLIDE] = 0; eng_scene_recall(e, 0); run(e, B, NULL); T(!e->glide.on && t[P_VOLUME] == 1, "glide: cut short by one at once"); run(e, BAR, NULL);
    e->p[P_SCENE_GLIDE] = 1; t[P_SC_MODE] = 0; e->scene[1].t[0][P_SC_MODE] = 0; e->p[P_BITS] = 16; e->scene[1].g[P_BITS] = 16; eng_scene_recall(e, 1); run(e, BAR, buf); T(step(buf, BAR) < 0.003f && !e->glide.on, "glide: no steps in the sound");
    rm(e); free(dc);
}

int main(void)
{
    test_shapes(); test_track(); test_pitch(); test_window(); test_fx(); test_scatter(); test_mixdown(); test_glide();
    printf("\n%d failed\n", fails);
    return fails != 0;
}
