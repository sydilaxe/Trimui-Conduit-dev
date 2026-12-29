/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The multichannel routing (src/route.c) and the engine's lanes and track outputs (built with ASan/UBSan):
 * the layouts on 2, 4 and 8 channel interfaces, mono and pair inputs, lanes past out_ch dropped, inputs past
 * in_ch silent, and multichannel off giving exactly what brickio's stereo path gave. */
#include "../src/route.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define T(c, msg) do { if (c) printf("ok   %s\n", msg); else { printf("FAIL %s\n", msg); fails++; } } while (0)

#define FR 64
#define GUARD 1234.5f

/* a routing: one of the presets, every input MAIN IN, or the inputs given (UAR_IN_*) */
static UarRouting rt_of(int preset, const int in[CD_TRACKS])
{
    UarRouting u;
    route_default(&u);
    ROUTE_PRESETS[preset].fill(&u, CD_TRACKS);
    for (int k = 0; k < CD_TRACKS && in; k++) u.l[k].in = (unsigned char)in[k];
    return u;
}
static Route mk(int preset, const int in[CD_TRACKS], int in_ch, int out_ch, int in_pair, int out_pair)
{
    UarRouting u = rt_of(preset, in);
    Route r;
    route_build(&r, &u, in_ch, out_ch, in_pair, out_pair);
    return r;
}

/* the mix: L 0.1, R 0.2; track k: L 0.3 + k / 10, R its negative (so a mono sum of a track is 0, and
 * of L alone tells which track it is: tracks get L = R below where a sum is checked) */
static float mix[FR * 2], trk[FR * 2 * CD_TRACKS], out[FR * RT_MAXCH + 16];
static void fill_src(int tracks_equal_sides)
{
    for (int i = 0; i < FR; i++) {
        mix[2 * i] = 0.1f, mix[2 * i + 1] = 0.2f;
        for (int k = 0; k < CD_TRACKS; k++) {
            float v = 0.3f + 0.1f * (float)k;
            trk[(i * CD_TRACKS + k) * 2] = v;
            trk[(i * CD_TRACKS + k) * 2 + 1] = tracks_equal_sides ? v : 0.5f * v;
        }
    }
}
/* out zeroed for out_ch channels, and a guard after them: route_output must never touch it */
static void run_out(const Route *r, int out_ch, int with_trk)
{
    for (size_t i = 0; i < sizeof out / sizeof out[0]; i++) out[i] = GUARD;
    memset(out, 0, sizeof(float) * FR * (size_t)out_ch);
    route_output(r, mix, with_trk ? trk : NULL, out, out_ch, FR);
}
static int guard_ok(int out_ch)
{
    for (size_t i = (size_t)FR * (size_t)out_ch; i < sizeof out / sizeof out[0]; i++) if (out[i] != GUARD) return 0;
    return 1;
}
/* every frame of channel c is v */
static int chan_is(int out_ch, int c, float v)
{
    for (int i = 0; i < FR; i++) if (fabsf(out[i * out_ch + c] - v) > 1e-6f) return 0;
    return 1;
}

static void test_off(void)
{
    char m[160];
    for (int och = 1; och <= 8; och *= 2) {
        Route r = mk(ROUTE_MIX_ONLY, NULL, 2, och, 0, 0);
        fill_src(0);
        run_out(&r, och, 1);
        int ok = guard_ok(och);
        if (och == 1) ok = ok && chan_is(1, 0, 0.15f);
        else {
            ok = ok && chan_is(och, 0, 0.1f) && chan_is(och, 1, 0.2f);
            for (int c = 2; c < och; c++) ok = ok && chan_is(och, c, 0.f);
        }
        snprintf(m, sizeof m, "MIX ONLY, %d ch out: the mix on 1-2 (a mono output (L+R)/2), the rest silent, no track lanes", och);
        T(ok && !r.need_trk && !r.per_track, m);
    }
    /* the pop-up's output pair 3-4: there on 4 and 8 channels, 1-2 on 2 */
    Route r = mk(ROUTE_MIX_ONLY, NULL, 2, 4, 0, 1);
    fill_src(0);
    run_out(&r, 4, 0);
    T(chan_is(4, 0, 0) && chan_is(4, 1, 0) && chan_is(4, 2, 0.1f) && chan_is(4, 3, 0.2f) && guard_ok(4), "MIX ONLY, output pair 3-4 on 4 ch: the mix on 3-4");
    r = mk(ROUTE_MIX_ONLY, NULL, 2, 2, 0, 1);
    run_out(&r, 2, 0);
    T(chan_is(2, 0, 0.1f) && chan_is(2, 1, 0.2f) && guard_ok(2), "MIX ONLY, output pair 3-4 on a 2 ch interface: the mix on 1-2");
}

