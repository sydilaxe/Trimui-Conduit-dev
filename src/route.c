/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The multichannel routing (route.h). route_input and route_output run on the audio thread: no
 * allocation, no locks, nothing but the Route they are given and the buffers. */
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

void route_settings(RouteSettings *s, const float *p, int in_pair, int out_pair)
{
    s->mc = p[P_MC] > 0.5f;
    s->out_layout = p[P_MC_OUT] > 0.5f ? MC_OUT_STEREO_TRACKS : MC_OUT_MIX_TRACKS;
    s->in_mode = p[P_MC_IN] > 0.5f ? MC_IN_PER_TRACK : MC_IN_SHARED;
    for (int k = 0; k < CD_TRACKS; k++) s->trk_src[k] = clampi((int)(p[P_TRK_IN1 + k] + 0.5f), 0, MC_SRC_N - 1);
    s->in_pair = in_pair;
    s->out_pair = out_pair;
}

void route_build(Route *r, const RouteSettings *s)
{
    memset(r, 0, sizeof *r);
    r->in_base = clampi(s->in_pair, 0, 15) * 2;
    for (int k = 0; k < CD_TRACKS; k++) r->trk_base[k] = -1;
    if (!s->mc) {
        r->mix_base = clampi(s->out_pair, 0, 15) * 2;
        return;
    }
    if (s->out_layout == MC_OUT_STEREO_TRACKS) {
        r->mix_base = -1;
        for (int k = 0; k < CD_TRACKS; k++) r->trk_base[k] = 2 * k, r->trk_mono[k] = 0;
    } else {
        r->mix_base = 0;
        for (int k = 0; k < CD_TRACKS; k++) r->trk_base[k] = 2 + k, r->trk_mono[k] = 1;
    }
    r->need_trk = 1;
    if (s->in_mode == MC_IN_PER_TRACK) {
        r->per_track = 1;
        for (int k = 0; k < CD_TRACKS; k++) {
            int src = clampi(s->trk_src[k], 0, MC_SRC_N - 1);
            r->trk_in_pair[k] = src >= MC_SRC_PAIR1;
            r->trk_in[k] = src >= MC_SRC_PAIR1 ? (src - MC_SRC_PAIR1) * 2 : src - MC_SRC_MONO1;
        }
    }
}

int route_src_fits(int src, int in_ch)
{
    if (src >= MC_SRC_PAIR1) return (src - MC_SRC_PAIR1) * 2 + 1 < in_ch;
    return src - MC_SRC_MONO1 < in_ch;
}

int route_tracks_out(const Route *r, int out_ch)
{
    int n = 0;
    for (int k = 0; k < CD_TRACKS; k++)
        if (r->trk_base[k] >= 0 && r->trk_base[k] + (r->trk_mono[k] ? 0 : 1) < out_ch) n++;
    return n;
}

const char *route_src_name(int src)
{
    static const char *const nm[MC_SRC_N] = { "1", "2", "3", "4", "5", "6", "7", "8", "1-2", "3-4", "5-6", "7-8" };
    return nm[clampi(src, 0, MC_SRC_N - 1)];
}

void route_input(const Route *r, const float *in, int in_ch, float *lanes, int frames)
{
    /* the shared pair, as brickio picked it: one the interface hasn't is 1-2, a mono one is on both sides */
    int a = r->in_base, b = a + 1;
    if (b >= in_ch) a = 0, b = in_ch > 1 ? 1 : 0;
    /* each track's: its own channels, or nothing (silence) where the interface hasn't them */
    int ta[CD_TRACKS], tb[CD_TRACKS];
    for (int k = 0; k < CD_TRACKS; k++) {
        if (!r->per_track) { ta[k] = a, tb[k] = b; continue; }
        ta[k] = r->trk_in[k], tb[k] = r->trk_in_pair[k] ? ta[k] + 1 : ta[k];
        if (tb[k] >= in_ch) ta[k] = tb[k] = -1;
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
        int c = r->trk_base[k], mono = r->trk_mono[k];
        if (c < 0 || c + (mono ? 0 : 1) >= out_ch) continue;   /* past the interface's channels: dropped */
        for (int i = 0; i < frames; i++) {
            const float *t = &trk[((size_t)i * CD_TRACKS + (size_t)k) * 2];
            float *o = &out[(size_t)i * (size_t)out_ch + (size_t)c];
            if (mono) o[0] += 0.5f * (t[0] + t[1]);
            else o[0] += t[0], o[1] += t[1];
        }
    }
}
