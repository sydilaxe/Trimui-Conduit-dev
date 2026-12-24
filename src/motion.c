/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "motion.h"
#include <math.h>

enum { TO, SHAPE, RATE, DEPTH };   /* a move's settings, in order */
_Static_assert(P_MV1_DEPTH - P_MV1_TO == DEPTH && P_MV2_DEPTH - P_MV2_TO == DEPTH && P_FMV_DEPTH - P_FMV_TO == DEPTH &&
               P_MV2_TO == P_MV1_TO + DEPTH + 1, "a move's settings in order");

static inline float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }

double mv_bars(int rate) { return ldexp(16.0, -(rate < 0 ? 0 : rate >= MV_SYNCED ? MV_SYNCED - 1 : rate)); }

float mv_hz(int rate)
{
    static const float hz[MV_RATES - MV_SYNCED] = { 0.02f, 0.05f, 0.1f, 0.2f, 0.5f, 1.f, 2.f, 4.f, 8.f };
    int i = rate - MV_SYNCED;
    return hz[i < 0 ? 0 : i >= MV_RATES - MV_SYNCED ? MV_RATES - MV_SYNCED - 1 : i];
}

float mv_release(int rate) { return 0.03f * powf(2.f, 0.4f * (float)(MV_RATES - 1 - rate)); }

/* the same number for the same seed and step, always: -1..1 */
static float rnd(unsigned seed, unsigned step)
{
    unsigned h = (seed * 0x9e3779b1u) ^ (step * 0x85ebca77u);
    h = (h ^ (h >> 15)) * 0x2c1b3c6du;
    h = (h ^ (h >> 12)) * 0x297a2d39u;
    h ^= h >> 15;
    return (float)(h >> 8) * (2.f / 16777215.f) - 1.f;
}

float mv_shape(int shape, unsigned seed, double pos)
{
    double fl = floor(pos);
    float x = (float)(pos - fl);
    unsigned n = (unsigned)(long long)fl;
    switch (shape) {
    case MV_SINE: return sinf(6.2831853f * x);
    case MV_TRIANGLE: return x < 0.25f ? 4.f * x : x < 0.75f ? 2.f - 4.f * x : 4.f * x - 4.f;
    case MV_RISE: return 2.f * x - 1.f;
    case MV_FALL: return 1.f - 2.f * x;
    case MV_SQUARE: return x < 0.5f ? 1.f : -1.f;
    case MV_RANDOM: return rnd(seed, n);
    case MV_DRIFT: {
        float a = rnd(seed, n), b = rnd(seed, n + 1u);
        return a + (b - a) * (0.5f - 0.5f * cosf(3.1415927f * x));
    }
    case MV_PATTERN: return rnd(seed, (unsigned)(x * 8.f) & 7u);
    }
    return 0.f;
}

void mv_step(MoveState *s, const float *mp, unsigned seed, double bars, double secs, float level, int n)
{
    if (mp[TO] < 0.5f) { s->out = s->env = 0.f; return; }
    int shape = (int)mp[SHAPE], rate = (int)mp[RATE];
    float v, dt = (float)n / CD_SR;
    if (shape == MV_FOLLOW) {
        s->env = level > s->env ? level : level + (s->env - level) * expf(-dt / mv_release(rate));
        v = clampf(1.f + 20.f * log10f(s->env + 1e-6f) / 48.f, 0.f, 1.f);   /* -48 dB .. full scale */
    } else v = mv_shape(shape, seed, rate < MV_SYNCED ? bars / mv_bars(rate) : secs * mv_hz(rate));
    /* steps are rounded off over a few ms */
    s->out += (v - s->out) * (1.f - expf(-dt / 0.004f));
}

static int does(const float *mp) { return mp[TO] > 0.5f && mp[DEPTH] != 0.f; }
int mv_on(const float *tp) { return does(tp + P_MV1_TO) || does(tp + P_MV2_TO); }
int mv_has(const float *tp, int target)
{
    for (int j = 0; j < 2; j++) { const float *mp = tp + P_MV1_TO + j * (DEPTH + 1); if (does(mp) && (int)mp[TO] == target) return 1; }
    return 0;
}