static void test_mix_tracks(void)
{
    char m[160];
    for (int och = 2; och <= 8; och *= 2) {
        Route r = mk(ROUTE_MIX_TRACKS, NULL, 2, och, 0, 0);
        fill_src(0);
        run_out(&r, och, 1);
        int ok = guard_ok(och) && chan_is(och, 0, 0.1f) && chan_is(och, 1, 0.2f);
        for (int k = 0; k < CD_TRACKS; k++) {
            float v = 0.3f + 0.1f * (float)k, mono = 0.5f * (v + 0.5f * v);
            if (2 + k < och) ok = ok && chan_is(och, 2 + k, mono);
        }
        for (int c = 6; c < och; c++) ok = ok && chan_is(och, c, 0.f);
        snprintf(m, sizeof m, "MIX + TRACKS, %d ch: 1-2 the mix, tracks on 3-%d mono, %d of 4 fit, nothing past out_ch",
                 och, och < 6 ? och : 6, route_tracks_out(&r));
        T(ok && route_tracks_out(&r) == (och == 2 ? 0 : och == 4 ? 2 : 4) && r.need_trk == (och > 2), m);
    }
}

static void test_stereo_tracks(void)
{
    char m[160];
    for (int och = 2; och <= 8; och *= 2) {
        Route r = mk(ROUTE_STEREO_TRACKS, NULL, 2, och, 0, 0);
        fill_src(0);
        run_out(&r, och, 1);
        int ok = guard_ok(och);
        float main = 0.f;   /* track 1, and those whose pair isn't there */
        for (int k = 0; k < CD_TRACKS; k++) {
            float v = 0.3f + 0.1f * (float)k;
            if (k == 0 || 2 * k + 1 >= och) main += v;
            else ok = ok && chan_is(och, 2 * k, v) && chan_is(och, 2 * k + 1, 0.5f * v);
        }
        ok = ok && chan_is(och, 0, main) && chan_is(och, 1, 0.5f * main);
        snprintf(m, sizeof m, "STEREO TRACKS, %d ch: tracks 1-%d on their pairs, no mix, the rest on 1-2 with track 1", och, och / 2);
        T(ok && r.mix_base < 0 && route_tracks_out(&r) == CD_TRACKS, m);
    }
    /* two stereo interfaces: tracks 1 and 2 on the first, 3 and 4 on the second; all on the first when it's alone */
    for (int och = 2; och <= 4; och += 2) {
        Route r = mk(ROUTE_TWO_OUTS, NULL, 2, och, 0, 0);
        fill_src(0);
        run_out(&r, och, 1);
        float a = och == 2 ? 0.3f + 0.4f + 0.5f + 0.6f : 0.3f + 0.4f;
        int ok = guard_ok(och) && chan_is(och, 0, a) && chan_is(och, 1, 0.5f * a) && r.mix_base < 0;
        if (och == 4) ok = ok && chan_is(4, 2, 1.1f) && chan_is(4, 3, 0.55f);
        snprintf(m, sizeof m, "TWO OUTS, %d ch: %s", och, och == 4 ? "tracks 1 and 2 on 1-2, 3 and 4 on 3-4" : "every track on 1-2");
        T(ok, m);
    }
    /* an odd count: a pair with only its first channel there is that channel, (L + R) / 2; never past out_ch */
    Route r = mk(ROUTE_STEREO_TRACKS, NULL, 2, 3, 0, 0);
    fill_src(0);
    run_out(&r, 3, 1);
    T(guard_ok(3) && chan_is(3, 0, 0.3f + 0.5f + 0.6f) && chan_is(3, 1, 0.5f * (0.3f + 0.5f + 0.6f)) && chan_is(3, 2, 0.5f * (0.4f + 0.2f)),
      "STEREO TRACKS, 3 ch: track 2's pair on its first channel, mono; 3 and 4 with track 1");
    /* the main pair moved off the tracks' (OUT CH 7-8 on 8 ch with MIX + TRACKS): the mix there too */
    r = mk(ROUTE_MIX_TRACKS, NULL, 2, 8, 0, 3);
    run_out(&r, 8, 1);
    T(r.mix_base == 6 && chan_is(8, 6, 0.1f) && chan_is(8, 7, 0.2f) && route_tracks_out(&r) == 4, "MIX + TRACKS, OUT CH 7-8: the mix on 7-8, tracks on 3-6");
    /* MONO OUT on a track from one input channel, out on a pair: (L + R) / 2 on both */
    { UarRouting u = rt_of(ROUTE_STEREO_TRACKS, NULL); u.l[1].in = UAR_IN_CH + 2; u.l[1].mono = 1;
      route_build(&r, &u, 8, 8, 0, 0); run_out(&r, 8, 1);
      T(chan_is(8, 2, 0.5f * (0.4f + 0.2f)) && chan_is(8, 3, 0.5f * (0.4f + 0.2f)), "MONO OUT: track 2 summed on its pair"); }
    r = mk(ROUTE_STEREO_TRACKS, NULL, 2, 0, 0, 0);
    run_out(&r, 0, 1);
    T(guard_ok(0), "no output channels: nothing written");
}

