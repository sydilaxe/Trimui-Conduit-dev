/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The routing (route.h). route_plan, route_input and route_output run on the audio thread: no allocation, no
 * locks, nothing but what they are given and the buffers. */
#include "route.h"
#include <string.h>

static int clampi(int x, int a, int b) { return x < a ? a : x > b ? b : x; }

/* never a NaN or an infinity into the engine (as brickio's stereo path, which dropped NaNs): by its
 * bits, as -ffast-math may take x != x to be always false */
static inline float clean(float x)
{
    uint32_t u;
    memcpy(&u, &x, sizeof u);
    return (u & 0x7f800000u) == 0x7f800000u ? 0.f : x;
}

/* ---------------------------------------------------------------- the routing and its presets */

static const UarLaneInfo LANES[CD_TRACKS] = {
    { "TRACK 1", UAR_LANE_INPUT | UAR_LANE_MIXED }, { "TRACK 2", UAR_LANE_INPUT | UAR_LANE_MIXED },
    { "TRACK 3", UAR_LANE_INPUT | UAR_LANE_MIXED }, { "TRACK 4", UAR_LANE_INPUT | UAR_LANE_MIXED },
};

/* tracks 1-4 on 1-2 .. 7-8, inputs as they were (the built-in uar_fill_pairs sets the inputs too) */
static void fill_stereo_tracks(UarRouting *r, int n)
{
    for (int m = 0; m < n && m < UAR_MAXCH / 2; m++) r->l[m].out = (unsigned char)(UAR_OUT_PAIR + m), r->l[m].keep = 1;
}
/* two stereo interfaces (brickio's OUTPUT 2), or one with four channels: tracks 1 and 2 on 1-2, 3 and 4 on 3-4 */
static void fill_two_outs(UarRouting *r, int n)
{
    for (int m = 0; m < n && m < CD_TRACKS; m++) r->l[m].out = (unsigned char)(UAR_OUT_PAIR + m / 2), r->l[m].keep = 1;
}
const UarPreset ROUTE_PRESETS[ROUTE_NPRESETS] = {
    [ROUTE_MIX_ONLY] = { "MIX ONLY", uar_fill_mix },
    [ROUTE_MIX_TRACKS] = { "MIX + TRACKS", uar_fill_stems },
    [ROUTE_STEREO_TRACKS] = { "STEREO TRACKS", fill_stereo_tracks },
    [ROUTE_TWO_OUTS] = { "TWO OUTS", fill_two_outs },
};

UarRouting route_r;
UarBox route_box;
UarPage route_page = { "ROUTING", "Conduit", LANES, CD_TRACKS, &route_r, ROUTE_PRESETS, ROUTE_NPRESETS, NULL, NULL,
                       NULL, NULL, "A track on the main pair takes it over: no mix there.", NULL, 0, 0 };

void route_default(UarRouting *r)
{
    memset(r, 0, sizeof *r);
    for (int k = 0; k < CD_TRACKS; k++) r->l[k] = (UarLane){ UAR_IN_MAIN, UAR_OUT_MAIN, 0, 1 };
}

void route_legacy(UarRouting *r, const float *p)
{
    route_default(r);
    if (p[P_MC] < 0.5f) return;   /* off: stereo, a shared input */
    if (p[P_MC_OUT] > 0.5f) fill_stereo_tracks(r, CD_TRACKS);
    else uar_fill_stems(r, CD_TRACKS);
    if (p[P_MC_IN] < 0.5f) return;   /* shared */
    for (int k = 0; k < CD_TRACKS; k++) {
        int src = clampi((int)(p[P_TRK_IN1 + k] + 0.5f), 0, MC_SRC_N - 1);
        r->l[k].in = (unsigned char)(src >= MC_SRC_PAIR1 ? UAR_IN_PAIR + (src - MC_SRC_PAIR1) : UAR_IN_CH + (src - MC_SRC_MONO1));
    }
}

/* ---------------------------------------------------------------- the plan as a Route */