double mv_track(float *tp, const MoveState mv[2])
{
    double ratio = 1.0;
    for (int j = 0; j < 2; j++) {
        const float *mp = tp + P_MV1_TO + j * (DEPTH + 1);
        if (!does(mp)) continue;
        float d = mp[DEPTH], v = mv[j].out * d;
#define ADD(id, x, a, b) tp[id] = clampf(tp[id] + (x), a, b)
        switch ((int)mp[TO]) {
        case MV_VOLUME: {
            /* down from where the volume is set, never over it; a negative depth the other way up */
            float u = clampf((int)mp[SHAPE] == MV_FOLLOW ? mv[j].out : 0.5f + 0.5f * mv[j].out, 0.f, 1.f);
            tp[P_VOLUME] *= d > 0.f ? 1.f - d * (1.f - u) : 1.f + d * u;
            break;
        }
        case MV_PAN: ADD(P_PAN, v, -1.f, 1.f); break;
        case MV_PITCH: ratio *= pow(2.0, v / 12.0); break;         /* a semitone at most */
        case MV_FILTER: ADD(P_TFILT, v, -1.f, 1.f); break;
        case MV_RESO: ADD(P_TRES, v, 0.f, 0.97f); break;
        case MV_LOW: ADD(P_EQ_LOW, 18.f * v, -24.f, 24.f); break;
        case MV_MID: ADD(P_EQ_MID, 18.f * v, -24.f, 24.f); break;
        case MV_HIGH: ADD(P_EQ_HIGH, 18.f * v, -24.f, 24.f); break;
        case MV_FX: ADD(P_FX_SEND, v, 0.f, 1.f); break;
        case MV_VERB: ADD(P_VERB_SEND, v, 0.f, 1.f); break;
        case MV_AMOUNT: ADD(P_SC_AMOUNT, v, 0.f, 1.f); break;
        case MV_GATE: ADD(P_SC_GATE, v, 0.05f, 1.f); break;
        }
    }
    return ratio;
}

float mv_window(const float *tp, const MoveState mv[2])
{
    float by = 0.f;
    for (int j = 0; j < 2; j++) { const float *mp = tp + P_MV1_TO + j * (DEPTH + 1); if (does(mp) && (int)mp[TO] == MV_WINDOW) by += mv[j].out * mp[DEPTH]; }
    return by;
}

void mv_put_window(float *tp, float by)
{
    float s = tp[P_LOOP_START], z = tp[P_LOOP_END] - s, room = 1.f - z;
    if (by == 0.f || room < 1e-4f || z <= 0.f) return;
    float x = fmodf(fabsf(s + by * room), 2.f * room);
    if (x > room) x = 2.f * room - x;
    tp[P_LOOP_START] = x; tp[P_LOOP_END] = x + z;
}

void mv_fx(float *p, const MoveState *mv, float dly)
{
    const float *mp = p + P_FMV_TO;
    if (!does(mp)) return;
    float *tp = p, v = mv->out * mp[DEPTH];
    switch ((int)mp[TO]) {
    case FMV_CUTOFF: ADD(P_CUTOFF, v, 0.f, 1.f); break;
    case FMV_RESO: ADD(P_RESO, v, 0.f, 0.97f); break;
    case FMV_DOWNS: ADD(P_DOWNS, floorf(31.f * v + 0.5f), 1.f, 32.f); break;
    case FMV_DLY_TIME: p[P_DLY_SYNC] = 0.f; p[P_DLY_TIME] = dly * powf(2.f, v); break;   /* up to twice as long, or half */
    case FMV_DLY_FB: ADD(P_DLY_FB, v, 0.f, 0.95f); break;
    case FMV_DLY_MIX: ADD(P_DLY_MIX, v, 0.f, 1.f); break;
    case FMV_VERB: ADD(P_VERB_LEVEL, v, 0.f, 1.5f); break;
    case FMV_SCATTER: ADD(P_MSC_AMOUNT, v, 0.f, 1.f); break;
    }
#undef ADD
}

double mv_cycle(const float *mp)
{
    int shape = (int)mp[SHAPE], rate = (int)mp[RATE];
    if (!does(mp) || shape == MV_FOLLOW || rate >= MV_SYNCED) return 0;
    double b = mv_bars(rate);
    /* these never come round: enough of them to be worth having */
    if (shape == MV_RANDOM || shape == MV_DRIFT) b = b >= 16 ? b : b * 8 > 16 ? 16 : b * 8;
    return b;
}