/* the input: channel c of frame i is (c + 1) / 10 + i / 1000 */
static float in8[FR * 32], lanes[FR * CD_LANES];
static void fill_in(int in_ch)
{
    for (int i = 0; i < FR; i++)
        for (int c = 0; c < in_ch; c++) in8[i * in_ch + c] = 0.1f * (float)(c + 1) + 0.001f * (float)i;
}
static float chv(int c, int i) { return 0.1f * (float)(c + 1) + 0.001f * (float)i; }
/* lane l (0 shared, 1 + k track k): L from channel a, R from b (-1: silence) */
static int lane_is(int l, int a, int b)
{
    for (int i = 0; i < FR; i++) {
        float wl = a < 0 ? 0.f : chv(a, i), wr = b < 0 ? 0.f : chv(b, i);
        if (fabsf(lanes[i * CD_LANES + 2 * l] - wl) > 1e-6f || fabsf(lanes[i * CD_LANES + 2 * l + 1] - wr) > 1e-6f) return 0;
    }
    return 1;
}

static void test_inputs(void)
{
    /* shared: the pop-up's pair, 1-2 where the interface hasn't it, a mono one on both sides */
    Route r = mk(ROUTE_MIX_ONLY, NULL, 8, 2, 2, 0);
    fill_in(8); route_input(&r, in8, 8, lanes, FR);
    int ok = 1; for (int l = 0; l <= CD_TRACKS; l++) ok = ok && lane_is(l, 4, 5);
    T(ok, "shared, input pair 5-6 on 8 ch: every lane from 5-6");
    r = mk(ROUTE_MIX_ONLY, NULL, 4, 2, 2, 0);
    fill_in(4); route_input(&r, in8, 4, lanes, FR);
    T(lane_is(0, 0, 1) && lane_is(3, 0, 1), "shared, input pair 5-6 on 4 ch: 1-2, as brickio picked");
    r = mk(ROUTE_MIX_ONLY, NULL, 1, 2, 2, 0);
    fill_in(1); route_input(&r, in8, 1, lanes, FR);
    T(lane_is(0, 0, 0) && lane_is(1, 0, 0), "shared, a mono interface: its channel on both sides");
    r = mk(ROUTE_MIX_ONLY, NULL, 0, 2, 2, 0);
    route_input(&r, in8, 0, lanes, FR);
    T(lane_is(0, -1, -1) && lane_is(4, -1, -1), "no input channels: silence");

    /* per track: mono channels on both sides, pairs left and right, past in_ch silent */
    const int src[CD_TRACKS] = { UAR_IN_CH + 4 /* 5 */, UAR_IN_PAIR + 1 /* 3-4 */, UAR_IN_CH + 7 /* 8 */, UAR_IN_PAIR + 3 /* 7-8 */ };
    r = mk(ROUTE_MIX_TRACKS, src, 8, 8, 0, 0);
    fill_in(8); route_input(&r, in8, 8, lanes, FR);
    T(lane_is(0, 0, 1) && lane_is(1, 4, 4) && lane_is(2, 2, 3) && lane_is(3, 7, 7) && lane_is(4, 6, 7),
      "per track, 8 ch: mono 5 on both sides, 3-4, mono 8, 7-8; the shared lane 1-2");
    r = mk(ROUTE_MIX_TRACKS, src, 4, 8, 0, 0);
    fill_in(4); route_input(&r, in8, 4, lanes, FR);
    T(lane_is(1, -1, -1) && lane_is(2, 2, 3) && lane_is(3, -1, -1) && lane_is(4, -1, -1),
      "per track, 4 ch: 3-4 there; 5, 8 and 7-8 past in_ch are silent");
    r = mk(ROUTE_MIX_TRACKS, src, 2, 8, 0, 0);
    fill_in(2); route_input(&r, in8, 2, lanes, FR);
    T(lane_is(0, 0, 1) && lane_is(1, -1, -1) && lane_is(2, -1, -1), "per track, 2 ch: only the shared lane has sound");
    /* a pair with only its first channel there: that channel on both sides (brickio's rule) */
    r = mk(ROUTE_MIX_TRACKS, src, 7, 8, 0, 0);
    fill_in(7); route_input(&r, in8, 7, lanes, FR);
    T(lane_is(4, 6, 6), "per track, 7 ch: 7-8 is channel 7 on both sides");
    /* some tracks from MAIN IN, some their own: MAIN IN ones hear the shared pair */
    { const int mixed[CD_TRACKS] = { UAR_IN_MAIN, UAR_IN_PAIR + 1, UAR_IN_MAIN, UAR_IN_MAIN };
      r = mk(ROUTE_MIX_ONLY, mixed, 8, 2, 2, 0);
      fill_in(8); route_input(&r, in8, 8, lanes, FR);
      T(r.per_track && !r.need_trk && lane_is(1, 4, 5) && lane_is(2, 2, 3) && lane_is(3, 4, 5), "per track with MIX ONLY: track 2 from 3-4, the rest from MAIN IN 5-6"); }
    /* never a NaN into the engine */
    fill_in(2); in8[6] = NAN; in8[9] = INFINITY;
    r = mk(ROUTE_MIX_ONLY, NULL, 2, 2, 0, 0);
    route_input(&r, in8, 2, lanes, FR);
    T(lanes[3 * CD_LANES] == 0.f && lanes[4 * CD_LANES + 1] == 0.f && isfinite(lanes[5 * CD_LANES]), "a NaN or infinity in comes in as 0");
}

