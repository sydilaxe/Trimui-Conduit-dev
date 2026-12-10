/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The multichannel routing between brickio's channels (UaConfig.process_mc) and the engine's lanes.
 *
 * The main thread turns the settings into a Route (route_build: no channel counts in it); the audio
 * thread applies it with the counts of the moment, which change when an interface is plugged in or
 * swapped (route_input, route_output: a few comparisons and copies a frame, no allocation, no locks).
 *
 *   Multichannel off: the mix on the pop-up's output pair (1-2 unless one is chosen there), the
 *     shared input from its input pair: exactly what brickio's stereo process did. A pair the
 *     interface hasn't: 1-2; a mono interface: (L + R) / 2 out, its one channel on both sides in.
 *   On, Mix + tracks: 1-2 the mix, 3-6 tracks 1-4, each mono ((L + R) / 2).
 *   On, Stereo tracks: tracks 1-4 on 1-2, 3-4, 5-6, 7-8; no mix.
 *   A track's lane past the interface's channels is dropped (with Mix + tracks it is in the mix
 *     already); nothing is written past out_ch.
 *   Input, Shared: every track records from the pop-up's input pair. Per track: each from its own
 *     choice, a mono channel (on both sides) or a pair; one past in_ch is silence. */
#pragma once
#include "dsp.h"

#define RT_MAXCH 8   /* the layouts' channels, each way */

typedef struct {
    int mc;                    /* P_MC */
    int out_layout;            /* MC_OUT_* */
    int in_mode;               /* MC_IN_* */
    int trk_src[CD_TRACKS];    /* MC_SRC_* */
    int in_pair, out_pair;     /* the pop-up's pairs (UaStatus in_pair / out_pair: 0 is 1-2) */
} RouteSettings;

typedef struct {
    int mix_base;              /* the mix's first channel (0: 1-2); -1: no mix */
    int trk_base[CD_TRACKS];   /* each track's first channel; -1: none */
    int trk_mono[CD_TRACKS];   /* ... on one channel, (L + R) / 2, or a pair */
    int need_trk;              /* any track has a lane: the engine renders them (eng_render_mc) */
    int in_base;               /* the shared input's pair, first channel */
    int per_track;             /* each track from its own input (Engine.trk_in) */
    int trk_in[CD_TRACKS];     /* ... its first channel */
    int trk_in_pair[CD_TRACKS];/* ... a pair (else mono, on both sides) */
} Route;

void route_settings(RouteSettings *s, const float *p, int in_pair, int out_pair); /* from the engine's params */
void route_build(Route *r, const RouteSettings *s);

/* in: in_ch interleaved (in_ch 0: none); lanes: CD_LANES a frame, for eng_push_lanes */
void route_input(const Route *r, const float *in, int in_ch, float *lanes, int frames);
/* mix: stereo; trk: CD_TRACKS pairs a frame (NULL when !need_trk); out: out_ch interleaved, already zeroed */
void route_output(const Route *r, const float *mix, const float *trk, float *out, int out_ch, int frames);

/* for the settings' rows: a track's input is on an interface with in_ch channels; how many of the
 * tracks' output lanes fit on one with out_ch */
int route_src_fits(int src, int in_ch);
int route_tracks_out(const Route *r, int out_ch);
/* "5-6", "3" */
const char *route_src_name(int src);
