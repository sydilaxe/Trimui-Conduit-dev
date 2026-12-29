/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The routing between brickio's channels (UaConfig.process_mc) and the engine's lanes, on brickio's routing page
 * (lib/brickio/uaroute.h): one lane a track, TRACK 1 .. TRACK 4, each with
 *   IN   MAIN IN (the audio pop-up's IN CH, shared by every track), or an input of its own: a pair (1-2 .. 7-8)
 *        or one channel (1 .. 8, on both sides)
 *   OUT  MAIN OUT (only in the mix), or an output of its own as well: a pair, or one channel ((L + R) / 2)
 *   MONO on a one-channel input: MONO OUT sums the track's own output to mono
 * A track is always in the mix too (UAR_LANE_MIXED: the engine mixes them, the track outputs are copies). Where
 * a track's own output takes up the main pair (STEREO TRACKS: track 1 on 1-2), the mix isn't sent at all; a track
 * whose output the interface hasn't then plays on the main pair, so none is lost.
 *
 * Presets: MIX ONLY (every track only in the mix: stereo, as Conduit always was), MIX + TRACKS (1-2 the mix,
 * tracks 1-4 on 3-6, mono), STEREO TRACKS (tracks 1-4 on 1-2, 3-4, 5-6, 7-8, no mix), TWO OUTS (tracks 1 and 2
 * on 1-2, 3 and 4 on 3-4, no mix): a stereo interface to each pair with brickio's OUTPUT 2 to 4. None of them changes the
 * inputs. Kept in routing.txt beside conduit.cfg; the old multichannel settings of conduit.cfg are read into it
 * once (route_legacy).
 *
 * The main thread changes the routing (the page) and publishes it (route_box); the audio thread follows it
 * (uar_follow), resolves it for the interface of the moment (uar_resolve) and turns the plan into a Route
 * (route_plan), which route_input and route_output apply: a few comparisons and copies a frame, no allocation,
 * no locks. */
#pragma once
#include "dsp.h"
#include "uaroute.h"   /* lib/brickio: the routing page every app shares */

#define RT_MAXCH 8   /* the channels a routing names, each way */

typedef struct {
    int mix_base;              /* the mix's first channel (0: 1-2); -1: no mix */
    int trk_base[CD_TRACKS];   /* each track's own output, first channel; -1: none */
    int trk_mono[CD_TRACKS];   /* ... one channel, (L + R) / 2 */
    int trk_sum[CD_TRACKS];    /* ... a pair, with (L + R) / 2 on both (MONO OUT) */
    int need_trk;              /* any track has an output of its own: the engine renders them (eng_render_mc) */
    int in_base, in_pair;      /* the shared input: its first channel, a pair (else one channel on both sides) */
    int per_track;             /* each track from its own lane (Engine.trk_in) */
    int trk_in[CD_TRACKS];     /* ... its first channel; -1: silence */
    int trk_in_pair[CD_TRACKS];/* ... a pair (else one channel, on both sides) */
} Route;

/* the routing, its page (for the audio pop-up's ROUTING row) and its hand-over to the audio thread */
extern UarRouting route_r;
extern UarPage route_page;
extern UarBox route_box;
extern const UarPreset ROUTE_PRESETS[];
enum { ROUTE_MIX_ONLY, ROUTE_MIX_TRACKS, ROUTE_STEREO_TRACKS, ROUTE_TWO_OUTS, ROUTE_NPRESETS };

void route_default(UarRouting *r);   /* MIX ONLY, every input MAIN IN */
/* the old conduit.cfg settings (P_MC, P_MC_OUT, P_MC_IN, P_TRK_IN1..4, as in the engine's params) */
void route_legacy(UarRouting *r, const float *p);

/* the plan (uar_resolve of the routing, CD_TRACKS lanes) as a Route; r is the routing it came from */
void route_plan(Route *rt, const UarPlan *pl, const UarRouting *r);
/* the two together, for the interface of the moment */
void route_build(Route *rt, const UarRouting *r, int in_ch, int out_ch, int in_pair, int out_pair);
int route_tracks_out(const Route *rt);   /* tracks with an output of their own (or on the main pair in place of one) */

/* in: in_ch interleaved (in_ch 0: none); lanes: CD_LANES a frame, for eng_push_lanes */
void route_input(const Route *r, const float *in, int in_ch, float *lanes, int frames);
/* mix: stereo; trk: CD_TRACKS pairs a frame (NULL when !need_trk); out: out_ch interleaved, already zeroed */
void route_output(const Route *r, const float *mix, const float *trk, float *out, int out_ch, int frames);