/* the old conduit.cfg settings, read once; the page's presets; routing.txt */
void uap_open(int on) { (void)on; }   /* (uar_row_press closes the audio pop-up: not linked here) */
static void test_legacy(void)
{
    static float p[P_COUNT];
    UarRouting u;
    route_legacy(&u, p);
    route_r = u; uar_page_fix(&route_page);
    T(uar_page_which(&route_page) == ROUTE_MIX_ONLY && u.l[2].in == UAR_IN_MAIN, "old multichannel off: MIX ONLY, MAIN IN");
    p[P_MC] = 1; p[P_MC_OUT] = MC_OUT_MIX_TRACKS;
    route_legacy(&route_r, p); uar_page_fix(&route_page);
    T(uar_page_which(&route_page) == ROUTE_MIX_TRACKS, "old mix + tracks: MIX + TRACKS");
    p[P_MC_OUT] = MC_OUT_STEREO_TRACKS; p[P_MC_IN] = MC_IN_PER_TRACK;
    p[P_TRK_IN1] = MC_SRC_MONO1 + 4; p[P_TRK_IN2] = MC_SRC_PAIR1 + 1; p[P_TRK_IN3] = MC_SRC_PAIR1 + 2; p[P_TRK_IN4] = MC_SRC_MONO1;
    route_legacy(&route_r, p); uar_page_fix(&route_page);
    T(uar_page_which(&route_page) == ROUTE_STEREO_TRACKS && route_r.l[0].in == UAR_IN_CH + 4 && route_r.l[1].in == UAR_IN_PAIR + 1 &&
      route_r.l[2].in == UAR_IN_PAIR + 2 && route_r.l[3].in == UAR_IN_CH, "old stereo tracks, per track 5 / 3-4 / 5-6 / 1: the same");
    char v[96];
    uar_row_value(v, sizeof v, &route_page);
    T(!strncmp(v, "STEREO TRACKS", 13), "the pop-up's ROUTING row shows the preset");
    uar_row_adjust(+1, &route_page);
    T(uar_page_which(&route_page) == ROUTE_TWO_OUTS && route_r.l[1].in == UAR_IN_PAIR + 1, "ROUTING row: TWO OUTS after it");
    uar_row_adjust(+1, &route_page);   /* wraps to MIX ONLY, inputs kept */
    T(uar_page_which(&route_page) == ROUTE_MIX_ONLY && route_r.l[1].in == UAR_IN_PAIR + 1, "ROUTING row: presets step, inputs stay");
    const char *path = "build/test_routing.txt";
    UarRouting was = route_r;
    T(uar_save(&route_page, path), "routing.txt saved");
    route_default(&route_r);
    T(uar_load(&route_page, path) && !memcmp(&was, &route_r, sizeof was), "... and read back the same");
    remove(path);
}

