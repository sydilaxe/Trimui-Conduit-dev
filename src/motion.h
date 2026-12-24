/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Moves: slow (or fast) changes that Conduit makes to a setting by itself. Each track has two and the
 * effects have one: what it moves, its shape, its rate and how far. The settings themselves are never
 * written: the engine plays from a moved copy of them, so what is shown and saved stays as set. */
#pragma once
#include "dsp.h"

/* P_MVn_SHAPE (TrimFX's, in its order) */
enum { MV_SINE, MV_TRIANGLE, MV_RISE, MV_FALL, MV_SQUARE, MV_RANDOM, MV_DRIFT, MV_PATTERN, MV_FOLLOW, MV_SHAPES };
/* P_MVn_RATE: in bars, 16 to 1/16, then in Hz, 0.02 to 8 */
#define MV_SYNCED 9
#define MV_RATES 18
/* P_MVn_TO: a track's, and P_FMV_TO: the effects' */
enum { MV_NONE, MV_VOLUME, MV_PAN, MV_PITCH, MV_WINDOW, MV_FILTER, MV_RESO, MV_LOW, MV_MID, MV_HIGH, MV_FX, MV_VERB,
       MV_AMOUNT, MV_GATE, MV_TARGETS };
enum { FMV_NONE, FMV_CUTOFF, FMV_RESO, FMV_DOWNS, FMV_DLY_TIME, FMV_DLY_FB, FMV_DLY_MIX, FMV_VERB, FMV_SCATTER, FMV_TARGETS };

double mv_bars(int rate);                  /* a synced rate's cycle in bars */
float  mv_hz(int rate);                    /* a free rate's */
float  mv_release(int rate);               /* how long Follow takes to let go (s) */
float  mv_shape(int shape, unsigned seed, double pos);   /* -1..1 at pos (cycles) */

/* a move (mp: its P_MVn_TO .. _DEPTH) over the next n frames, at that many bars and seconds since the
 * start. level: how loud the input is (a peak), for Follow */
void mv_step(MoveState *s, const float *mp, unsigned seed, double bars, double secs, float level, int n);

int   mv_on(const float *tp);              /* one of a track's moves does something */
int   mv_has(const float *tp, int target); /* ... to this */
/* tp, a copy of a track's settings, moved (all but the window); the pitch's change comes back, as a ratio */
double mv_track(float *tp, const MoveState mv[2]);
float mv_window(const float *tp, const MoveState mv[2]);   /* how far the window is to go, in its room to move */
void  mv_put_window(float *tp, float by);                  /* ... it goes there, turning back at the take's ends */
/* p, a copy of the global settings, moved. dly: the delay's time now in ms (synced or not) */
void  mv_fx(float *p, const MoveState *mv, float dly);
/* the bars after which a move is where it began, for a mixdown's length (0: never, or it isn't on the bar) */
double mv_cycle(const float *mp);