void route_plan(Route *rt, const UarPlan *pl, const UarRouting *r)
{
    memset(rt, 0, sizeof *rt);
    rt->in_base = pl->main_in_c, rt->in_pair = pl->main_in_n == 2;
    rt->mix_base = pl->main_out_n ? pl->main_out_c : 0;
    int m0 = pl->main_out_c, m1 = pl->main_out_c + (pl->main_out_n > 1 ? 1 : 0);
    for (int k = 0; k < CD_TRACKS; k++) {
        const UarLanePlan *P = &pl->l[k];
        int in = r->l[k].in;
        if (in != UAR_IN_MAIN && in != UAR_IN_PREV && in != UAR_IN_OFF) rt->per_track = 1;
        rt->trk_in[k] = P->src == UAR_SRC_CH ? P->in_c : -1;
        rt->trk_in_pair[k] = P->src == UAR_SRC_CH && P->in_n == 2;
        rt->trk_base[k] = -1;
        if (P->own_n <= 0) continue;
        rt->trk_base[k] = P->own_c;
        rt->trk_mono[k] = P->own_n == 1;
        rt->trk_sum[k] = P->own_n == 2 && P->mono;
        rt->need_trk = 1;
        int c1 = P->own_c + P->own_n - 1;
        if (P->own_c <= m1 && c1 >= m0) rt->mix_base = -1;   /* on the main pair: it takes it over */
    }
    if (rt->mix_base >= 0 || !pl->main_out_n) return;
    /* no mix: a track whose own output isn't there (an interface unplugged, or one with fewer channels) would be heard
     * nowhere, so it plays on the main pair */
    for (int k = 0; k < CD_TRACKS; k++) {
        if (!pl->l[k].out_missing) continue;
        rt->trk_base[k] = m0, rt->trk_mono[k] = pl->main_out_n == 1, rt->trk_sum[k] = pl->main_out_n > 1 && pl->l[k].mono;
    }
}

void route_build(Route *rt, const UarRouting *r, int in_ch, int out_ch, int in_pair, int out_pair)
{
    UarPlan pl;
    uar_resolve(&pl, r, CD_TRACKS, NULL, in_ch, out_ch, in_pair, out_pair);
    route_plan(rt, &pl, r);
}

int route_tracks_out(const Route *rt)
{
    int n = 0;
    for (int k = 0; k < CD_TRACKS; k++) n += rt->trk_base[k] >= 0;
    return n;
}

/* ---------------------------------------------------------------- the audio thread's copies */

void route_input(const Route *r, const float *in, int in_ch, float *lanes, int frames)
{
    /* the shared input, as brickio picked it: a pair the interface hasn't is 1-2, one channel is on both sides */
    int a = r->in_base, b = r->in_pair ? a + 1 : a;
    if (b >= in_ch) a = 0, b = in_ch > 1 ? 1 : 0;
    /* each track's: its own channels, the shared ones, or nothing (silence) where the interface hasn't them */
    int ta[CD_TRACKS], tb[CD_TRACKS];
    for (int k = 0; k < CD_TRACKS; k++) {
        if (!r->per_track) { ta[k] = a, tb[k] = b; continue; }
        ta[k] = r->trk_in[k], tb[k] = r->trk_in_pair[k] ? ta[k] + 1 : ta[k];
        if (ta[k] < 0 || tb[k] >= in_ch) ta[k] = tb[k] = -1;
    }
    for (int i = 0; i < frames; i++) {
        float *d = &lanes[(size_t)i * CD_LANES];
        if (in_ch <= 0) { memset(d, 0, sizeof(float) * CD_LANES); continue; }
        const float *s = &in[(size_t)i * (size_t)in_ch];
        d[0] = clean(s[a]), d[1] = clean(s[b]);
        for (int k = 0; k < CD_TRACKS; k++) {
            float *t = &d[2 + 2 * k];
            if (ta[k] < 0) t[0] = t[1] = 0.f;
            else t[0] = clean(s[ta[k]]), t[1] = clean(s[tb[k]]);
        }
    }
}

void route_output(const Route *r, const float *mix, const float *trk, float *out, int out_ch, int frames)
{
    if (out_ch <= 0) return;
    if (r->mix_base >= 0) {
        int a = r->mix_base;
        if (a + 1 >= out_ch) a = 0;   /* a pair the interface hasn't: 1-2 */
        for (int i = 0; i < frames; i++) {
            float l = mix[2 * i], rr = mix[2 * i + 1];
            if (out_ch == 1) out[i] += 0.5f * (l + rr);
            else out[(size_t)i * (size_t)out_ch + a] += l, out[(size_t)i * (size_t)out_ch + a + 1] += rr;
        }
    }
    if (!trk) return;
    for (int k = 0; k < CD_TRACKS; k++) {
        int c = r->trk_base[k], mono = r->trk_mono[k], sum = r->trk_sum[k];
        if (c < 0 || c + (mono ? 0 : 1) >= out_ch) continue;   /* past the interface's channels: never written */
        for (int i = 0; i < frames; i++) {
            const float *t = &trk[((size_t)i * CD_TRACKS + (size_t)k) * 2];
            float *o = &out[(size_t)i * (size_t)out_ch + (size_t)c];
            if (mono) o[0] += 0.5f * (t[0] + t[1]);
            else if (sum) { float s = 0.5f * (t[0] + t[1]); o[0] += s, o[1] += s; }
            else o[0] += t[0], o[1] += t[1];
        }
    }
}