/* --- the engine ----------------------------------------------------------------------------------- */

static Engine *new_engine(void)
{
    Engine *e = calloc(1, sizeof *e);
    eng_init(e, 2);
    e->in_block = 256;
    return e;
}

/* Multichannel off: the new path (route_input -> lanes -> eng_render_mc -> route_output) gives the device
 * exactly what the old one gave (the pair into eng_push_input -> eng_render -> brickio's emit onto the
 * output pair), sample for sample, with a loop, the monitor and the FX all sounding */
static void test_off_exact(void)
{
    for (int dev = 0; dev < 3; dev++) {
        int ich = dev == 0 ? 2 : dev == 1 ? 8 : 0, och = dev == 0 ? 2 : dev == 1 ? 8 : 2;   /* stereo, 8 / 8, the speaker */
        int in_pair = dev == 1 ? 1 : 0, out_pair = dev == 1 ? 2 : 0;
        Engine *a = new_engine(), *b = new_engine();
        for (int k = 0; k < 2; k++) {
            Engine *e = k ? b : a;
            e->p[P_MONITOR] = 0.7f; e->p[P_IN_FX_SEND] = 0.3f; e->p[P_DLY_MIX] = 0.4f;
            e->trk[0].p[P_FX_SEND] = 0.5f; e->trk[0].p[P_VERB_SEND] = 0.3f;
            eng_rec_button(e, 0);
        }
        Route r = mk(ROUTE_MIX_ONLY, NULL, ich, och, in_pair, out_pair);
        static float in[256 * 8], st_in[256 * 2], st_out[256 * 2], dev_a[256 * 8], dev_b[256 * 8], ln[256 * CD_LANES], mx[256 * 2];
        double ph = 0;
        int same = 1;
        for (int blk = 0; blk < 300; blk++) {
            if (blk == 100) eng_rec_button(a, 0), eng_rec_button(b, 0);
            for (int i = 0; i < 256; i++, ph += 0.03)
                for (int c = 0; c < ich; c++) in[i * ich + c] = 0.4f * (float)sin(ph * (1 + c));
            /* the old way: the pair (brickio's dx_period: 1-2 where the interface hasn't it), stereo out onto the pair */
            if (ich) {
                int p0 = in_pair * 2, p1 = p0 + 1;
                if (p1 >= ich) p0 = 0, p1 = ich > 1 ? 1 : 0;
                for (int i = 0; i < 256; i++) st_in[2 * i] = in[i * ich + p0], st_in[2 * i + 1] = in[i * ich + p1];
                eng_push_input(a, st_in, 256);
            }
            eng_render(a, st_out, 256);
            memset(dev_a, 0, sizeof dev_a);
            int op = out_pair * 2; if (op + 1 >= och) op = 0;
            for (int i = 0; i < 256; i++) dev_a[i * och + op] = st_out[2 * i], dev_a[i * och + op + 1] = st_out[2 * i + 1];
            /* the new way */
            if (ich) { route_input(&r, in, ich, ln, 256); eng_push_lanes(b, ln, 256); }
            b->trk_in = r.per_track;
            eng_render_mc(b, mx, r.need_trk ? trk : NULL, 256);
            memset(dev_b, 0, sizeof dev_b);
            route_output(&r, mx, NULL, dev_b, och, 256);
            if (memcmp(dev_a, dev_b, sizeof(float) * 256 * (size_t)och)) same = 0;
        }
        char m[160];
        snprintf(m, sizeof m, "MIX ONLY, %s: the device gets exactly the old path's samples (loop %d frames)",
                 dev == 0 ? "a stereo interface" : dev == 1 ? "8 / 8, pairs 3-4 in and 5-6 out" : "the speaker (no input)", a->trk[0].len);
        T(same && (dev == 2 || a->trk[0].len > 0), m);
        eng_free(a); eng_free(b); free(a); free(b);
    }
}

/* Per track: each track records its own lane (with the input gain), the shared lane is what's monitored;
 * a track's own output is the track as it goes into the mix */
static void test_engine_lanes(void)
{
    Engine *e = new_engine();
    e->trk_in = 1;
    e->p[P_IN_GAIN] = 6.f;   /* x2 */
    for (int k = 0; k < CD_TRACKS; k++) e->trk[k].p[P_SYNC] = SYNC_FREE;   /* all three record at once */
    eng_rec_button(e, 0); eng_rec_button(e, 1); eng_rec_button(e, 2);
    static float ln[256 * CD_LANES], o[256 * 2], to[256 * 2 * CD_TRACKS];
    for (int blk = 0; blk < 80; blk++) {
        for (int i = 0; i < 256; i++) {
            float *d = &ln[i * CD_LANES];
            memset(d, 0, sizeof(float) * CD_LANES);
            d[0] = d[1] = 0.05f;           /* shared */
            d[2] = 0.1f, d[3] = 0.2f;      /* track 1: a pair */
            d[4] = d[5] = 0.15f;           /* track 2: a mono channel on both sides */
            /* track 3: silence (an input past in_ch) */
        }
        eng_push_lanes(e, ln, 256);
        eng_render_mc(e, o, to, 256);
    }
    eng_rec_button(e, 0); eng_rec_button(e, 1); eng_rec_button(e, 2);
    float m1l = 0, m1r = 0, m2 = 0, m3 = 0;
    for (int k = 0; k < 3; k++) {
        Track *t = &e->trk[k];
        for (int i = 1000; i < t->len - 1000; i++) {
            float l = fabsf(t->buf[2 * i]), r = fabsf(t->buf[2 * i + 1]);
            if (k == 0) { if (l > m1l) m1l = l; if (r > m1r) m1r = r; }
            if (k == 1 && l > m2) m2 = l;
            if (k == 2 && (l > m3 || r > m3)) m3 = l > r ? l : r;
        }
    }
    char m[160];
    snprintf(m, sizeof m, "per track: track 1 took its pair (L %.3f R %.3f), track 2 its mono channel (%.3f), track 3 silence (%.3f)", m1l, m1r, m2, m3);
    T(fabsf(m1l - 0.2f) < 0.002f && fabsf(m1r - 0.4f) < 0.002f && fabsf(m2 - 0.3f) < 0.002f && m3 == 0.f && e->trk[0].len > 10000, m);
    /* the track outputs: play track 1 alone, no sends, monitor off: its output is the mix */
    e->trk_in = 0;
    e->trk[1].p[P_MUTE] = 1; e->trk[2].p[P_MUTE] = 1;
    e->trk[0].p[P_FX_SEND] = 0; e->trk[0].p[P_VERB_SEND] = 0;
    float worst = 0, t1 = 0, t2 = 0;
    for (int blk = 0; blk < 60; blk++) {
        for (int i = 0; i < 256; i++) for (int c = 0; c < CD_LANES; c++) ln[i * CD_LANES + c] = 0.f;
        eng_push_lanes(e, ln, 256);
        eng_render_mc(e, o, to, 256);
        if (blk < 20) continue;
        for (int i = 0; i < 256; i++)
            for (int c = 0; c < 2; c++) {
                float d = fabsf(o[2 * i + c] - to[i * 2 * CD_TRACKS + c]);
                if (d > worst) worst = d;
                if (fabsf(to[i * 2 * CD_TRACKS + c]) > t1) t1 = fabsf(to[i * 2 * CD_TRACKS + c]);
                if (fabsf(to[i * 2 * CD_TRACKS + 2 + c]) > t2) t2 = fabsf(to[i * 2 * CD_TRACKS + 2 + c]);
            }
    }
    snprintf(m, sizeof m, "track outputs: track 1 alone = the mix (off by %.2g, level %.3f), muted track 2 silent (%.3g)", worst, t1, t2);
    T(worst < 1e-6f && t1 > 0.1f && t2 < 1e-4f, m);
    eng_free(e); free(e);
}

int main(void)
{
    test_off();
    test_mix_tracks();
    test_stereo_tracks();
    test_inputs();
    test_legacy();
    test_off_exact();
    test_engine_lanes();
    printf("\n%d failed\n", fails);
    return fails != 0;
}
