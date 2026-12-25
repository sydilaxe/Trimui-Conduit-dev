/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "dsp.h"
#include "motion.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CMD_REC  1
#define CMD_PLAY 2
#define CMD_ODUB 4
#define CMD_CLEAR 8
#define BLK 128
#define MIN_TAKE (CD_SR / 50)  /* 20 ms */
#define JUMP_TOL 4             /* frames: a locked playhead further off than this jumps (crossfaded) */

static inline float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
static inline int clampi(int x, int a, int b) { return x < a ? a : x > b ? b : x; }
static inline double clampd(double x, double a, double b) { return x < a ? a : x > b ? b : x; }
static inline float db2lin(float db) { return powf(10.f, db / 20.f); }

double eng_clock(void)
{
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

/* a move's four settings: nothing yet, a slow sine half way */
static void eng_default_move(float *mp) { mp[0] = MV_NONE; mp[1] = MV_SINE; mp[2] = 2.f; mp[3] = 0.5f; }

void eng_default_track(float *tp)
{
    memset(tp, 0, sizeof(float) * P_TRACK_N);
    tp[P_LOOP_START] = 0.f; tp[P_LOOP_END] = 1.f;
    tp[P_DECAY] = 0.02f; tp[P_DECAY_MODE] = 0.f;
    tp[P_VOLUME] = 0.9f; tp[P_PAN] = 0.f; tp[P_MUTE] = 0.f; tp[P_FX_SEND] = 1.f; tp[P_VERB_SEND] = 0.f; tp[P_SYNC] = SYNC_ON;
    tp[P_SC_MODE] = SC_OFF; tp[P_SC_DIV] = SC_SZ_16; tp[P_SC_AMOUNT] = 0.5f; tp[P_SC_GATE] = 1.f; tp[P_SC_BARS] = 0.f; tp[P_SC_VAR] = 0.f;
    tp[P_SC_TRIG] = SC_TRIG_EUCLID; tp[P_SC_HITS] = 5.f; tp[P_SC_STEPS] = 0.f; tp[P_SC_ROT] = 0.f; tp[P_SC_EVOLVE] = 0.f;
    tp[P_SC_ATTACK] = 3.f;
    tp[P_STRETCH] = 0.f;
    for (int j = 0; j < 2; j++) eng_default_move(tp + P_MV1_TO + j * (P_MV2_TO - P_MV1_TO));
    eng_reset_track_tone(tp);
}

void eng_reset_track_tone(float *tp)
{
    tp[P_EQ_LOW] = tp[P_EQ_MID] = tp[P_EQ_HIGH] = 0.f;
    tp[P_TFILT] = 0.f; tp[P_TRES] = 0.2f;
}

void eng_default_params(float *p)
{
    memset(p, 0, sizeof(float) * P_COUNT);
    eng_default_track(p);   /* unused slots, kept sane */
    p[P_MASTER] = 1.f; p[P_MONITOR] = 0.f;
    eng_reset_fx_params(p);
    eng_default_verb(p);
    p[P_IN_GAIN] = 0.f;     p[P_TRIGGER] = 0.f; p[P_THRESH] = -36.f;
    p[P_AUTOPLAY] = 1.f;    p[P_SAVE_FMT] = 0.f; p[P_DUB_ALIGN] = 0.f;
    p[P_IN_CHAN] = IN_CH_STEREO; p[P_OUT_MONO] = 0.f;
    p[P_IN_FX_SEND] = 0.f;  p[P_IN_VERB_SEND] = 0.f; p[P_IN_PRINT] = IN_PRINT_DRY;
    {   /* master scatter: as a track's */
        float tp[P_TRACK_N]; eng_default_track(tp);
        for (int i = 0; i <= P_SC_ATTACK - P_SC_MODE; i++) p[P_MSC_MODE + i] = tp[P_SC_MODE + i];
        p[P_MSC_FB] = 0.f; p[P_MSC_FREEZE] = 0.f;
    }
    p[P_CLOCK] = CLOCK_INTERNAL; p[P_REC_WAIT] = 1.f; p[P_BEATS] = 4.f; p[P_CLOCK_OFS] = 0.f;
    p[P_CLOCK_START] = START_FOLLOW; p[P_CLOCK_OUT] = 0.f;   /* nothing goes out until asked */
    p[P_START_OUT] = 1.f; p[P_IN_DIV] = CLKDIV_X1; p[P_OUT_DIV] = CLKDIV_X1;
    p[P_TEMPO_ON] = 0.f; p[P_TEMPO] = 120.f; p[P_CLICK] = CLICK_OFF; p[P_CLICK_LVL] = 0.5f; p[P_COUNT_IN] = 0.f;
    p[P_SCENE_WHEN] = 0.f; p[P_SCENE_GLIDE] = 0.f; p[P_CAP_BARS] = 1.f; p[P_AUTOSAVE] = 1.f; p[P_WAIT] = 0.f;
    /* multichannel off; when it's on: the mix and the tracks, a shared input, and per track 1-2 ... 7-8 */
    p[P_MC] = 0.f; p[P_MC_OUT] = MC_OUT_MIX_TRACKS; p[P_MC_IN] = MC_IN_SHARED;
    for (int k = 0; k < CD_TRACKS; k++) p[P_TRK_IN1 + k] = (float)(MC_SRC_PAIR1 + k);
}

void eng_reset_fx_params(float *p)
{
    p[P_FILT_MODE] = 0.f; p[P_CUTOFF] = 1.f; p[P_RESO] = 0.2f;
    p[P_DRIVE] = 0.f;     p[P_BITS] = 16.f;  p[P_DOWNS] = 1.f;
    p[P_DLY_SYNC] = 0.f;  p[P_DLY_TIME] = 350.f; p[P_DLY_FB] = 0.4f;
    p[P_DLY_MIX] = 0.f;   p[P_PINGPONG] = 0.f;
    p[P_DLY_TONE] = 0.5f; p[P_DLY_LOWCUT] = 20.f; p[P_DLY_WOW] = 0.f; p[P_DLY_WOW_RATE] = 0.8f; p[P_DLY_DRIVE] = 0.f;
    p[P_GLUE] = 0.f; p[P_GLUE_ATT] = 10.f; p[P_GLUE_REL] = 200.f;
    eng_default_move(p + P_FMV_TO);
}

void eng_default_verb(float *p)
{
    p[P_VERB_TYPE] = VERB_EXACT_1; p[P_VERB_TIME] = 8.f; p[P_VERB_LEVEL] = 0.8f; p[P_VERB_PRE] = 0.f;
    p[P_VERB_SIZE] = 1.f; p[P_VERB_DAMP] = 0.5f; p[P_VERB_DIFF] = 0.5f; p[P_VERB_WIDTH] = 1.f;
    p[P_VERB_LOWCUT] = 20.f; p[P_VERB_HICUT] = 16000.f;
}

/* ---------------------------------------------------------------- FX */

int fx_init(FxState *f)
{
    memset(f, 0, sizeof(*f));
    f->dly = calloc((size_t)CD_DLY_MAX * 2, sizeof(float));
    return f->dly ? 0 : -1;
}

void fx_free(FxState *f) { free(f->dly); f->dly = NULL; }

static const float sync_div[] = { 0.f, 1.f / 16, 1.f / 8, 1.f / 4, 1.f / 3, 1.f / 2, 1.f };

static float dly_target(const float *p, double bar)
{
    int s = (int)p[P_DLY_SYNC];
    float t;
    if (s > 0 && s < 7 && bar > 0) t = (float)(bar * sync_div[s]);
    else t = p[P_DLY_TIME] * 0.001f * CD_SR;
    return clampf(t, 16.f, (float)(CD_DLY_MAX - 4));
}

void fx_reset(FxState *f, const float *p)
{
    float *d = f->dly;
    memset(f, 0, sizeof(*f));
    f->dly = d;
    if (d) memset(d, 0, sizeof(float) * CD_DLY_MAX * 2);
    f->dly_time_s = dly_target(p, 0);
    f->cutoff_s = p[P_CUTOFF];
    f->fb_s = clampf(p[P_DLY_FB], 0.f, 0.95f); f->mix_s = p[P_DLY_MIX];
}

void fx_block(FxState *f, const float *p, double bar, float *st, int n)
{
    int mode = (int)p[P_FILT_MODE];
    float drive = p[P_DRIVE];
    int bits = (int)p[P_BITS];
    int downs = (int)p[P_DOWNS];
    /* a change of these is spread over the block, so a moving one isn't heard as steps */
    float fb = f->fb_s, dfb = (clampf(p[P_DLY_FB], 0.f, 0.95f) - fb) / n;
    float mix = f->mix_s, dmix = (p[P_DLY_MIX] - mix) / n;
    f->fb_s = clampf(p[P_DLY_FB], 0.f, 0.95f); f->mix_s = p[P_DLY_MIX];
    int ping = p[P_PINGPONG] > 0.5f;
    float tgt = dly_target(p, bar);
    /* the repeats: how dark (tone: 1-16 kHz), how thin (low-cut), how they
     * wobble (wow) and how gritty they get (drive) */
    float dc = 1.f - expf(-2.f * (float)M_PI * 1000.f * powf(16.f, clampf(p[P_DLY_TONE], 0.f, 1.f)) / CD_SR);
    float hc = 1.f - expf(-2.f * (float)M_PI * clampf(p[P_DLY_LOWCUT], 20.f, 2000.f) / CD_SR);
    int lowcut = p[P_DLY_LOWCUT] > 20.5f;
    float wow = clampf(p[P_DLY_WOW], 0.f, 1.f) * 0.004f * CD_SR;   /* up to +-4 ms */
    double wstep = 2 * M_PI * clampf(p[P_DLY_WOW_RATE], 0.05f, 10.f) / CD_SR;
    float dg = 1.f + 4.f * clampf(p[P_DLY_DRIVE], 0.f, 1.f), dsat = p[P_DLY_DRIVE] > 0.001f;

    /* smooth cutoff once per block */
    f->cutoff_s += (p[P_CUTOFF] - f->cutoff_s) * 0.25f;
    float fc = 20.f * powf(1000.f, clampf(f->cutoff_s, 0.f, 1.f));
    fc = clampf(fc, 20.f, 0.45f * CD_SR);
    float g = tanf((float)M_PI * fc / CD_SR);
    float k = 2.f - 2.f * clampf(p[P_RESO], 0.f, 0.97f);
    float a1 = 1.f / (1.f + g * (g + k)), a2 = g * a1, a3 = g * a2;

    float drg = 1.f + drive * 15.f, dnorm = 1.f / tanhf(drg);
    float q = (float)(1 << (bits > 1 ? bits - 1 : 1));

    for (int i = 0; i < n; i++) {
        float x[2] = { st[2 * i], st[2 * i + 1] };
        fb += dfb; mix += dmix;
        if (drive > 0.001f) { x[0] = tanhf(x[0] * drg) * dnorm; x[1] = tanhf(x[1] * drg) * dnorm; }
        if (downs > 1) {
            if (f->hold_n <= 0) { f->hold[0] = x[0]; f->hold[1] = x[1]; f->hold_n = downs; }
            f->hold_n--;
            x[0] = f->hold[0]; x[1] = f->hold[1];
        }
        for (int c = 0; c < 2; c++) {
            float v = x[c];
            if (bits < 16) v = floorf(v * q + 0.5f) / q;
            if (mode > 0) {
                float v3 = v - f->ic2[c];
                float v1 = a1 * f->ic1[c] + a2 * v3;
                float v2 = f->ic2[c] + a2 * f->ic1[c] + a3 * v3;
                f->ic1[c] = 2.f * v1 - f->ic1[c];
                f->ic2[c] = 2.f * v2 - f->ic2[c];
                v = mode == 1 ? v2 : mode == 2 ? (v - k * v1 - v2) : v1;
            }
            x[c] = v;
        }

        /* delay with smoothed (tape-style) time and damped feedback */
        f->dly_time_s += (tgt - f->dly_time_s) * 0.0005f;
        float wo = 0.f;
        if (wow > 0.f) { f->wow_ph += wstep; if (f->wow_ph > 2 * M_PI) f->wow_ph -= 2 * M_PI; wo = wow * (float)sin(f->wow_ph); }
        float rp = (float)f->dly_w - clampf(f->dly_time_s + wo, 4.f, (float)(CD_DLY_MAX - 4));
        while (rp < 0) rp += CD_DLY_MAX;
        int r0 = (int)rp;
        if (r0 >= CD_DLY_MAX) { r0 = 0; rp = 0; }  /* float rounding at the wrap */
        float fr = rp - r0; int r1 = r0 + 1 == CD_DLY_MAX ? 0 : r0 + 1;
        float dl = f->dly[2 * r0] * (1 - fr) + f->dly[2 * r1] * fr;
        float dr = f->dly[2 * r0 + 1] * (1 - fr) + f->dly[2 * r1 + 1] * fr;
        f->damp[0] += dc * (dl - f->damp[0]);
        f->damp[1] += dc * (dr - f->damp[1]);
        float rl = f->damp[0], rr = f->damp[1];
        if (lowcut) { f->hp[0] += hc * (rl - f->hp[0]); f->hp[1] += hc * (rr - f->hp[1]); rl -= f->hp[0]; rr -= f->hp[1]; }
        if (dsat) { rl = tanhf(rl * dg) / dg; rr = tanhf(rr * dg) / dg; }
        float wl, wr;
        if (ping) { wl = 0.5f * (x[0] + x[1]) + fb * rr; wr = fb * rl; }
        else { wl = x[0] + fb * rl; wr = x[1] + fb * rr; }
        f->dly[2 * f->dly_w] = clampf(wl, -4.f, 4.f);
        f->dly[2 * f->dly_w + 1] = clampf(wr, -4.f, 4.f);
        if (++f->dly_w == CD_DLY_MAX) f->dly_w = 0;

        st[2 * i] = x[0] + mix * dl;
        st[2 * i + 1] = x[1] + mix * dr;
    }
}

/* ------------------------------------------------- the glue compressor */

/* The loops' mix held together: Glue sets how low it starts (-14 to -32 dB
 * RMS) and how hard it holds (up to 4:1, a soft knee), with part of what it
 * takes off given back. Both sides move together, and the lowest bass counts
 * for less, so a kick doesn't pump everything. */
static void glue_reset(Glue *c) { memset(c, 0, sizeof *c); c->g = c->gt = 1.f; }

static void glue_block(Glue *c, const float *p, float *st, int n)
{
    float amt = clampf(p[P_GLUE], 0.f, 1.f);
    if (amt < 0.005f && fabsf(c->g - 1.f) < 1e-4f) { if (c->det > 0.f || c->g != 1.f) glue_reset(c); return; }
    float slope = 0.75f * (amt < 0.4f ? amt * 2.5f : 1.f), thr = -14.f - 18.f * amt, mk = 0.45f * slope * (-10.f - thr);
    float att = 1.f - expf(-8.f / (clampf(p[P_GLUE_ATT], 0.3f, 100.f) * 0.001f * CD_SR));
    float rel = 1.f - expf(-8.f / (clampf(p[P_GLUE_REL], 20.f, 3000.f) * 0.001f * CD_SR));
    const float kd = 0.0042f, kh = 0.0118f, knee = 8.f;   /* 5 ms RMS; a 90 Hz low-cut on what it listens to */
    for (int i = 0; i < n; i++) {
        float l = st[2 * i], r = st[2 * i + 1], m = 0.5f * (l + r), s = 0.5f * (l - r);
        c->hp += kh * (m - c->hp);
        float h = m - 0.7f * c->hp;
        c->det += kd * (h * h + s * s - c->det);
        if (++c->cnt >= 8) {
            c->cnt = 0;
            float over = 10.f * log10f(c->det + 1e-12f) - thr, t;
            if (over <= -knee / 2) t = 0.f;
            else if (over >= knee / 2) t = slope * over;
            else t = slope * (over + knee / 2) * (over + knee / 2) / (2 * knee);
            c->gr += (t - c->gr) * (t > c->gr ? att : rel);
            c->gt = db2lin(mk - c->gr);
        }
        c->g += (c->gt - c->g) * 0.1f;
        st[2 * i] = l * c->g; st[2 * i + 1] = r * c->g;
    }
}

/* ------------------------------------------------- a track's EQ and filter */

static void bq_shelf(float *b, float hz, float db, int high)
{
    float A = powf(10.f, db / 40.f), w = 2.f * (float)M_PI * hz / CD_SR, cs = cosf(w), al = sinf(w) * 0.70710678f, sq = 2.f * sqrtf(A) * al;
    float c = high ? -cs : cs;     /* the high shelf is the low one mirrored */
    float a0 = (A + 1) + (A - 1) * c + sq;
    float sg = high ? -1.f : 1.f;
    b[0] = A * ((A + 1) - (A - 1) * c + sq) / a0;
    b[1] = sg * 2 * A * ((A - 1) - (A + 1) * c) / a0;
    b[2] = A * ((A + 1) - (A - 1) * c - sq) / a0;
    b[3] = sg * -2 * ((A - 1) + (A + 1) * c) / a0;
    b[4] = ((A + 1) + (A - 1) * c - sq) / a0;
}

static void bq_peak(float *b, float hz, float db, float q)
{
    float A = powf(10.f, db / 40.f), w = 2.f * (float)M_PI * hz / CD_SR, al = sinf(w) / (2 * q), a0 = 1 + al / A;
    b[0] = (1 + al * A) / a0; b[1] = b[3] = -2 * cosf(w) / a0; b[2] = (1 - al * A) / a0; b[4] = (1 - al / A) / a0;
}

float eng_tfilt_hz(float f) { return f < 0 ? 20000.f * powf(200.f, f) : 20.f * powf(400.f, f); }

/* once a block: the settings smoothed, the coefficients when they moved */
static void eq_prep(TrackEq *q, const float *tp)
{
    const float want[5] = { clampf(tp[P_EQ_LOW], -24.f, 24.f), clampf(tp[P_EQ_MID], -24.f, 24.f), clampf(tp[P_EQ_HIGH], -24.f, 24.f),
                            clampf(tp[P_TFILT], -1.f, 1.f), clampf(tp[P_TRES], 0.f, 0.97f) };
    static const float near[5] = { 0.02f, 0.02f, 0.02f, 0.002f, 0.002f };
    int moved = !q->ready;
    for (int i = 0; i < 5; i++) {
        if (q->v[i] == want[i]) continue;
        float d = want[i] - q->v[i];
        q->v[i] = !q->ready || fabsf(d) < near[i] ? want[i] : q->v[i] + d * 0.25f;
        moved = 1;
    }
    if (!moved) return;
    q->ready = 1;
    q->eq_on = q->v[0] != 0.f || q->v[1] != 0.f || q->v[2] != 0.f;
    if (q->eq_on) { bq_shelf(q->b[0], 150.f, q->v[0], 0); bq_peak(q->b[1], 1000.f, q->v[1], 0.7f); bq_shelf(q->b[2], 5000.f, q->v[2], 1); }
    float f = q->v[3];
    int on = f < 0.f ? -1 : f > 0.f ? 1 : 0;
    if (on != q->f_on) { q->ic1[0] = q->ic1[1] = q->ic2[0] = q->ic2[1] = 0.f; q->f_on = on; }
    if (on) {
        /* from open: 20 kHz down to 100 Hz, or 20 Hz up to 8 kHz */
        float fc = eng_tfilt_hz(f);
        float g = tanf((float)M_PI * clampf(fc, 20.f, 0.45f * CD_SR) / CD_SR);
        q->k = 2.f - 2.f * q->v[4];
        q->a1 = 1.f / (1.f + g * (g + q->k)); q->a2 = g * q->a1; q->a3 = g * q->a2;
    }
}

static inline void eq_run(TrackEq *q, float *l, float *r)
{
    if (!q->eq_on && !q->f_on) return;
    float x[2] = { *l, *r };
    for (int c = 0; c < 2; c++) {
        float v = x[c];
        if (q->eq_on)
            for (int j = 0; j < 3; j++) {
                const float *b = q->b[j]; float *z = q->z[j][c];
                float y = b[0] * v + z[0];
                z[0] = b[1] * v - b[3] * y + z[1];
                z[1] = b[2] * v - b[4] * y;
                v = y;
            }
        if (q->f_on) {
            float v3 = v - q->ic2[c], v1 = q->a1 * q->ic1[c] + q->a2 * v3, v2 = q->ic2[c] + q->a2 * q->ic1[c] + q->a3 * v3;
            q->ic1[c] = 2.f * v1 - q->ic1[c]; q->ic2[c] = 2.f * v2 - q->ic2[c];
            v = q->f_on < 0 ? v2 : v - q->k * v1 - v2;
        }
        x[c] = v;
    }
    *l = x[0]; *r = x[1];
    q->hot = 1;
}

/* the track fell silent: nothing left ringing for when it starts again */
static inline void eq_rest(TrackEq *q)
{
    if (!q->hot) return;
    memset(q->z, 0, sizeof q->z);
    q->ic1[0] = q->ic1[1] = q->ic2[0] = q->ic2[1] = 0.f;
    q->hot = 0;
}

/* ------------------------------------------------------------ engine */

/* the take changed (what a session has to save again) */
static void edited(Engine *e, Track *t) { t->edit = __atomic_add_fetch(&e->edit_seq, 1, __ATOMIC_RELAXED); }

double eng_tempo_bar(const float *p)
{
    int beats = (int)p[P_BEATS]; if (beats < 1) beats = 1;
    return p[P_TEMPO_ON] > 0.5f ? 60.0 / clampd(p[P_TEMPO], 20, 400) * beats * CD_SR : 0;
}

/* the bar jumped, started or changed length: what came in before isn't on it */
static void bar_moved(Engine *e) { e->cap_run0 = e->out_total; e->cap_cyc = e->tr.cyc; }

/* the bar is that many frames from now on, at bar 1 (0: none) */
static void bar_start(Engine *e, double cyc)
{
    e->tr.cyc = cyc; e->tr.phase = 0; e->tr.rate = cyc > 0 ? 1.0 / cyc : 0; e->tr.running = cyc > 0;
    bar_moved(e);
}

int eng_init(Engine *e, int max_seconds)
{
    memset(e, 0, sizeof(*e));
    pthread_mutex_init(&e->buf_mx, NULL);
    e->scene_req = e->scene_cur = -1;
    e->clk_n = -1; e->clk_beat = -1;
    glue_reset(&e->glue);
    for (int i = 0; i < CD_TRACKS; i++) {
        Track *t = &e->trk[i];
        t->cap = max_seconds * CD_SR;
        t->buf = calloc((size_t)t->cap * 2, sizeof(float));
        if (!t->buf) { eng_free(e); return -1; }
        eng_default_track(t->p);
        t->gs = t->p[P_FX_SEND];
        t->xy = 1.f;
        t->last_od = -1;
    }
    e->msc.ring = calloc((size_t)MSC_RING * 2, sizeof(float));
    e->msc.yring = calloc((size_t)MSC_RING * 2, sizeof(float));
    e->msc.pos_ago = -1;
    e->cap_ring = calloc((size_t)CD_CAP_RING * 2, sizeof(float));
    e->cap_trk = calloc((size_t)CD_CAP_RING_T * 2 * CD_TRACKS, sizeof(float));   /* untouched (no memory) until Per track */
    if (!e->cap_ring || !e->cap_trk || !e->msc.ring || !e->msc.yring || fx_init(&e->fx) || verb_init(&e->verb) || fx_init(&e->fx_in) || verb_init(&e->verb_in)) { eng_free(e); return -1; }
    eng_default_params(e->p);
    fx_reset(&e->fx, e->p);
    fx_reset(&e->fx_in, e->p);
    e->in_block = 512;
    e->lat_frames = 3 * 512;
    e->priming = 1;
    e->margin = 64;
    e->in_ratio = 1.0;
    e->tr.ticks = -1;
    return 0;
}

static void undo_reset(Engine *e, Track *t);
static void bury(Engine *e, float *b);
static void free_dead(Engine *e) { while (e->ndead) free(e->dead[--e->ndead]); }

void eng_free(Engine *e)
{
    for (int i = 0; i < CD_TRACKS; i++) {
        Track *t = &e->trk[i];
        free(t->buf); t->buf = NULL;
        undo_reset(e, t);
    }
    free_dead(e);
    free(e->cap_ring); free(e->cap_trk); e->cap_ring = e->cap_trk = NULL;
    fx_free(&e->fx);
    verb_free(&e->verb);
    fx_free(&e->fx_in);
    verb_free(&e->verb_in);
    free(e->msc.ring); e->msc.ring = NULL;
    free(e->msc.yring); e->msc.yring = NULL;
}

double eng_rate(const float *tp, float bend)
{
    return pow(2.0, (tp[P_PITCH] + tp[P_FINE] / 100.0 + bend) / 12.0);
}

double eng_time_rate(const float *tp, float bend) { return tp[P_STRETCH] > 0.5f ? 1.0 : eng_rate(tp, bend); }

/* The loop region [ls, le) as set by the user, and the crossfade length xf.
 * What plays is [ls, le - xf): its first xf frames are blended with the last
 * xf frames of the region, so the seam where it wraps doesn't click. The
 * window is a part of what plays, the seam on top of it: a quarter of four
 * bars is a bar exactly, and stays on the bar. */
static void loop_region(int len, const float *tp, int *ls, int *le, int *xf)
{
    float a = clampf(tp[P_LOOP_START], 0.f, 1.f), b = clampf(tp[P_LOOP_END], 0.f, 1.f);
    if (b < a) { float t = a; a = b; b = t; }
    int whole = len - (CD_XFADE < len / 4 ? CD_XFADE : len / 4);   /* what plays with the window open */
    int s = (int)(a * whole), L = a <= 0.f && b >= 1.f ? whole : (int)(((double)b - a) * whole + 0.5);
    if (L < MIN_TAKE / 4) L = MIN_TAKE / 4 < whole ? MIN_TAKE / 4 : whole;
    if (s + L > whole) s = whole - L;
    int f = CD_XFADE < L / 3 ? CD_XFADE : L / 3;
    if (s + L + f > len) f = len - s - L;
    *ls = s; *le = s + L + f; *xf = f;
}

void eng_loop_range(const Engine *e, int t, int *ls, int *le)
{
    int xf; loop_region(e->trk[t].len, e->trk[t].p, ls, le, &xf); *le -= xf;
}

void eng_play_range(const Engine *e, int t, int *ls, int *le)
{
    const Track *tk = &e->trk[t]; float w[P_TRACK_N]; int xf;
    w[P_LOOP_START] = tk->p[P_LOOP_START]; w[P_LOOP_END] = tk->p[P_LOOP_END];
    mv_put_window(w, tk->win);
    loop_region(tk->len, w, ls, le, &xf); *le -= xf;
}

static int lock_mode(const Track *t) { return t->synced && t->p[P_SYNC] < 0.5f; }
int eng_track_synced(const Engine *e, int t) { return lock_mode(&e->trk[t]) && e->trk[t].len > 0; }
int eng_track_has(const Engine *e, int t) { return e->trk[t].len > 1 && e->trk[t].rec_state != ST_REC; }

/* another track already keeps the bar */
static int other_synced(const Engine *e, const Track *self)
{
    for (int i = 0; i < CD_TRACKS; i++) {
        const Track *t = &e->trk[i];
        if (t == self) continue;
        if (t->len > 0 && t->rec_state != ST_REC && lock_mode(t)) return 1;
        if (t->rec_state == ST_REC && (t->rec_sync || t->rec_first)) return 1;
    }
    return 0;
}

/* take lengths in bars: 1/4, 1/2, 1, 2, 3, ... */
static double snap_up(double x) { return x <= 0.25 ? 0.25 : x <= 0.5 ? 0.5 : ceil(x - 1e-9); }
static double snap_down(double x) { return x >= 1 ? floor(x + 1e-9) : x >= 0.5 ? 0.5 : x >= 0.25 ? 0.25 : 0; }
static double snap_near(double x) { return x < 0.375 ? 0.25 : x < 0.75 ? 0.5 : floor(x + 0.5); }

/* stride 2: stereo, the shared lane (copied into the tracks'); CD_LANES: every lane */
static void push_frames(Engine *e, const float *in, int stride, int frames)
{
    uint32_t w = __atomic_load_n(&e->ring_w, __ATOMIC_RELAXED);
    uint32_t r = __atomic_load_n(&e->ring_r, __ATOMIC_ACQUIRE);
    for (int i = 0; i < frames; i++) {
        if (w - r >= CD_RING) { e->overruns++; break; }
        float *d = &e->ring[(w & (CD_RING - 1)) * CD_LANES];
        const float *s = &in[(size_t)i * (size_t)stride];
        if (stride == CD_LANES) for (int c = 0; c < CD_LANES; c++) d[c] = s[c];
        else for (int c = 0; c < CD_LANES; c += 2) d[c] = s[0], d[c + 1] = s[1];
        w++;
    }
    __atomic_store_n(&e->ring_w, w, __ATOMIC_RELEASE);
}
void eng_push_input(Engine *e, const float *in, int frames) { push_frames(e, in, 2, frames); }
void eng_push_lanes(Engine *e, const float *lanes, int frames) { push_frames(e, lanes, CD_LANES, frames); }

/* the transport follows something else now: always with Sync to MIDI, with
 * Auto while a clock or a leading Brick comes */
static int follows_now(const Engine *e)
{
    int m = (int)(e->p[P_CLOCK] + 0.5f);
    return m == CLOCK_MIDI || (e->tr.following && (m == CLOCK_AUTO || e->tr.wifi));
}

/* something is on the bar, but for that track: a clock, a set tempo or a synced loop */
static int bar_used(const Engine *e, const Track *but) { return follows_now(e) || eng_tempo_bar(e->p) > 0 || other_synced(e, but); }
int eng_bar_used(const Engine *e) { return bar_used(e, NULL); }

static void ev_push(Engine *e, uint8_t msg, double t, double pos, double bpm)
{
    uint32_t w = __atomic_load_n(&e->ev_w, __ATOMIC_RELAXED);
    uint32_t r = __atomic_load_n(&e->ev_r, __ATOMIC_ACQUIRE);
    if (w - r >= CD_EVQ) return;
    ClockEv *ev = &e->evq[w & (CD_EVQ - 1)];
    ev->msg = msg, ev->t = t, ev->pos = pos, ev->bpm = bpm;
    __atomic_store_n(&e->ev_w, w + 1, __ATOMIC_RELEASE);
}

void eng_link_pos(Engine *e, double pos16, double bpm, int playing, double t)
{
    ev_push(e, playing ? 0xF0 : 0xF1, t, pos16, bpm);
}

void eng_wifi_pos(Engine *e, double pos16, double bpm, int playing, double t)
{
    ev_push(e, playing ? 0xF2 : 0xF3, t, pos16, bpm);
}

int eng_heard(Engine *e, double t, double *pos16, double *bpm, int *running, int *following)
{
    Transport *tr = &e->tr;
    for (int tries = 0; tries < 8; tries++) {
        uint32_t s0 = __atomic_load_n(&tr->snap_seq, __ATOMIC_ACQUIRE);
        if (s0 & 1) continue;
        double st = tr->snap_t, ph = tr->snap_phase, rate = tr->snap_rate;
        int beats = tr->snap_beats, run = tr->snap_run, fol = tr->snap_follow;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (__atomic_load_n(&tr->snap_seq, __ATOMIC_RELAXED) != s0) continue;
        if (!s0 || beats < 1) return 0;
        *pos16 = (ph + (run ? (t - st) * rate : 0.0)) * beats * 4.0;
        *bpm = rate * beats * 60.0;
        *running = run;
        *following = fol;
        return 1;
    }
    return 0;
}

void eng_midi_clock(Engine *e, uint8_t msg, double t) { ev_push(e, msg, t, 0, 0); }

static void later_off(Later *l, int what) { __atomic_fetch_and(&l->on, ~(1u << what), __ATOMIC_ACQ_REL); }

static void do_clear(Engine *e, Track *t)
{
    edited(e, t);
    t->playing = 0; t->overdub = 0; t->rec_state = ST_IDLE; later_off(&t->later, LT_PLAY);
    t->len = 0; t->rec_pos = 0; t->pos = 0;
    t->play_g = 0; t->clear_pending = 0; t->decay_armed = 0; t->xleft = 0;
    t->version++;
}

static void start_rec(Engine *e, Track *t, double phase0, int sync, int first)
{
    t->playing = 0; t->overdub = 0; t->clear_pending = 0; t->undo_stale = 1; later_off(&t->later, LT_PLAY);
    t->rec_pos = 0; t->len = 0; t->rec_state = ST_REC; t->play_g = 0; t->decay_armed = 0;
    t->rec_sync = sync; t->rec_first = first; t->stop_cyc = 0; t->stop_len = 0;
    t->phase0 = phase0; t->synced = 0; t->xleft = 0; t->counting = 0; t->st.on = 0;
    edited(e, t);
    if (first) { e->tr.cyc = 0; e->tr.running = 0; e->tr.rate = 0; }
    t->version++;
}

static void recount(Engine *e);
static void finish_rec(Engine *e, Track *t)
{
    int len = t->rec_pos;
    t->rec_state = ST_IDLE;
    if (t->rec_sync) {
        if (t->stop_len <= 0) {
            /* ended before the bar it was going to (the buffer filled, the
             * clock stopped): keep what fits a whole length */
            double ec = e->tr.phase - t->phase0, c = snap_down(ec);
            if (c <= 0 || ec <= 0) len = 0;
            else { t->stop_cyc = c; t->stop_len = (int)(len * c / ec); }
        }
        if (len) {
            if (t->stop_len + CD_XFADE < len) len = t->stop_len + CD_XFADE;
            int xf = CD_XFADE < len / 4 ? CD_XFADE : len / 4;
            t->cycles = t->stop_cyc;
            t->cyc_rec = (double)(len - xf) / t->stop_cyc;
            t->synced = len >= MIN_TAKE;
            if (!t->synced) len = 0;
        }
    } else {
        len = len >= MIN_TAKE ? len : 0;
        t->synced = 0;
        if (t->rec_first && len) {
            /* the first synced take is one bar long and starts the transport */
            int xf = CD_XFADE < len / 4 ? CD_XFADE : len / 4;
            double play = len - xf;
            bar_start(e, play); recount(e);
            t->phase0 = 0; t->cyc_rec = play; t->cycles = 1; t->synced = 1;
        }
    }
    edited(e, t);
    t->rec_sync = t->rec_first = 0;
    t->len = len;
    t->p[P_LOOP_START] = 0.f; t->p[P_LOOP_END] = 1.f;
    int ls, le, xf; loop_region(len, t->p, &ls, &le, &xf);
    t->pos = t->p[P_REVERSE] > 0.5f && len ? le - xf - 1 : 0;
    t->snap = 1;
    t->playing = len > 0 && e->p[P_AUTOPLAY] > 0.5f;
    t->version++;
}

/* stop a synced take on the bar: the shortest whole length that holds what
 * was played (pressed up to a 1/16 bar late still ends on the bar just gone) */
static void quantized_stop(Engine *e, Track *t)
{
    double ec = e->tr.phase - t->phase0;
    double c = snap_up(ec - 1.0 / 16);
    t->stop_cyc = c;
    if (ec >= c && ec > 0) {
        t->stop_len = (int)lround(t->rec_pos * c / ec);
        if (t->stop_len < 1) t->stop_len = 1;
        if (t->rec_pos >= t->stop_len + CD_XFADE) finish_rec(e, t);
    }
}

static void arm(Track *t, int sync)
{
    t->rec_state = ST_ARMED; t->arm_sync = sync; t->playing = 0; t->overdub = 0;
    t->arm_cyc = -1e18; t->counting = 0;
}

/* armed on the bar, after the count-in: from bar 1 when nothing plays, else
 * over the bars that are left (another clock's bars are never moved) */
static void count_in(Engine *e, Track *t)
{
    int bars = clampi((int)(e->p[P_COUNT_IN] + 0.5f), 0, 4);
    if (!bars || follows_now(e)) return;
    int busy = 0;
    for (int k = 0; k < CD_TRACKS; k++) {
        const Track *o = &e->trk[k];
        if (o != t && ((o->playing && o->len > 0) || o->rec_state != ST_IDLE)) busy = 1;
    }
    if (!busy) { e->tr.phase = 0; e->tr.bar_edge = 0; e->clk_beat = -1; bar_moved(e); }
    t->arm_cyc = floor(e->tr.phase + 1e-9) + bars;
    t->counting = bars;
}

/* the bars start again from 0: a count-in under way goes on from there */
static void recount(Engine *e)
{
    for (int k = 0; k < CD_TRACKS; k++) {
        Track *t = &e->trk[k];
        if (t->rec_state == ST_ARMED && t->counting) t->arm_cyc = t->counting;
    }
}

static void play_flip(Track *t)
{
    if (t->rec_state == ST_REC || t->len <= 0 || t->clear_pending) return;
    t->playing = !t->playing;
    if (!t->playing) t->overdub = 0;
    else if (t->play_g <= 0.f) {
        int ls, le, xf; loop_region(t->len, t->p, &ls, &le, &xf);
        t->pos = t->p[P_REVERSE] > 0.5f ? le - xf - 1 : ls; t->snap = 1;
    }
}

static void handle_cmds(Engine *e, Track *t)
{
    int c = __atomic_exchange_n(&t->cmd, 0, __ATOMIC_ACQ_REL);
    if (!c) return;
    if (c & CMD_CLEAR) {
        /* fade out first when something is playing; render() clears at the end of the fade */
        if (t->rec_state == ST_REC || t->play_g <= 0.f) do_clear(e, t);
        else { t->playing = 0; t->overdub = 0; t->rec_state = ST_IDLE; t->clear_pending = 1; }
        return;
    }
    if (c & CMD_REC) {
        if (t->rec_state == ST_REC) {
            if (!t->rec_sync) finish_rec(e, t);
            else if (t->stop_cyc <= 0) quantized_stop(e, t);
        } else if (t->rec_state == ST_ARMED) { t->rec_state = ST_IDLE; t->counting = 0; }
        else if (!e->busy) {
            int want_sync = t->p[P_SYNC] < 0.5f, midi = follows_now(e);
            int first = want_sync && !bar_used(e, t);
            if (want_sync && !first) {
                if (!e->tr.running || e->p[P_REC_WAIT] > 0.5f || (e->p[P_COUNT_IN] > 0.5f && !midi)) { arm(t, 1); count_in(e, t); }
                else start_rec(e, t, e->tr.phase, 1, 0);
            } else if (e->p[P_TRIGGER] > 0.5f) arm(t, 0);
            else start_rec(e, t, e->tr.phase, 0, first);
        }
    }
    if (t->clear_pending) return;
    if (c & CMD_PLAY) play_flip(t);
    if ((c & CMD_ODUB) && t->rec_state != ST_REC && t->len > 0 && !e->busy) {
        if (t->overdub) t->overdub = 0;
        else {
            t->overdub = 1; t->last_od = -1;
            if (!t->playing) {
                if (t->play_g <= 0.f) {
                    int ls, le, xf; loop_region(t->len, t->p, &ls, &le, &xf);
                    t->pos = t->p[P_REVERSE] > 0.5f ? le - xf - 1 : ls; t->snap = 1;
                }
                t->playing = 1;
            }
        }
    }
}

/* Layers that pile up past -2 dB are rounded off like tape instead of hard
 * clipped: unchanged up to 0.8, then easing towards 1.0 (same slope at the
 * knee, so no edge). Below the knee it changes nothing. */
static inline float sat(float x)
{
    float a = fabsf(x);
    if (a <= 0.8f) return x;
    float y = 0.8f + 0.2f * tanhf((a - 0.8f) * 5.f);
    return x < 0 ? -y : y;
}

/* A track turned up until it would distort (volume past 100%, a hot take)
 * is rounded off warmly instead of clipped: untouched below the knee, then
 * easing towards full scale with the same slope at the knee, so nothing
 * changes until it would clip. The knee is a little lower on the positive
 * side, which adds the even harmonics that make tape and valves sound warm;
 * the offset that leaves is taken out of the distortion alone (dc), so a
 * clean signal is never filtered. */
static inline float warm_clip(float x, float *dc)
{
    float a = fabsf(x), k = x > 0 ? 0.75f : 0.9f;
    if (a <= k && fabsf(*dc) < 1e-7f) return x;
    float y = x;
    if (a > k) { y = k + (1 - k) * tanhf((a - k) / (1 - k)); if (x < 0) y = -y; }
    float d = y - x;
    *dc += (d - *dc) * 0.0013f;          /* ~10 Hz */
    if (fabsf(*dc) < 1e-7f && a <= k) *dc = 0;
    return x + d - *dc;
}

static inline void od_write(float *buf, int idx, float il, float ir, float keep)
{
    buf[2 * idx] = sat(buf[2 * idx] * keep + il);
    buf[2 * idx + 1] = sat(buf[2 * idx + 1] * keep + ir);
}

/* overdub one loop frame; the crossfaded head also writes its tail partner,
 * so what plays there is keep * old + input exactly */
static inline void od_write_loop(float *buf, int idx, int ls, int le, int xf, float il, float ir, float keep)
{
    od_write(buf, idx, il, ir, keep);
    if (idx - ls < xf) od_write(buf, le - xf + (idx - ls), il, ir, keep);
}

/* Decay: Wear. Each pass takes a little off the highs, and here and there a flake of the oxide comes off for good:
 * a short dip in the level. amount is Loop decay's (0-0.5). */
#define WEAR_FLAKES 1.0f      /* flakes a second of tape, at an amount of 1 */
#define WEAR_LEVEL 0.1f       /* how much of the amount the level sinks by, a pass */

static float wear_rnd(Wear *w)
{
    uint32_t x = w->rnd ? w->rnd : 0x2545F491u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    w->rnd = x;
    return (float)(x >> 8) * (1.f / 16777216.f);
}

static void wear_begin(Wear *w) { w->was[0].i = w->was[1].i = -1; w->len = 0; }

/* the level left under the head this frame (1: no flake) */
static inline float wear_flake(Wear *w, float amount)
{
    if (!w->len) {
        if (wear_rnd(w) >= amount * (WEAR_FLAKES / CD_SR)) return 1.f;
        w->at = 0;
        w->len = (int)(CD_SR * (0.02f + 0.08f * wear_rnd(w)));
        w->depth = 0.3f + 0.6f * wear_rnd(w);
    }
    float u = (float)w->at / w->len, y = 4.f * u * (1.f - u);
    if (++w->at >= w->len) w->len = 0;
    return 1.f - w->depth * y * y;
}

/* frame i as it was before this pass wrote it; one outside the loop is taken as the same as f, beside it */
static inline void wear_was(const Wear *w, const float *buf, int i, int ls, int le, const float *f, float *l, float *r)
{
    for (int k = 0; k < 2; k++)
        if (w->was[k].i == i) { *l = w->was[k].l; *r = w->was[k].r; return; }
    if (i < ls || i >= le) { *l = f[0]; *r = f[1]; }
    else { *l = buf[2 * i]; *r = buf[2 * i + 1]; }
}

/* the highs off frame i: it leans on the ones either side. The same both ways, so however many passes, the loop
 * never moves in time */
static inline void wear_frame(Wear *w, int k, float *buf, int i, int ls, int le, float amount)
{
    float *f = &buf[2 * i], h = amount * 0.5f, al, ar, bl, br;
    wear_was(w, buf, i - 1, ls, le, f, &al, &ar);
    wear_was(w, buf, i + 1, ls, le, f, &bl, &br);
    w->was[k].i = i; w->was[k].l = f[0]; w->was[k].r = f[1];
    f[0] += h * (al + bl - 2 * f[0]);
    f[1] += h * (ar + br - 2 * f[1]);
}

/* one loop frame, before od_write_loop writes it: the end first, as its first frame follows the loop's last */
static inline void wear_loop(Wear *w, float *buf, int idx, int ls, int le, int xf, float amount)
{
    if (idx - ls < xf) wear_frame(w, 1, buf, le - xf + (idx - ls), ls, le, amount);
    wear_frame(w, 0, buf, idx, ls, le, amount);
}

/* the loop's sample at q in [ls, le - xf), with the seam crossfade */
static inline void loop_val(const float *buf, int ls, int le, int xf, int q, float *l, float *r)
{
    int d = q - ls;
    if (d < xf) {
        float t = (d + 0.5f) / xf;
        int j = le - xf + d;
        *l = buf[2 * q] * t + buf[2 * j] * (1 - t);
        *r = buf[2 * q + 1] * t + buf[2 * j + 1] * (1 - t);
    } else { *l = buf[2 * q]; *r = buf[2 * q + 1]; }
}

static inline double wrap(double p, int ls, int L)
{
    if (p >= ls && p < ls + L) return p;
    p = fmod(p - ls, (double)L); if (p < 0) p += L;
    if (p >= L) p = 0;
    return ls + p;
}

/* the loop at position p (inside [ls, le - xf)), linearly interpolated */
static inline void loop_at(const float *buf, int ls, int le, int xf, double p, float *l, float *r)
{
    int end = le - xf;
    int i0 = (int)p; float fr = (float)(p - i0);
    if (i0 >= end) i0 = end - 1;
    int i1 = i0 + 1 >= end ? ls : i0 + 1;
    float l0, r0, l1, r1;
    loop_val(buf, ls, le, xf, i0, &l0, &r0);
    loop_val(buf, ls, le, xf, i1, &l1, &r1);
    *l = l0 * (1 - fr) + l1 * fr;
    *r = r0 * (1 - fr) + r1 * fr;
}

/* per block, per track */
typedef struct {
    int ls, le, xf, end, L;
    double speed;              /* buffer frames per output frame (signed) */
    double vr; int str;        /* time-stretch: the voice's own speed (its pitch); on */
    int rev, lock, gate;
    float keep; int decay_always;
    float wear;                /* Decay: Wear: how much, or 0 */
    float gl, gr;              /* output gain targets */
    float send, vsend;         /* FX and reverb send targets */
    int scat;                  /* scatter on */
    const float *tp;           /* the settings it plays with: the track's, or m */
    float m[P_TRACK_N];        /* ... a copy, moved */
    double wv;                 /* what a move does to the tape's speed (1: nothing) */
    double scbar;              /* the take's frames per bar for scatter (0: the window is a bar) */
} TC;

/* the playhead's speed and the voice's own, both signed, from the pitch's and the time's; whether they part, so it is
 * time-stretched (a clock's drift of a few cents stays tape). Live and in a mixdown alike */
static int voice_speed(const float *tp, int L, double pitch, double sp, int moving, double *speed, double *vr)
{
    int rev = tp[P_REVERSE] > 0.5f;
    *speed = rev ? -sp : sp; *vr = rev ? -pitch : pitch;
    return tp[P_STRETCH] > 0.5f && L > 2048 && (moving || fabs(pitch - sp) > 0.007);
}

/* the level on each side: a pan that is a stereo balance with equal power, unity in the middle */
static void pan_gains(const float *tp, float vol, float *gl, float *gr)
{
    double a = (clampf(tp[P_PAN], -1.f, 1.f) + 1.0) * M_PI / 4;
    *gl = vol * (float)fmin(1.0, M_SQRT2 * cos(a));
    *gr = vol * (float)fmin(1.0, M_SQRT2 * sin(a));
}

/* tape whose speed a move pulls about: it runs ahead of its place and falls behind it, but is always drawn
 * back (over about a second), so the loop stays on its bar. What it moves by this frame, on top of speed */
#define WOB_KEEP (1.0 - 1.0 / CD_SR)
static inline double wobble(double *wob, double wv, double speed)
{
    if (wv == 1.0 && *wob == 0.0) return 0.0;
    double was = *wob, w = (was + (wv - 1.0) * speed) * WOB_KEEP;
    if (wv == 1.0 && fabs(w) < 0.005) w = 0.0;
    *wob = w;
    return w - was;
}

static void prep(const Engine *e, const Track *t, TC *c)
{
    const float *tp = t->p;
    memset(c, 0, sizeof *c);
    double bent = 1.0;
    int moving = mv_on(tp);
    if (moving) {
        memcpy(c->m, tp, sizeof c->m);
        bent = mv_track(c->m, t->mv); mv_put_window(c->m, t->win);
        moving = mv_has(tp, MV_PITCH); tp = c->m;
    }
    c->tp = tp;
    if (t->len > 1) {
        loop_region(t->len, tp, &c->ls, &c->le, &c->xf);
        c->end = c->le - c->xf; c->L = c->end - c->ls;
    }
    double pitch = eng_rate(tp, t->bend), user = eng_time_rate(tp, t->bend);
    c->rev = tp[P_REVERSE] > 0.5f;
    int sy = lock_mode(t);
    c->gate = !sy || e->tr.running;
    c->lock = sy && e->tr.running && fabs(user - 1.0) < 1e-9;
    double sp = sy ? (e->tr.running ? user * t->cyc_rec * e->tr.rate : 0) : user;
    c->wv = tp[P_STRETCH] > 0.5f ? 1.0 : bent;
    c->str = voice_speed(tp, c->L, pitch * bent, sp, moving, &c->speed, &c->vr);
    /* loop decay: each pass of the write head scales the loop by keep, so
     * layers fade away over time and stacked overdubs can't keep growing */
    c->keep = 1.f - clampf(tp[P_DECAY], 0.f, 1.f);
    c->decay_always = tp[P_DECAY_MODE] > 0.5f && c->keep < 1.f && t->decay_armed;
    if (tp[P_DECAY_MODE] > 1.5f) { c->wear = 1.f - c->keep; c->keep = 1.f - WEAR_LEVEL * c->wear; }
    pan_gains(tp, tp[P_MUTE] > 0.5f ? 0.f : tp[P_VOLUME] * clampf(t->xy, 0.f, 1.f), &c->gl, &c->gr);
    c->send = clampf(tp[P_FX_SEND], 0.f, 1.f);
    c->vsend = clampf(tp[P_VERB_SEND], 0.f, 1.f);
    c->scat = tp[P_SC_MODE] >= 0.5f;
    c->scbar = t->synced && t->cyc_rec > 0 ? t->cyc_rec : 0;
}

/* the write head over loop frame i: what is there, faded or worn, and l and r on top */
static inline void write_head(Track *t, const TC *c, int i, float l, float r)
{
    float keep = c->keep;
    if (c->wear > 0.f) {
        wear_loop(&t->wear, t->buf, i, c->ls, c->le, c->xf, c->wear);
        keep *= wear_flake(&t->wear, c->wear);
    }
    od_write_loop(t->buf, i, c->ls, c->le, c->xf, l, r, keep);
}

/* where a locked track plays: the take keeps its place in the bar */
static double lock_target(const Engine *e, const Track *t, const TC *c)
{
    double el = (e->tr.phase - t->phase0) * t->cyc_rec;
    double d = fmod(el - c->ls, (double)c->L);
    if (d < 0) d += c->L;
    if (d >= c->L) d = 0;
    return c->rev ? c->end - 1 - d : c->ls + d;
}

/* the window w changed to [ls, le): at p that is heard, as p is outside it or in either one's seam (where a
 * loop is blended with its end), so it takes a crossfade, even when the new place lines up with the old */
static int win_cut(const LoopWin *w, int ls, int le, int xf, double p)
{
    if (w->ls == ls && w->le == le) return 0;
    return p < ls + xf || p >= le - xf || p < w->ls + w->xf || p >= w->le - w->xf;
}

/* a jump: the old playhead keeps going where it was (next at from), in the
 * window it was in, and fades out under the new one */
static void start_jump(Track *t, double from)
{
    if (t->play_g <= 0.f) return;
    t->xwin = t->win_now;
    t->xpos = from;
    t->xleft = CD_FADE;
}

/* ------------------------------------------------------- time-stretch */

#define ST_XF 480      /* a splice's crossfade: 10 ms */
#define ST_HOP 1440    /* at least this long between them: 30 ms */
#define ST_DEV 480     /* how far the voice may stray: 10 ms */
#define ST_RANGE 576   /* how far around its place a splice looks for a fit: 12 ms (a period of 42 Hz) */

static inline float st_mono(const float *buf, int ls, int le, int xf, double q)
{
    float l, r; int i = (int)wrap(q, ls, le - xf - ls);
    loop_val(buf, ls, le, xf, i, &l, &r);
    return l + r;
}

/* the place around c where the loop goes on most like it does at a: a
 * normalized correlation over the splice, coarse, then to the frame */
static double st_find(const float *buf, int ls, int le, int xf, double a, double c, double vr)
{
    enum { N = 24 };
    int L = le - xf - ls, range = ST_RANGE < L / 4 ? ST_RANGE : L / 4;
    double sp = vr * ((double)ST_XF / N);
    float ref[N], er = 1e-9f;
    for (int j = 0; j < N; j++) { ref[j] = st_mono(buf, ls, le, xf, a + j * sp); er += ref[j] * ref[j]; }
    if (er < 1e-7f) return c;
    int best = 0; float bs = -9.f;
    for (int pass = 0; pass < 2; pass++) {
        int mid = pass ? best : 0, w = pass ? 11 : range, step = pass ? 1 : 12;
        for (int o = mid - w; o <= mid + w; o += step) {
            float x = 0, ee = 1e-9f;
            for (int j = 0; j < N; j++) { float v = st_mono(buf, ls, le, xf, c + o + j * sp); x += v * ref[j]; ee += v * v; }
            float s = x / sqrtf(ee * er) - 0.05f * fabsf((float)o) / ST_RANGE;   /* as good: the nearer */
            if (s > bs) { bs = s; best = o; }
        }
    }
    return c + best;
}

static void st_read(Stretch *s, const float *buf, int ls, int le, int xf, double pos, double speed, double vr, float *l, float *r)
{
    int L = le - xf - ls;
    if (!s->on) { s->on = 1; s->a = pos; s->left = 0; s->age = 0; }
    s->a = wrap(s->a, ls, L);
    if (s->left <= 0 && ++s->age >= ST_HOP) {
        double d = s->a - pos;
        if (d > L / 2.0) d -= L; else if (d < -L / 2.0) d += L;
        if (fabs(d) > ST_DEV) {
            /* back to its place, half of what it will stray by the next one early */
            double c = pos - clampd((vr - speed) * (ST_HOP + ST_XF) * 0.5, -L / 4.0, L / 4.0);
            s->b = s->a;
            s->a = wrap(st_find(buf, ls, le, xf, s->b, c, vr), ls, L);
            s->left = ST_XF; s->age = 0;
        } else s->age = ST_HOP - 240;
    }
    loop_at(buf, ls, le, xf, s->a, l, r);
    if (s->left > 0) {
        float x = (float)s->left / ST_XF, w = x * x * (3.f - 2.f * x), ol, orr;
        s->b = wrap(s->b, ls, L);
        loop_at(buf, ls, le, xf, s->b, &ol, &orr);
        *l += (ol - *l) * w; *r += (orr - *r) * w;
        s->b += vr; s->left--;
    }
    s->a += vr;
}

/* ------------------------------------------------------------ scatter */

/* each slice size in beats (0: a bar) */
static const double SC_SIZE_BEATS[SC_SIZES] = { 0, 2, 1, 2.0 / 3, 0.75, 0.5, 1.0 / 3, 0.375, 0.25, 1.0 / 6, 0.125, 0.0625 };

double sc_bar_stepsf(const float *tp, int beats)
{
    double b = SC_SIZE_BEATS[clampi((int)tp[P_SC_DIV], 0, SC_SIZES - 1)];
    int nb = beats < 1 ? 1 : beats;
    return b > 0 ? nb / b : 1.0;
}

int sc_bar_steps(const float *tp, int beats)
{
    long n = lround(sc_bar_stepsf(tp, beats));
    return n < 1 ? 1 : (int)n;
}

int sc_cycle(const float *tp, int beats)
{
    int e = clampi((int)tp[P_SC_STEPS], 0, 64);
    return e ? e : sc_bar_steps(tp, beats);
}

int sc_steps(const float *tp, int L, double bar, int beats)
{
    double spb = sc_bar_stepsf(tp, beats);
    double step = (bar > 0 ? bar : (double)L) / spb;
    long n = step > 0 ? lround(L / step) : 1;
    return n < 1 ? 1 : n > 4096 ? 4096 : (int)n;
}

static uint32_t sc_hash(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    uint32_t x = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u ^ (c + 0x165667B1u) * 0xC2B2AE3Du ^ (d + 1) * 0x27D4EB2Fu;
    x ^= x >> 15; x *= 0x2C1B3C6Du; x ^= x >> 12; x *= 0x297A2D39u; x ^= x >> 15;
    return x;
}

/* the pattern: the steps it picks (by chance, or a Euclidean rhythm) and
 * what it does to them. The random choices repeat after Pattern length,
 * Variation picks others; the Euclidean rhythm runs on in its own cycle
 * (Steps), so against the bar it can be a polyrhythm. */
void sc_decide(const float *tp, int track, long g, int st, int nsteps, int beats,
               int *hit, int *slice, double *where, int *rev, int *rep, int *mute)
{
    int mode = clampi((int)tp[P_SC_MODE], 0, SC_N - 1);
    float a = clampf(tp[P_SC_AMOUNT], 0.f, 1.f);
    long patlen = (long)sc_bar_steps(tp, beats) << clampi((int)tp[P_SC_BARS], 0, 3);
    long idx = g % patlen; if (idx < 0) idx += patlen;
    uint32_t var = (uint32_t)clampi((int)tp[P_SC_VAR], 0, 999);
    /* Evolve: each time round the pattern, that share of its steps get new
     * choices (a step keeps the ones it got last, up to 64 rounds back) */
    float ev = clampf(tp[P_SC_EVOLVE], 0.f, 1.f);
    if (ev > 0.f && g >= patlen) {
        long gen = g / patlen;
        for (long k = gen; k > 0 && gen - k < 64; k--)
            if (sc_hash(var, (uint32_t)track, (uint32_t)idx, 1000u + (uint32_t)k) * (1.0 / 4294967296.0) < ev) {
                var += (uint32_t)k * 0x9E3779B9u; break;
            }
    }
#define R(salt) (sc_hash(var, (uint32_t)track, (uint32_t)idx, (salt)) * (1.0 / 4294967296.0))
    if (tp[P_SC_TRIG] >= 0.5f) {
        /* Euclidean: Hits as evenly as they go over the cycle, from its first
         * step (turned later by Rotate) */
        int e = sc_cycle(tp, beats), k = clampi((int)tp[P_SC_HITS], 0, e), rot = clampi((int)tp[P_SC_ROT], 0, 63) % e;
        long i = ((g - rot) % e + e) % e;
        *hit = (int)((i * k) % e) < k;
    } else *hit = R(1) < a;
    *slice = st; *where = -1; *rev = 0; *rep = 1; *mute = 0;
    if (mode == SC_CHOP) *mute = !*hit;
    else if (*hit) switch (mode) {
    case SC_SHUFFLE:
        *slice = (int)(R(2) * nsteps);
        break;
    case SC_STUTTER: {
        static const int reps[] = { 2, 2, 3, 4, 4, 6, 8 };
        *rep = reps[(int)(R(2) * 7)];
        if (R(3) < 0.3) *slice = (st + nsteps - 1) % nsteps;   /* hold the last one */
        break;
    }
    case SC_REVERSE:
        *rev = 1;
        break;
    case SC_SCATTER:
        switch ((int)(R(4) * 6)) {
        case 0: *slice = (int)(R(2) * nsteps); break;
        case 1: *rep = 2; break;
        case 2: *rep = 4; break;
        case 3: *rev = 1; break;
        case 4: *slice = (int)(R(2) * nsteps); *rev = 1; break;
        default: *mute = 1; break;
        }
        break;
    case SC_GRAIN: {
        static const int reps[] = { 1, 1, 2, 4 };
        *where = R(2);
        *rep = reps[(int)(R(3) * 4)];
        *rev = R(5) < 0.25;
        break;
    }
    }
#undef R
    if (*slice < 0) *slice = 0;
    if (*slice >= nsteps) *slice = nsteps - 1;
}

/* sc_decide for a player: it changes only at a step (or when a setting does) */
static void sc_decide_c(Scatter *s, const float *tp, int track, long g, int st, int nsteps, int beats,
                        int *hit, int *slice, double *where, int *rev, int *rep, int *mute)
{
    const float *t = tp + P_SC_MODE;
    enum { AMT = P_SC_AMOUNT - P_SC_MODE };
    int key = nsteps * 64 + beats;
    if (!s->cvalid || s->cg != g || s->cn != key || memcmp(s->ctp, t, sizeof s->ctp[0] * AMT) ||
        (!s->hold && s->ctp[AMT] != t[AMT]) || memcmp(s->ctp + AMT + 1, t + AMT + 1, sizeof s->ctp - sizeof s->ctp[0] * (AMT + 1))) {
        sc_decide(tp, track, g, st, nsteps, beats, &s->c_hit, &s->c_slice, &s->c_where, &s->c_rev, &s->c_rep, &s->c_mute);
        s->cg = g; s->cn = key; s->cvalid = 1; memcpy(s->ctp, t, sizeof s->ctp);
    }
    *hit = s->c_hit; *slice = s->c_slice; *where = s->c_where; *rev = s->c_rev; *rep = s->c_rep; *mute = s->c_mute;
}

/* Where scatter's read jumps (a slice from elsewhere, a repeat, backwards),
 * the slice that was playing fades out from exactly where it was, going the
 * way it went, and the new one fades in over Slice attack. Both on a smooth
 * curve (s(x) + s(1 - x) = 1: no dip or bump where the two are the same
 * sound). A short attack only takes the click off the cut; a long one is a
 * swell after it, the old slice gone within 10 ms. Up to SC_VOICES slices
 * fade out at once, so pieces shorter than the fade (a 64th stuttered) never
 * cut one off half way. */
static inline float smooth01(float x)
{
    x = x < 0.f ? 0.f : x > 1.f ? 1.f : x;
    return x * x * (3.f - 2.f * x);
}

/* Slice attack in frames: 1 ms at least (a cut is never hard), 100 ms at most */
static inline int sc_attack_frames(const float *tp)
{
    return (int)(clampf(tp[P_SC_ATTACK], 1.f, 100.f) * CD_SR / 1000.f);
}

/* a jump: what was playing goes on fading out; the new slice starts its attack */
static void sc_jump(Scatter *s, int att)
{
    float g = smooth01(s->att);
    if (g > 1e-4f) {
        int k = 0; float least = 2.f;   /* a free voice, or the quietest */
        for (int i = 0; i < SC_VOICES; i++) {
            const ScFade *v = &s->fade[i];
            float w = v->left > 0 ? v->g0 * smooth01((float)v->left / v->len) : 0.f;
            if (w < least) { least = w; k = i; }
        }
        int rel = att < CD_SR / 100 ? att : CD_SR / 100;
        s->fade[k] = (ScFade){ s->rp + s->rv, s->rv, g, rel, rel };
    }
    s->att = 0.f;
}

/* the new slice's level now, then a frame on in its attack */
static inline float sc_att_step(Scatter *s, int att)
{
    float g = smooth01(s->att);
    if (s->att < 1.f) { s->att += 1.f / att; if (s->att > 1.f) s->att = 1.f; }
    return g;
}

/* track k's loop through its scatter pattern at the playhead pos: the slice
 * the pattern puts there, faded where it jumps, through the gate.
 * sv: the slices time-stretched, at the voice speed vr (NULL: as tape) */
static void sc_read(Scatter *s, const float *tp, int k, const float *buf, int ls, int le, int xf,
                    double pos, double speed, double bar, int beats, Stretch *sv, double vr, float *l, float *r)
{
    int L = le - xf - ls;
    int n = sc_steps(tp, L, bar, beats);
    double SL = (double)L / n, rel = pos - ls;
    if (rel < 0) rel = 0;
    if (rel >= L) rel = L - 1e-6;
    int st = (int)(rel / SL); if (st >= n) st = n - 1;
    double f = rel - st * SL;
    int att = sc_attack_frames(tp);
    if (!s->active) {
        s->pass = 0; s->step = st; s->last = s->rp = pos - speed; s->vel = s->rv = speed; s->env = 1.f; s->att = 1.f;
        memset(s->fade, 0, sizeof s->fade);
    }
    else if (st != s->step) {
        if (speed >= 0 ? st < s->step : st > s->step) s->pass++;
        s->step = st;
    }
    int hit, slice, rev, rep, mute; double where;
    sc_decide_c(s, tp, k, s->pass * n + st, st, n, beats, &hit, &slice, &where, &rev, &rep, &mute);
    double piece = SL / rep, f2 = fmod(f, piece);
    double off = rev ? piece - f2 : f2;
    double src = where >= 0 ? ls + fmod(where * L + off, (double)L) : ls + slice * SL + off;
    if (src >= ls + L) src -= L;
    if (src < ls) src = ls;
    /* the gate: the first Gate of each piece sounds, in over Slice attack, out in 2 ms */
    double prog = (speed >= 0 ? f2 : piece - f2) / piece;
    float gate = clampf(tp[P_SC_GATE], 0.05f, 1.f);
    float target = !mute && (gate >= 0.999f || prog < gate) ? 1.f : 0.f;
    const float down = 1.f / (CD_SR * 0.002f), up = 1.f / att;
    if (s->env < target) { s->env += up; if (s->env > target) s->env = target; }
    else if (s->env > target) { s->env -= down; if (s->env < target) s->env = target; }
    /* a jump in where it reads (against the way it was reading), or a turn
     * (backwards from where it is: no jump, but a corner in the sound) */
    double vel = rev ? -speed : speed;
    if (fabs(src - (s->last + s->vel)) > JUMP_TOL || (vel < 0) != (s->vel < 0)) { sc_jump(s, att); if (sv) sv->on = 0; }
    if (sv) {
        double v = rev ? -vr : vr;
        st_read(sv, buf, ls, le, xf, src, vel, v, l, r);
        s->rp = sv->a - v; s->rv = v;
    } else { loop_at(buf, ls, le, xf, src, l, r); s->rp = src; s->rv = vel; }
    float g = sc_att_step(s, att);
    *l *= g; *r *= g;
    for (int i = 0; i < SC_VOICES; i++) {
        ScFade *v = &s->fade[i];
        if (v->left <= 0) continue;
        float w = v->g0 * smooth01((float)v->left / v->len), ol, orr;
        loop_at(buf, ls, le, xf, wrap(v->pos, ls, L), &ol, &orr);
        *l += ol * w; *r += orr * w;
        v->pos += v->vel; v->left--;
    }
    float ge = smooth01(s->env);   /* the gate on the same curve: no corner where it closes */
    *l *= ge; *r *= ge;
    s->last = src; s->vel = vel; s->active = 1;
}

/* --------------------------------------------------- master scatter */

_Static_assert(P_MSC_ATTACK - P_MSC_MODE == P_SC_ATTACK - P_SC_MODE, "master scatter params in a track's order");

void msc_params(const float *p, float *tp)
{
    eng_default_track(tp);
    for (int i = 0; i <= P_SC_ATTACK - P_SC_MODE; i++) tp[P_SC_MODE + i] = p[P_MSC_MODE + i];
}

static inline void ring_at(const float *ring, double pos, float *l, float *r)
{
    double fl = floor(pos);
    uint64_t i0 = (uint64_t)fl;
    float fr = (float)(pos - fl);
    uint32_t a = (uint32_t)(i0 & (MSC_RING - 1)) * 2, b = (uint32_t)((i0 + 1) & (MSC_RING - 1)) * 2;
    *l = ring[a] * (1 - fr) + ring[b] * fr;
    *r = ring[a + 1] * (1 - fr) + ring[b + 1] * fr;
}

/* n frames of the mix in buf, in place. ph[i]: the transport (bars) at
 * frame i, run[i]: it runs, cyc: frames a bar, F0: buf[0]'s frame count
 * (where it goes in the rings), first: the earliest frame there is.
 *
 * What it cuts up (x, the ring) is the mix blended with its own output a
 * bar before (Feedback), so each pass slices the slices of the last: the
 * mosaic builds up. Freeze takes no more of the mix: it goes on cutting up
 * what it has. */
static void msc_block(MScat *m, const float *p, int beats, float *buf, const double *ph, const uint8_t *run,
                      double cyc, uint64_t F0, uint64_t first, int n)
{
    float tp[P_TRACK_N]; msc_params(p, tp);
    int mode_on = tp[P_SC_MODE] >= 0.5f && cyc > 0 && cyc * 2 + 4096 < MSC_RING;
    int frozen = mode_on && p[P_MSC_FREEZE] >= 0.5f;
    float fb = mode_on ? (frozen ? 1.f : clampf(p[P_MSC_FB], 0.f, 0.97f)) : 0.f;
    Scatter *s = &m->s;
    int fading = 0;
    for (int v = 0; v < SC_VOICES; v++) fading |= s->fade[v].left > 0;
    if (!mode_on && s->active && !fading && s->att >= 1.f && s->env >= 1.f && s->last + 1 >= (double)F0 && s->last + 1 <= (double)F0 + 0.5) {
        /* off: only keep the mix */
        for (int i = 0; i < n; i++) {
            uint32_t w = (uint32_t)((F0 + i) & (MSC_RING - 1)) * 2;
            m->ring[w] = m->yring[w] = buf[2 * i]; m->ring[w + 1] = m->yring[w + 1] = buf[2 * i + 1];
        }
        s->last = s->rp = (double)(F0 + n - 1); s->vel = s->rv = 1; m->pos_ago = -1;
        return;
    }
    if (!s->active) { s->vel = s->rv = 1; s->att = 1.f; s->env = 1.f; memset(s->fade, 0, sizeof s->fade); }
    int att = sc_attack_frames(tp);
    double spbf = sc_bar_stepsf(tp, beats), SL = cyc / spbf;
    int nb = sc_bar_steps(tp, beats);
    float gate = clampf(tp[P_SC_GATE], 0.05f, 1.f);
    const float down = 1.f / (CD_SR * 0.002f), up = 1.f / att;
    for (int i = 0; i < n; i++) {
        uint64_t F = F0 + i;
        uint32_t w = (uint32_t)(F & (MSC_RING - 1)) * 2;
        /* what it cuts up: the mix, and its output a bar ago */
        float xl = buf[2 * i], xr = buf[2 * i + 1];
        if (fb > 0.f && run[i]) {
            double back = (double)F - cyc;
            float yl = 0, yr = 0;
            if (back >= (double)first) ring_at(m->yring, back, &yl, &yr);
            xl = xl * (1 - fb) + yl * fb; xr = xr * (1 - fb) + yr * fb;
        }
        m->ring[w] = xl; m->ring[w + 1] = xr;
        double src = (double)F, vel = 1;
        float target = 1.f;
        if (mode_on && run[i]) {
            /* a quarter frame on, so a frame on a bar line is in the new bar
             * and its first step alike (the phase is never exactly whole) */
            double phq = ph[i] + 0.25 / cyc;
            double stepf = phq * spbf, barf = phq - floor(phq);
            long g = (long)floor(stepf);
            double f = (stepf - g) * SL;
            int st = (int)floor(barf * spbf); if (st >= nb) st = nb - 1;
            int hit, slice, rev, rep, mute; double where;
            sc_decide_c(s, tp, MSC_TRACK, g, st, nb, beats, &hit, &slice, &where, &rev, &rep, &mute);
            double piece = SL / rep, f2 = fmod(f, piece), off = rev ? piece - f2 : f2;
            double Fs = (double)F - f, Fb = (double)F - barf * cyc;
            if (where >= 0) src = Fb - cyc + fmod(where * cyc + off, cyc);
            else if (slice == st && !rev) src = Fs + off;              /* as it is, or a repeat of its start */
            else src = Fs - cyc + (slice - st) * SL + off;            /* from the bar before */
            if (src > (double)F) src = (double)F;
            if (src < (double)first) src = (double)F;                 /* nothing that long ago yet */
            double prog = f2 / piece;
            target = !mute && (gate >= 0.999f || prog < gate) ? 1.f : 0.f;
            if (rev && src < (double)F) vel = -1;
            m->g = g;
        }
        if (s->env < target) { s->env += up; if (s->env > target) s->env = target; }
        else if (s->env > target) { s->env -= down; if (s->env < target) s->env = target; }
        double expect = s->active ? s->last + s->vel : src;
        if (fabs(src - expect) > JUMP_TOL || (s->active && (vel < 0) != (s->vel < 0))) sc_jump(s, att);
        float l, r;
        ring_at(m->ring, src, &l, &r);
        float ga = sc_att_step(s, att);
        l *= ga; r *= ga;
        for (int v = 0; v < SC_VOICES; v++) {
            ScFade *fv = &s->fade[v];
            if (fv->left <= 0) continue;
            /* never ahead of what has come in, nor further back than the ring holds */
            double q = fv->pos > (double)F ? (double)F : fv->pos < (double)first ? (double)first : fv->pos;
            float wv = fv->g0 * smooth01((float)fv->left / fv->len), ol, orr;
            ring_at(m->ring, q, &ol, &orr);
            l += ol * wv; r += orr * wv;
            fv->pos += fv->vel; fv->left--;
        }
        float ge = smooth01(s->env);
        l *= ge; r *= ge;
        m->yring[w] = l; m->yring[w + 1] = r;
        buf[2 * i] = l; buf[2 * i + 1] = r;
        s->last = s->rp = src; s->vel = s->rv = vel; s->active = 1;
    }
    m->pos_ago = mode_on ? (int)((double)(F0 + n - 1) - s->last) : -1;
}

int eng_msc_capture(Engine *e, float *st, int max_frames)
{
    Transport *tr = &e->tr;
    double cyc = tr->cyc;
    if (cyc <= 0 || !tr->running || !e->msc.yring) return 0;
    float tp[P_TRACK_N]; msc_params(e->p, tp);
    int bars = 1 << clampi((int)tp[P_SC_BARS], 0, 3);
    double room = (double)MSC_RING / 2 < max_frames ? (double)MSC_RING / 2 : (double)max_frames;
    while (bars > 1 && bars * cyc > room) bars >>= 1;
    if (bars * cyc > room) return 0;
    /* up to the last bar line: the next frame out is out_total, at the phase */
    double Fb = (double)e->out_total - (tr->phase - floor(tr->phase)) * cyc;
    int nf = (int)lround(bars * cyc);
    double start = Fb - nf;
    if (start < 0) return 0;
    for (int i = 0; i < nf; i++) ring_at(e->msc.yring, start + i, &st[2 * i], &st[2 * i + 1]);
    return nf;
}

/* Count the capture frames that arrive against the output frames played.
 * The count since the anchor is exact but for the capture block it was cut
 * in, so a change is taken only when it is bigger than that error: a device
 * that agrees with the output (or drifts by a hair) stays at 1.0, one that is off by a whole rate
 * (44.1 vs 48 kHz) is corrected about a second after it starts. A stall that
 * throws the count off (two 1 s windows in a row that disagree with the
 * total) starts the count again from the last window. */
static void measure_input_clock(Engine *e, uint32_t w)
{
    uint64_t now = e->out_total;
    if (e->rm_state == 0) {
        if (now - e->rm_o0 >= CD_SR / 2) {
            e->rm_state = 1; e->rm_bad = 0;
            e->rm_w0 = e->rm_wl = w; e->rm_o0 = e->rm_ol = now;
        }
        return;
    }
    if (now - e->rm_ol < CD_SR) return;
    double win = (double)(uint32_t)(w - e->rm_wl) / (double)(now - e->rm_ol);
    double el = (double)(now - e->rm_o0);
    double cum = (double)(uint32_t)(w - e->rm_w0) / el;
    if (fabs(win - cum) > 0.03 * cum) {
        if (++e->rm_bad >= 2) { e->rm_w0 = e->rm_wl; e->rm_o0 = e->rm_ol; e->rm_bad = 0; }
    } else {
        e->rm_bad = 0;
        /* small drift (< 0.25%) is the FIFO follower's job */
        double tol = 2.0 * (e->in_block + 1024) / el;
        if (tol < 0.0025) tol = 0.0025;
        if (cum > 0.25 && cum < 4.0 && fabs(cum - e->in_ratio) > tol * cum) e->in_ratio = cum;
        /* ~10 minutes: start a fresh count before the frame counter wraps */
        if (el > 600.0 * CD_SR) { e->rm_w0 = e->rm_wl; e->rm_o0 = e->rm_ol; }
    }
    e->rm_wl = w; e->rm_ol = now;
}

/* lock the transport onto target (bars) as heard: a jump when far off,
 * else a hair faster or slower (at most 0.5%) */
static void transport_lock(Engine *e, double target)
{
    Transport *tr = &e->tr;
    if (!tr->locked || fabs(target - tr->phase) * tr->cyc > 0.03 * CD_SR) {
        tr->phase = target; tr->err_avg = 0; tr->locked = 1;
        bar_moved(e);
        double f = target - floor(target);
        if (f * tr->cyc < 0.25 * CD_SR) tr->bar_edge = 1;   /* (re)started on or just after the bar */
    } else {
        double err = (target - tr->phase) * tr->cyc;
        tr->err_avg += (err - tr->err_avg) * 0.1;
    }
    tr->rate = (1.0 + clampd(tr->err_avg * 2e-5, -0.005, 0.005)) / tr->cyc;
    tr->running = 1;
}

double eng_clkdiv(float v)
{
    static const double r[CLKDIV_N] = { 0.25, 1.0 / 3, 0.5, 2.0 / 3, 1, 1.5, 2, 3, 4 };
    int i = (int)(v + 0.5f);
    return r[i < 0 ? 0 : i >= CLKDIV_N ? CLKDIV_N - 1 : i];
}

#define LINK_TRANSIT 0.0003 /* a bulk transfer through a hub and the follower's thread waking (s) */

/* follow the MIDI clock, a leading Brick or the first loop: the transport's phase and rate */
static void transport_follow(Engine *e, const float *p, double now)
{
    Transport *tr = &e->tr;
    const int N = CD_PPQ * 4;
    int mode = (int)(p[P_CLOCK] + 0.5f);
    int ignore = p[P_CLOCK_START] > 0.5f;   /* the clock's Start / Stop / Continue pass by */
    uint32_t w = __atomic_load_n(&e->ev_w, __ATOMIC_ACQUIRE), r = e->ev_r;
    while (r != w) {
        ClockEv ev = e->evq[r & (CD_EVQ - 1)]; r++;
        switch (ev.msg) {
        case 0xFA: if (ignore) break; tr->ticks = -1; tr->tick_t = ev.t; tr->ext_run = 1; tr->seen_transport = 1; tr->locked = 0; break;
        case 0xFB: if (ignore) break; tr->ext_run = 1; tr->seen_transport = 1; tr->locked = 0; break;
        case 0xFC: if (ignore) break; tr->ext_run = 0; tr->seen_transport = 1; break;
        case 0xF0: case 0xF1: /* a leading Brick's position */
            if (mode == CLOCK_INTERNAL) break;
            /* fall through */
        case 0xF2: case 0xF3: /* ... over Wi-Fi */
            tr->lk_t = ev.t; tr->lk_pos = ev.pos; tr->lk_bpm = ev.bpm; tr->lk_play = !(ev.msg & 1); tr->lk_wifi = ev.msg >= 0xF2;
            break;
        case 0xF8: {
            double last = tr->hist[(tr->hist_w + N - 1) % N];
            if (tr->hist_n && ev.t - last > 1.0) tr->hist_n = 0;   /* a gap: measure afresh */
            tr->hist[tr->hist_w] = ev.t; tr->hist_w = (tr->hist_w + 1) % N;
            if (tr->hist_n < N) tr->hist_n++;
            if (!tr->seen_transport) tr->ext_run = 1;   /* clock without Start: it's already playing */
            if (tr->ext_run) { tr->ticks++; tr->tick_t = ev.t; }
            break;
        }
        }
    }
    __atomic_store_n(&e->ev_r, r, __ATOMIC_RELEASE);

    double iv = 0, fit_newest = tr->tick_t;
    if (tr->hist_n >= 3) {
        /* a straight line through the ticks (up to four beats): its slope is the
         * tick interval and its end where the newest tick really was, so USB's
         * jitter on each tick averages out rather than nudging the transport */
        double newest = tr->hist[(tr->hist_w + N - 1) % N];
        double base = tr->hist[(tr->hist_w + N - tr->hist_n) % N];
        double n = tr->hist_n, sx = 0, sy = 0, sxx = 0, sxy = 0;
        for (int i = 0; i < tr->hist_n; i++) {
            double y = tr->hist[(tr->hist_w + N - tr->hist_n + i) % N] - base;
            sx += i, sy += y, sxx += (double)i * i, sxy += i * y;
        }
        iv = (n * sxy - sx * sy) / (n * sxx - sx * sx);
        fit_newest = base + (sy - iv * sx) / n + iv * (n - 1);
        if (now - newest > 0.5 || iv <= 1e-4) iv = 0;   /* the clock stopped coming */
    }
    double div = eng_clkdiv(p[P_IN_DIV]);   /* IN DIV: 1/2 runs the loops at half the clock's tempo */
    tr->bpm = iv > 0 ? 60.0 / (iv * CD_PPQ) * div : 0;
    int linked = tr->lk_t > 0 && now - tr->lk_t < 0.5 && tr->lk_bpm >= 20;
    if (linked)
        tr->bpm = tr->lk_bpm;
    tr->wifi = linked && tr->lk_wifi;
    tr->following = tr->wifi || mode == CLOCK_MIDI || (mode == CLOCK_AUTO && (linked || iv > 0));
    tr->linked = tr->following && linked;

    if (!tr->following) {
        double set = eng_tempo_bar(p);
        if (set > 0) {
            if (tr->cyc <= 0) { tr->phase = 0; tr->bar_edge = 0; recount(e); }
            tr->cyc = set;
        }
        tr->running = tr->cyc > 0;
        tr->rate = tr->cyc > 0 ? 1.0 / tr->cyc : 0;
        tr->locked = 0;
        return;
    }
    int beats = (int)p[P_BEATS]; if (beats < 1) beats = 1;
    /* when this block is heard */
    double T = now + e->lat_frames / (double)CD_SR + p[P_CLOCK_OFS] * 0.001;
    if (linked) {
        /* a leading Brick says where its sound is, at its exact tempo: the
         * transport goes where that sound will be when this block is heard */
        if (!tr->lk_play && !ignore) { tr->running = 0; tr->rate = 0; tr->locked = 0; return; }
        tr->cyc = 60.0 / tr->lk_bpm * beats * CD_SR;
        double lead = tr->lk_pos + (T - tr->lk_t + LINK_TRANSIT) * tr->lk_bpm / 15.0;
        double target = lead / (4.0 * beats);
        if (ignore && tr->locked) { /* started by hand: the bar lines up, the count stays ours */
            double d = target - tr->phase;
            target = tr->phase + (d - floor(d + 0.5));
        }
        transport_lock(e, target);
        return;
    }
    double tpb = (double)CD_PPQ * beats;
    if (iv <= 0 || !tr->ext_run || tr->ticks < 0) { tr->running = 0; tr->rate = 0; tr->locked = 0; return; }
    tr->cyc = iv * CD_SR * tpb / div;
    /* where the clock is when this block is heard */
    /* the newest tick as the line has it (the raw one until the line spans a few) */
    double tick_t = tr->hist_n >= 8 && tr->ext_run && fabs(fit_newest - tr->tick_t) < iv ? fit_newest : tr->tick_t;
    double dt = clampd((T - tick_t) / iv, -2.0, 2.0);
    transport_lock(e, (tr->ticks + dt) * div / tpb);
}

static void transport_update(Engine *e, const float *p)
{
    Transport *tr = &e->tr;
    double now = e->now ? e->now() : eng_clock();
    transport_follow(e, p, now);
    if (tr->cyc > 0 && fabs(tr->cyc - e->cap_cyc) > 0.003 * tr->cyc) bar_moved(e);
    /* for the clock out: where this block will be heard */
    int beats = (int)p[P_BEATS]; if (beats < 1) beats = 1;
    __atomic_store_n(&tr->snap_seq, tr->snap_seq + 1, __ATOMIC_RELEASE);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    tr->snap_t = now + e->lat_frames / (double)CD_SR;
    tr->snap_phase = tr->phase;
    tr->snap_rate = tr->rate * CD_SR;
    tr->snap_beats = beats;
    tr->snap_run = tr->running && tr->cyc > 0;
    tr->snap_follow = tr->following;
    __atomic_store_n(&tr->snap_seq, tr->snap_seq + 1, __ATOMIC_RELEASE);
}

/* ------------------------------------------------------------ scenes */

int eng_scene_param(int id)
{
    return (id >= P_VOLUME && id <= P_VERB_SEND) || (id >= P_SC_MODE && id <= P_SC_ATTACK) || (id >= P_EQ_LOW && id <= P_MV2_DEPTH)
        || (id >= P_FILT_MODE && id <= P_FMV_DEPTH) || (id >= P_MSC_MODE && id <= P_MSC_FREEZE);
}

void eng_scene_clear(Engine *e, int i)
{
    e->scene[i].used = 0;
    if (e->scene_req == i) e->scene_req = -1;
    if (e->scene_cur == i) e->scene_cur = -1;
}

void eng_scene_store(Engine *e, int i)
{
    Scene *s = &e->scene[i];
    for (int k = 0; k < CD_TRACKS; k++) memcpy(s->t[k], e->trk[k].p, sizeof s->t[k]);
    memcpy(s->g, e->p, sizeof s->g);
    s->used = 1; e->scene_cur = i;
}

int eng_scene_recall(Engine *e, int i)
{
    if (i < 0 || i >= CD_SCENES || !e->scene[i].used) return 0;
    e->scene_req = i;
    return 1;
}

/* the settings that slide from one scene to the next; the others are switches (the reverb's size and
 * pre-delay too: they can't move without a crackle) */
static int slides(int id)
{
    switch (id) {
    case P_VOLUME: case P_PAN: case P_FX_SEND: case P_VERB_SEND: case P_SC_AMOUNT: case P_SC_GATE: case P_SC_EVOLVE: case P_SC_ATTACK:
    case P_EQ_LOW: case P_EQ_MID: case P_EQ_HIGH: case P_TFILT: case P_TRES: case P_MV1_DEPTH: case P_MV2_DEPTH:
    case P_CUTOFF: case P_RESO: case P_DRIVE: case P_BITS: case P_DOWNS: case P_DLY_TIME: case P_DLY_FB: case P_DLY_MIX: case P_DLY_TONE:
    case P_DLY_LOWCUT: case P_DLY_WOW: case P_DLY_WOW_RATE: case P_DLY_DRIVE: case P_GLUE: case P_GLUE_ATT: case P_GLUE_REL:
    case P_VERB_TIME: case P_VERB_LEVEL: case P_VERB_DAMP: case P_VERB_DIFF: case P_VERB_WIDTH: case P_VERB_LOWCUT: case P_VERB_HICUT:
    case P_FMV_DEPTH: case P_MSC_AMOUNT: case P_MSC_GATE: case P_MSC_EVOLVE: case P_MSC_ATTACK: case P_MSC_FB: return 1;
    }
    return 0;
}

static float slid(int id, float a, float b, float x)
{
    if (x >= 1.f) return b;
    if (!slides(id)) return x < 0.5f ? a : b;
    float v = a + (b - a) * x;
    return id == P_BITS || id == P_DOWNS ? floorf(v + 0.5f) : v;
}

double eng_glide_bars(const float *p) { int i = clampi((int)p[P_SCENE_GLIDE], 0, 6); return i ? ldexp(0.5, i - 1) : 0; }

/* the next n frames of a scene coming in. v: where the setting is, last: where this left it */
static void glide_set(volatile float *v, float *last, uint8_t *skip, float to)
{
    if (*skip || *v != *last) { *skip = 1; return; }   /* changed by hand: it stays there */
    *v = *last = to;
}

static void glide_step(Engine *e, float *p, int n)
{
    Glide *g = &e->glide;
    const Transport *tr = &e->tr;
    double at = g->at + n * (tr->running && tr->rate > 0 ? tr->rate : 1.0 / (tr->cyc > 0 ? tr->cyc : 2.0 * CD_SR)) / g->bars;
    float x = at >= 1.0 - 1e-6 ? 1.f : (float)at;
    for (int id = 0; id < P_COUNT; id++) {
        if (!eng_scene_param(id)) continue;
        if (id >= P_TRACK_N) { glide_set(&e->p[id], &g->last.g[id], &g->gskip[id], slid(id, g->from.g[id], g->to.g[id], x)); p[id] = e->p[id]; continue; }
        for (int k = 0; k < CD_TRACKS; k++) {
            const float *a = g->from.t[k], *b = g->to.t[k];
            float v = slid(id, a[id], b[id], x);
            if ((a[P_MUTE] > 0.5f) != (b[P_MUTE] > 0.5f) && x < 1.f && !g->tskip[k][P_MUTE]) {
                /* a mute that changes is a fade: from nothing, or down to it */
                if (id == P_MUTE) v = 0.f;
                if (id == P_VOLUME) v = a[P_MUTE] > 0.5f ? b[id] * x : a[id] * (1.f - x);
            }
            glide_set(&e->trk[k].p[id], &g->last.t[k][id], &g->tskip[k][id], v);
        }
    }
    g->at = x;
    if (x >= 1.f) g->on = 0;
}

static void scene_apply(Engine *e, float *p)
{
    const Scene *s = &e->scene[e->scene_req];
    Glide *g = &e->glide;
    double bars = eng_glide_bars(p);
    g->on = 0;
    if (bars > 0) {
        for (int k = 0; k < CD_TRACKS; k++) memcpy(g->from.t[k], e->trk[k].p, sizeof g->from.t[k]);
        memcpy(g->from.g, e->p, sizeof g->from.g);
        g->last = g->from; g->to = *s;
        memset(g->tskip, 0, sizeof g->tskip); memset(g->gskip, 0, sizeof g->gskip);
        g->bars = bars; g->at = 0.f; g->on = 1;
        e->scene_cur = e->scene_req; e->scene_req = -1;
        return;
    }
    for (int id = 0; id < P_COUNT; id++) {
        if (!eng_scene_param(id)) continue;
        if (id < P_TRACK_N) for (int k = 0; k < CD_TRACKS; k++) e->trk[k].p[id] = s->t[k][id];
        else p[id] = e->p[id] = s->g[id];
    }
    e->scene_cur = e->scene_req; e->scene_req = -1;
}

/* the moves over the next n frames: where each is, and a track's window when its loop has come round */
static void moves_step(Engine *e, const float *p, int done, int n)
{
    const Transport *tr = &e->tr;
    double t = (double)(e->out_total + (uint64_t)done);
    double bars = tr->running && tr->cyc > 0 ? tr->phase : t / (tr->cyc > 0 ? tr->cyc : 2.0 * CD_SR), secs = t / CD_SR;
    for (int k = 0; k < CD_TRACKS; k++) {
        Track *q = &e->trk[k];
        for (int j = 0; j < 2; j++)
            mv_step(&q->mv[j], q->p + P_MV1_TO + j * (P_MV2_TO - P_MV1_TO), (unsigned)(2 * k + j + 1), bars, secs, e->in_lev[k], n);
        if (!mv_has(q->p, MV_WINDOW)) q->win = 0.f;
        else if (q->turn || q->play_g <= 0.f) q->win = mv_window(q->p, q->mv);
        q->turn = 0;
        q->sc.hold = mv_has(q->p, MV_AMOUNT);
    }
    mv_step(&e->fmv, p + P_FMV_TO, 2 * CD_TRACKS + 1, bars, secs, e->in_lev[CD_TRACKS], n);
    e->msc.s.hold = (int)p[P_FMV_TO] == FMV_SCATTER;
}

/* the settings the effects play with: p, or a copy in m, moved */
static const float *fx_moved(const float *p, float *m, const MoveState *mv, double cyc)
{
    if (p[P_FMV_TO] < 0.5f || p[P_FMV_DEPTH] == 0.f) return p;
    memcpy(m, p, sizeof(float) * P_COUNT);
    mv_fx(m, mv, dly_target(p, cyc) * 1000.f / CD_SR);
    return m;
}

/* Buttons wait: what was pressed goes in on the frame its beat or bar starts, or at once when there is no longer
 * anything to wait for. The block that would run past that frame ends there: how long it may be */
static const int LT_PARAM[LT_N] = { -1, P_MUTE, P_REVERSE, P_FX_SEND, P_VERB_SEND, P_SC_MODE };
double eng_wait_bars(const float *p)
{
    int w = (int)(p[P_WAIT] + 0.5f), beats = (int)p[P_BEATS];
    return w <= 0 ? 0 : w == 1 ? 1.0 / (beats < 1 ? 1 : beats) : (double)(1 << (w > 4 ? 2 : w - 2));
}

static int later_step(Engine *e, float *p, int n)
{
    const Transport *tr = &e->tr;
    double u = eng_wait_bars(p), at = tr->phase, was = e->lt_was;
    int any = e->later.on != 0, go = u <= 0 || !tr->running || tr->rate <= 0;
    for (int k = 0; k < CD_TRACKS; k++) any |= e->trk[k].later.on != 0;
    /* a line gone by since the last block, or the bars started again */
    if (!go && u == e->lt_u) go = floor(at / u + 1e-9) > floor(was / u + 1e-9) || at < was - 0.25;
    e->lt_was = at; e->lt_u = u;
    if (!any) return n;
    if (!go) {
        double left = ceil(((floor(at / u + 1e-9) + 1) * u - at) / tr->rate - 1e-6);
        return left < n ? (left < 1 ? 1 : (int)left) : n;
    }
    for (int k = 0; k <= CD_TRACKS; k++) {
        Track *t = k < CD_TRACKS ? &e->trk[k] : NULL;
        Later *l = t ? &t->later : &e->later;
        uint32_t on = __atomic_exchange_n(&l->on, 0, __ATOMIC_ACQ_REL);
        if (!t) { if (on) p[P_MSC_MODE] = e->p[P_MSC_MODE] = l->v[LT_SCATTER]; continue; }
        for (int i = LT_MUTE; i < LT_N; i++) if (on >> i & 1) t->p[LT_PARAM[i]] = l->v[i];
        if ((on >> LT_PLAY & 1) && (l->v[LT_PLAY] > 0.5f) != (t->playing != 0)) play_flip(t);
    }
    return n;
}

void eng_render(Engine *e, float *out, int frames) { eng_render_mc(e, out, NULL, frames); }

/* what one eng_render_mc works with: the settings as they are now, where it reads the input, and a block's sound */
typedef struct {
    float p[P_COUNT];
    int beats, trk_in;         /* the bar's beats; each track from its own lane (multichannel Per track) */
    float fade;                /* a start, stop or splice, a step a frame */
    /* the input: its gain, channels and threshold; the FIFO's read and write places and how fast it is read */
    float gain, thr;
    int in_ch, print, out_mono;
    uint32_t w, r;
    double ratio, cm0;         /* cm0: how much later than played a sound comes back in */
    float in_fs_t, in_vs_t;    /* the live input's sends to the FX and reverb */
    float inmax, outmax;
    /* a block: the loops' mix, their sends, the reverb's; the input (dry, as recorded, its effects, its level) */
    float mix[BLK * 2], snd[BLK * 2], vb[BLK * 2], inb[BLK * 2];
    float recb[BLK * 2], ifx[BLK * 2], ivb[BLK * 2], inlev[BLK], ifs[BLK];
    double phb[BLK]; uint8_t runb[BLK];   /* the transport at each frame, for the master scatter */
    /* Per track: each track's own input (with the input gain) and its level; and each track as it
     * goes into the mix, for its own output */
    float tin[BLK * 2 * CD_TRACKS], tlev[BLK * CD_TRACKS], tob[BLK * 2 * CD_TRACKS];
    TC tc[CD_TRACKS];
} Render;

/* a frame's sums over the tracks: dry, to the FX, to the reverb */
typedef struct { float ml, mr, sl, sr, vl, vr; } Sums;

/* Input FIFO. The capture and output devices run on their own clocks, so
 * the FIFO is kept at a target fill by reading it a hair faster or slower
 * (at most 0.3%, a few cents, never heard), instead of dropping or
 * inserting audio, which clicks. It starts (and restarts after an
 * underrun, with a bigger safety margin) once it holds the target. */
static void input_begin(Engine *e, Render *rn, int frames)
{
    rn->w = __atomic_load_n(&e->ring_w, __ATOMIC_ACQUIRE);
    rn->r = e->ring_r;
    if (e->in_restart) { e->in_restart = 0; e->rm_state = 0; e->rm_o0 = e->out_total; e->priming = 1; }
    measure_input_clock(e, rn->w);
    int target = e->in_block + frames + e->margin;
    rn->cm0 = (double)e->lat_frames + (double)target / e->in_ratio + rn->p[P_DUB_ALIGN] * 0.001 * CD_SR;
    e->cap_comp = rn->cm0 < 0 ? 0 : (int)rn->cm0;   /* what's captured lands as an overdub does */
    uint32_t fill = rn->w - rn->r;
    if (e->priming) {
        /* start at the target exactly: what's older is dropped (it was never played) */
        if (fill >= (uint32_t)target) { rn->r = rn->w - (uint32_t)target; fill = (uint32_t)target; e->priming = 0; e->ring_frac = 0; e->fill_avg = (float)target; }
    } else if (fill > (uint32_t)(4 * target + 4096)) {
        /* a long stall (device reopened, the app was paused): catch up once */
        rn->r = rn->w - (uint32_t)target; e->ring_frac = 0; e->fill_avg = (float)target; e->overruns++;
    }
    e->fill_avg += ((float)fill - e->fill_avg) * 0.02f;
    rn->ratio = e->in_ratio * (1.0 + clampf((e->fill_avg - target) * 0.00002f, -0.003f, 0.003f));
    /* the live input's sends: in Dry mode into the loops' FX and reverb
     * (heard only), when printed through the input's own (recorded too) */
    rn->print = rn->p[P_IN_PRINT] > 0.5f;
    rn->in_fs_t = clampf(rn->p[P_IN_FX_SEND], 0.f, 1.f), rn->in_vs_t = clampf(rn->p[P_IN_VERB_SEND], 0.f, 1.f);
    if (rn->print != e->in_print) {
        /* nothing left over from the last time the input's own chain ran */
        if (rn->print) { fx_reset(&e->fx_in, rn->p); verb_reset(&e->verb_in); }
        e->in_print = rn->print;
    }
}

/* a block of the input from the FIFO: its gain and channels, its level, and what goes to its effects */
static void input_read(Engine *e, Render *rn, int n)
{
    for (int i = 0; i < n; i++) {
        float il = 0, ir = 0;
        float *ti = &rn->tin[i * 2 * CD_TRACKS];
        if (rn->trk_in) for (int k = 0; k < 2 * CD_TRACKS; k++) ti[k] = 0.f;
        if (!e->priming) {
            if (rn->w - rn->r < 2) {
                /* ran dry: the devices' timing is rougher than the margin allows */
                e->priming = 1; e->underruns++;
                if (e->margin < 4096) e->margin += 256;
            }
            else {
                uint32_t k0 = (rn->r & (CD_RING - 1)) * CD_LANES, k1 = ((rn->r + 1) & (CD_RING - 1)) * CD_LANES;
                float fr = (float)e->ring_frac;
                il = (e->ring[k0] * (1 - fr) + e->ring[k1] * fr) * rn->gain;
                ir = (e->ring[k0 + 1] * (1 - fr) + e->ring[k1 + 1] * fr) * rn->gain;
                if (rn->trk_in)
                    for (int k = 0; k < 2 * CD_TRACKS; k++)
                        ti[k] = (e->ring[k0 + 2 + k] * (1 - fr) + e->ring[k1 + 2 + k] * fr) * rn->gain;
                e->ring_frac += rn->ratio;
                while (e->ring_frac >= 1.0) { e->ring_frac -= 1.0; rn->r++; }
            }
        }
        if (rn->in_ch == IN_CH_MONO) il = ir = (il + ir) * 0.5f;
        else if (rn->in_ch == IN_CH_LEFT) ir = il;
        else if (rn->in_ch == IN_CH_RIGHT) il = ir;
        float m = fabsf(il) > fabsf(ir) ? fabsf(il) : fabsf(ir);
        if (m > rn->inmax) rn->inmax = m;
        rn->inlev[i] = m;
        if (rn->trk_in)
            for (int k = 0; k < CD_TRACKS; k++) {
                float a = fabsf(ti[2 * k]), b = fabsf(ti[2 * k + 1]);
                rn->tlev[i * CD_TRACKS + k] = a > b ? a : b;
            }
        rn->inb[2 * i] = il; rn->inb[2 * i + 1] = ir;
        e->in_gs += (rn->in_fs_t - e->in_gs) * 0.004f;
        e->in_gv += (rn->in_vs_t - e->in_gv) * 0.004f;
        rn->ifs[i] = e->in_gs;
        rn->ifx[2 * i] = il * e->in_gs; rn->ifx[2 * i + 1] = ir * e->in_gs;
        rn->ivb[2 * i] = il * e->in_gv; rn->ivb[2 * i + 1] = ir * e->in_gv;
    }
    for (int k = 0; k <= CD_TRACKS; k++) e->in_lev[k] = 0.f;
    for (int i = 0; i < n; i++)
        for (int k = 0; k <= CD_TRACKS; k++) {
            float a = rn->trk_in && k < CD_TRACKS ? rn->tlev[i * CD_TRACKS + k] : rn->inlev[i];
            if (a > e->in_lev[k]) e->in_lev[k] = a;
        }
}

/* the input's effects, then what's recorded (recb), kept for Capture; at: the block's first frame, fp the effects' settings */
static void input_print(Engine *e, Render *rn, const float *fp, uint64_t at, int n)
{
    if (rn->print) {
        /* always run while printing, so the delay's and reverb's tails ring
         * out when a send is turned down */
        fx_block(&e->fx_in, fp, e->tr.cyc, rn->ifx, n);
        verb_process(&e->verb_in, fp, rn->ivb, n);
        /* the FX send splits the input as it does a track's */
        for (int i = 0; i < 2 * n; i++) rn->recb[i] = rn->inb[i] * (1 - rn->ifs[i / 2]) + rn->ifx[i] + rn->ivb[i];
    } else memcpy(rn->recb, rn->inb, sizeof(float) * 2 * (size_t)n);
    /* kept for Capture: what a take would have recorded */
    for (int i = 0; i < n; i++) {
        uint64_t F = at + (uint64_t)i;
        float *c = &e->cap_ring[(F & (CD_CAP_RING - 1)) * 2];
        c[0] = rn->recb[2 * i]; c[1] = rn->recb[2 * i + 1];
        if (rn->trk_in) memcpy(&e->cap_trk[(F & (CD_CAP_RING_T - 1)) * 2 * CD_TRACKS], &rn->tin[i * 2 * CD_TRACKS], sizeof(float) * 2 * CD_TRACKS);
    }
}

/* a frame of recording: armed, it waits for the bar or for sound over thr; il, ir what comes in, m its level */
static inline void rec_tick(Engine *e, Track *t, TC *c, float il, float ir, float m, float thr)
{
    Transport *tr = &e->tr;
    if (t->rec_state == ST_ARMED) {
        if (t->arm_sync) {
            if (tr->running && tr->bar_edge && (tr->following || tr->phase >= t->arm_cyc - 1e-6)) {
                start_rec(e, t, floor(tr->phase + 1e-9), 1, 0);
                /* the clock started a little before we could follow it:
                 * keep the take on the bar, with silence for what was missed */
                int late = (int)((tr->phase - t->phase0) * tr->cyc);
                if (late > 0 && late < t->cap / 2) {
                    memset(t->buf, 0, sizeof(float) * 2 * (size_t)late);
                    t->rec_pos = t->len = late;
                }
                prep(e, t, c);
            }
        } else if (m >= thr) {
            int first = t->p[P_SYNC] < 0.5f && !bar_used(e, t);
            start_rec(e, t, tr->phase, 0, first); prep(e, t, c);
        }
    }
    if (t->rec_state == ST_REC) {
        if (t->rec_sync && !tr->running) { finish_rec(e, t); prep(e, t, c); }
        else {
            if (t->rec_sync && t->stop_cyc > 0 && !t->stop_len && tr->phase - t->phase0 >= t->stop_cyc)
                t->stop_len = t->rec_pos > 0 ? t->rec_pos : 1;
            if (!e->busy) {
                t->buf[2 * t->rec_pos] = il; t->buf[2 * t->rec_pos + 1] = ir;
                t->rec_pos++; t->len = t->rec_pos;
            }
            if ((t->stop_len && t->rec_pos >= t->stop_len + CD_XFADE) || t->rec_pos >= t->cap) {
                finish_rec(e, t); prep(e, t, c);
            }
        }
    }
}

/* where the track plays this frame, spd on from the last: on the lock's place, or round its loop. A jump fades */
static inline void play_move(Engine *e, Track *t, const TC *c, double spd)
{
    int ls = c->ls, le = c->le, xf = c->xf, L = c->L;
    if (c->lock) {
        double tg = lock_target(e, t, c);
        if (t->wob != 0.0) tg = wrap(tg + t->wob, ls, L);
        double nx = t->pos + spd, d = tg - wrap(nx, ls, L);
        if (d > L / 2.0) d -= L; else if (d < -L / 2.0) d += L;
        if (fabs(d) > JUMP_TOL || win_cut(&t->win_now, ls, le, xf, nx)) { if (!t->snap) start_jump(t, nx); }
        else if (fabs(tg - t->pos) > L / 2.0) t->turn = 1;
        t->pos = tg;
    } else {
        int out = t->pos < ls || t->pos >= c->end;
        if (!t->snap && (out || win_cut(&t->win_now, ls, le, xf, t->pos))) start_jump(t, t->pos);
        if (out) t->pos = wrap(t->pos, ls, L);
    }
    t->snap = 0;
    t->win_now = (LoopWin){ ls, le, xf };
}

/* a frame of overdub, or of decay alone, written where the player heard the loop (cm0: how late that comes in) */
static inline void dub_tick(Engine *e, Track *t, const TC *c, float il, float ir, double cm0)
{
    int ls = c->ls, end = c->end;
    int writing = (t->overdub || c->decay_always) && !e->busy;
    if (writing && !t->writing) {
        /* overdub lands where the player heard the loop: behind
         * the playhead by the output + input latency (the
         * devices' and the FIFO's), plus the user's trim (Dub
         * align). Fixed for the whole pass: following the FIFO's
         * fill as it wobbles would move the write head against
         * the playhead and bend the pitch of what is written. */
        t->od_comp = cm0 < 0 ? 0 : cm0;
        t->last_od = -1;
        wear_begin(&t->wear);
    }
    t->writing = writing;
    if (writing && t->overdub) t->dubbed = 1;
    if (writing) {
        t->wrote++;
        float wl = t->overdub ? il : 0.f, wr = t->overdub ? ir : 0.f;
        double pp = wrap(t->pos - t->od_comp * c->speed, ls, c->L);
        int idx = (int)pp; if (idx >= end) idx = end - 1;
        int rev = c->speed < 0;
        if (t->last_od < ls || t->last_od >= end) {
            write_head(t, c, idx, wl, wr);
        } else {
            /* write every index the write head crossed since the
             * last frame (fills gaps when rate > 1, skips
             * repeats when rate < 1) */
            int cur = t->last_od, guard = 0;
            while (cur != idx && guard++ < 64) {
                cur += rev ? -1 : 1;
                if (cur >= end) cur = ls;
                if (cur < ls) cur = end - 1;
                write_head(t, c, cur, wl, wr);
            }
        }
        t->last_od = idx;
    }
}

/* the track's sound under its playhead: scattered, stretched, or as it is */
static inline void play_read(Track *t, const TC *c, int k, double spd, int beats, float *dl, float *dr)
{
    int ls = c->ls, le = c->le, xf = c->xf;
    if (c->scat) {
        /* scatter reads the slices the pattern puts under the playhead */
        sc_read(&t->sc, c->tp, k, t->buf, ls, le, xf, t->pos, spd, c->scbar, beats,
                c->str ? &t->st : NULL, c->vr, dl, dr);
        if (!c->str) t->st.on = 0;
        t->xleft = 0;
    } else if (c->str) {
        /* its pitch its own, its time the loop's (after a jump the voice splices over to it) */
        t->sc.active = 0; t->xleft = 0;
        st_read(&t->st, t->buf, ls, le, xf, t->pos, c->speed, c->vr, dl, dr);
    } else {
        /* back from scatter: fade from where it was reading */
        if (t->sc.active) { t->sc.active = 0; start_jump(t, t->sc.rp + t->sc.rv); t->st.on = 0; }
        if (t->st.on) { t->st.on = 0; start_jump(t, t->st.a); }
        loop_at(t->buf, ls, le, xf, t->pos, dl, dr);
        if (t->xleft > 0) {
            /* a jump: the old playhead fades out under the new one */
            float ol, orr, wo = (float)t->xleft / CD_FADE;
            loop_at(t->buf, t->xwin.ls, t->xwin.le, t->xwin.xf, wrap(t->xpos, t->xwin.ls, t->xwin.le - t->xwin.xf - t->xwin.ls), &ol, &orr);
            *dl = *dl * (1 - wo) + ol * wo; *dr = *dr * (1 - wo) + orr * wo;
            t->xpos += spd; t->xleft--;
        }
    }
}

/* frame i of track k: recorded, played, dubbed over, and into the frame's sums (own: kept for its own output too) */
static inline void track_tick(Engine *e, Render *rn, int k, int i, int own, Sums *sum)
{
    Track *t = &e->trk[k];
    TC *c = &rn->tc[k];
    /* what this track records: the shared input, or (Per track) its own, dry */
    float il = rn->recb[2 * i], ir = rn->recb[2 * i + 1], m = rn->inlev[i];
    if (rn->trk_in) { il = rn->tin[(i * CD_TRACKS + k) * 2]; ir = rn->tin[(i * CD_TRACKS + k) * 2 + 1]; m = rn->tlev[i * CD_TRACKS + k]; }
    rec_tick(e, t, c, il, ir, m, rn->thr);

    /* play / stop fade */
    if (t->playing && t->rec_state != ST_REC && c->gate) { if ((t->play_g += rn->fade) > 1.f) t->play_g = 1.f; }
    else if ((t->play_g -= rn->fade) < 0.f) t->play_g = 0.f;
    if (t->clear_pending && t->play_g <= 0.f) { do_clear(e, t); prep(e, t, c); }
    t->gl += (c->gl - t->gl) * 0.004f;
    t->gr += (c->gr - t->gr) * 0.004f;
    t->gs += (c->send - t->gs) * 0.004f;
    t->gv += (c->vsend - t->gv) * 0.004f;

    if (t->play_g <= 0.f || c->L <= 0 || t->rec_state == ST_REC) { t->writing = 0; t->wob = 0; t->sc.active = 0; t->st.on = 0; eq_rest(&t->eq); return; }

    double spd = c->speed + wobble(&t->wob, c->wv, c->speed);
    play_move(e, t, c, spd);
    dub_tick(e, t, c, il, ir, rn->cm0);
    float dl, dr;
    play_read(t, c, k, spd, rn->beats, &dl, &dr);
    if (!c->lock) {
        double was = t->pos;
        t->pos = wrap(was + spd, c->ls, c->L);
        if (fabs(t->pos - was) > c->L / 2.0) t->turn = 1;
    }
    /* the FX send splits the track: that much goes through the
     * master FX, the rest past it (dry) */
    eq_run(&t->eq, &dl, &dr);
    float ol = warm_clip(dl * t->play_g * t->gl, &t->dc[0]);
    float orr = warm_clip(dr * t->play_g * t->gr, &t->dc[1]);
    if (own) rn->tob[(i * CD_TRACKS + k) * 2] = ol, rn->tob[(i * CD_TRACKS + k) * 2 + 1] = orr;
    sum->sl += ol * t->gs; sum->sr += orr * t->gs;
    sum->vl += ol * t->gv; sum->vr += orr * t->gv;   /* the reverb: a send of its own */
    sum->ml += ol * (1 - t->gs); sum->mr += orr * (1 - t->gs);
}

/* a block of the tracks, frame by frame with the transport */
static void tracks_block(Engine *e, Render *rn, int own, int n)
{
    Transport *tr = &e->tr;
    for (int i = 0; i < n; i++) {
        Sums sum = {0};
        if (!rn->print) { sum.sl = rn->ifx[2 * i]; sum.sr = rn->ifx[2 * i + 1]; sum.vl = rn->ivb[2 * i]; sum.vr = rn->ivb[2 * i + 1]; }
        if (own) for (int k = 0; k < 2 * CD_TRACKS; k++) rn->tob[i * 2 * CD_TRACKS + k] = 0.f;
        for (int k = 0; k < CD_TRACKS; k++) track_tick(e, rn, k, i, own, &sum);
        rn->mix[2 * i] = sum.ml; rn->mix[2 * i + 1] = sum.mr;
        rn->snd[2 * i] = sum.sl; rn->snd[2 * i + 1] = sum.sr;
        rn->vb[2 * i] = sum.vl; rn->vb[2 * i + 1] = sum.vr;

        rn->phb[i] = tr->phase; rn->runb[i] = (uint8_t)(tr->running != 0);
        if (tr->running) {
            double ph0 = tr->phase;
            tr->phase += tr->rate;
            tr->bar_edge = floor(tr->phase) > floor(ph0);
        } else tr->bar_edge = 0;
    }
}

/* a block out: the loops' mix, the live input and the metronome. The input is heard through Conduit only as far as
 * Input monitor says, overdubbing or not: an interface that monitors its own input would otherwise be heard twice,
 * the second copy late. Its effects are heard whatever the monitor (what's sent to the FX is taken off the dry, as
 * on a track) */
static void output_block(Engine *e, Render *rn, float *out, int n)
{
    float mon_t = rn->p[P_MONITOR];
    float master = rn->p[P_MASTER];
    /* the metronome: in the headphones only, never in a take, a track's own output or a saved file */
    int click = (int)(rn->p[P_CLICK] + 0.5f), clicks = click == CLICK_ON;
    for (int k = 0; k < CD_TRACKS; k++) {
        const Track *t = &e->trk[k];
        clicks |= (t->rec_state == ST_ARMED && t->counting) || (click == CLICK_REC && (t->rec_state == ST_REC || (t->rec_state == ST_ARMED && t->arm_sync)));
    }
    float clvl = clampf(rn->p[P_CLICK_LVL], 0.f, 1.f) * 0.7f;
    for (int i = 0; i < n; i++) {
        float ck = 0.f;
        if (rn->runb[i]) {
            long b = (long)floor(rn->phb[i] * rn->beats + 1e-6);
            if (b != e->clk_beat) {
                e->clk_beat = b;
                if (clicks) { e->clk_n = 0; e->clk_ph = 0; e->clk_hz = b % rn->beats == 0 ? 1600.f : 1000.f; }
            }
        }
        if (e->clk_n >= 0) {
            ck = sinf(e->clk_ph) * expf(-e->clk_n / (0.010f * CD_SR)) * clvl;
            e->clk_ph += 2.f * (float)M_PI * e->clk_hz / CD_SR;
            if (++e->clk_n > CD_SR / 16) e->clk_n = -1;
        }
        e->mon_g += (mon_t - e->mon_g) * rn->fade;
        float oc[2];
        for (int c = 0; c < 2; c++) oc[c] = rn->mix[2 * i + c] * master + rn->inb[2 * i + c] * (1 - rn->ifs[i]) * e->mon_g;
        if (rn->out_mono) oc[0] = oc[1] = (oc[0] + oc[1]) * 0.5f;
        for (int c = 0; c < 2; c++) {
            float o = sat(oc[c] + ck);   /* loops + monitored input round off instead of clipping */
            float a = fabsf(o); if (a > rn->outmax) rn->outmax = a;
            out[2 * i + c] = o;
        }
    }
}

/* what the screen shows: where each track plays, that a take changed, the peaks */
static void render_shown(Engine *e, const Render *rn, int frames)
{
    for (int k = 0; k < CD_TRACKS; k++) {
        Track *t = &e->trk[k];
        t->pos_i = (int)t->pos;
        t->sc_pos_i = t->sc.active ? (int)t->sc.last : -1;
        t->sc_step_i = t->sc.step; t->sc_pass_i = t->sc.pass;
        if (t->writing || t->rec_state == ST_REC) t->version++;
        if (t->dubbed || t->rec_state == ST_REC) edited(e, t);
        t->dubbed = 0;
    }
    float dec = powf(0.9995f, (float)frames);
    e->in_peak = rn->inmax > e->in_peak * dec ? rn->inmax : e->in_peak * dec;
    e->out_peak = rn->outmax > e->out_peak * dec ? rn->outmax : e->out_peak * dec;
}

void eng_render_mc(Engine *e, float *out, float *trk, int frames)
{
    Render rnd, *rn = &rnd;
    float *p = rn->p;
    for (int k = 0; k < CD_TRACKS; k++) handle_cmds(e, &e->trk[k]);
    memcpy(p, e->p, sizeof rn->p);
    transport_update(e, p);
    rn->beats = (int)p[P_BEATS]; if (rn->beats < 1) rn->beats = 1;
    rn->gain = db2lin(p[P_IN_GAIN]);
    rn->thr = db2lin(p[P_THRESH]);
    rn->in_ch = (int)(p[P_IN_CHAN] + 0.5f);
    rn->out_mono = p[P_OUT_MONO] > 0.5f;
    rn->trk_in = e->trk_in;
    rn->fade = 1.f / CD_FADE;
    rn->inmax = rn->outmax = 0;
    Transport *tr = &e->tr;
    input_begin(e, rn, frames);
    int done = 0;
    while (done < frames) {
        int n = frames - done > BLK ? BLK : frames - done;
        if (e->scene_req >= 0) {
            /* a scene comes in on the frame the bar starts: the block before it ends there */
            if (p[P_SCENE_WHEN] > 0.5f || !tr->running || tr->rate <= 0 || tr->bar_edge) scene_apply(e, p);
            else {
                double left = ceil((floor(tr->phase) + 1 - tr->phase) / tr->rate - 1e-6);
                if (left < n) n = left < 1 ? 1 : (int)left;
            }
        }
        n = later_step(e, p, n);
        if (e->glide.on) glide_step(e, p, n);
        moves_step(e, p, done, n);
        float fpm[P_COUNT];
        const float *fp = fx_moved(p, fpm, &e->fmv, tr->cyc);   /* the effects' settings */
        for (int k = 0; k < CD_TRACKS; k++) { prep(e, &e->trk[k], &rn->tc[k]); eq_prep(&e->trk[k].eq, rn->tc[k].tp); }
        input_read(e, rn, n);
        input_print(e, rn, fp, e->out_total + (uint64_t)done, n);
        tracks_block(e, rn, trk != NULL, n);
        fx_block(&e->fx, fp, tr->cyc, rn->snd, n);
        verb_process(&e->verb, fp, rn->vb, n);
        for (int i = 0; i < 2 * n; i++) rn->mix[i] += rn->snd[i] + rn->vb[i];
        msc_block(&e->msc, fp, rn->beats, rn->mix, rn->phb, rn->runb, tr->cyc, e->out_total + (uint64_t)done, 0, n);
        glue_block(&e->glue, p, rn->mix, n);
        if (rn->print) for (int i = 0; i < 2 * n; i++) rn->mix[i] += rn->ifx[i] + rn->ivb[i];
        output_block(e, rn, out + 2 * done, n);
        if (trk)   /* each track on its own: times Master, rounded off as the mix is */
            for (int i = 0; i < n * 2 * CD_TRACKS; i++) trk[(size_t)done * 2 * CD_TRACKS + i] = sat(rn->tob[i] * p[P_MASTER]);
        done += n;
    }
    __atomic_store_n(&e->ring_r, rn->r, __ATOMIC_RELEASE);
    e->out_total += (uint64_t)frames;
    render_shown(e, rn, frames);
}

/* ---------------------------------------------------------- UI side */

void eng_rec_button(Engine *e, int t) { __atomic_fetch_or(&e->trk[t].cmd, CMD_REC, __ATOMIC_ACQ_REL); }
int eng_later(Engine *e, int k, int what, float v)
{
    Later *l = k < CD_TRACKS ? &e->trk[k].later : &e->later;
    uint32_t bit = 1u << what;
    if (__atomic_fetch_and(&l->on, ~bit, __ATOMIC_ACQ_REL) & bit) return 2;
    if (eng_wait_bars(e->p) <= 0 || !e->tr.running) return 0;
    if (what == LT_PLAY && (e->trk[k].len <= 0 || e->trk[k].rec_state == ST_REC)) return 0;
    l->v[what] = what == LT_PLAY ? !e->trk[k].playing : v;
    __atomic_fetch_or(&l->on, bit, __ATOMIC_ACQ_REL);
    return 1;
}

void eng_later_drop(Engine *e, int k, int id)
{
    if (id == P_MSC_MODE) later_off(&e->later, LT_SCATTER);
    for (int i = LT_MUTE; i < LT_N; i++) if (LT_PARAM[i] == id) later_off(&e->trk[k].later, i);
}

void eng_play_toggle(Engine *e, int t) { __atomic_fetch_or(&e->trk[t].cmd, CMD_PLAY, __ATOMIC_ACQ_REL); }

/* ---- undo stack (UI thread) */

/* a buffer let go under the audio lock is freed after it (giving 40 MB back takes a while) */
static void bury(Engine *e, float *b)
{
    if (!b) return;
    if (e->ndead == (int)(sizeof e->dead / sizeof e->dead[0])) free(e->dead[--e->ndead]);
    e->dead[e->ndead++] = b;
}

static float *take_buf(const Track *t) { return malloc((size_t)t->cap * 2 * sizeof(float)); }   /* (pages used as they're filled) */
static size_t take_bytes(int len) { return (size_t)len * 2 * sizeof(float); }

static void undo_drop_oldest(Engine *e, Track *t)
{
    if (!t->undo_n) return;
    if (t->undo[0].data) t->undo_bytes -= take_bytes(t->undo[0].len);
    bury(e, t->undo[0].data);
    memmove(&t->undo[0], &t->undo[1], sizeof(UndoLevel) * (size_t)(t->undo_n - 1));
    t->undo_n--;
}

static void redo_reset(Engine *e, Track *t)
{
    while (t->redo_n) {
        UndoLevel *u = &t->redo[--t->redo_n];
        if (u->data) t->undo_bytes -= take_bytes(u->len);
        bury(e, u->data);
    }
}

static void undo_reset(Engine *e, Track *t)
{
    redo_reset(e, t);
    while (t->undo_n) undo_drop_oldest(e, t);
    t->undo_stale = 0;
}

/* a new take since: the old steps no longer apply */
static void undo_check(Engine *e, Track *t) { if (t->undo_stale) undo_reset(e, t); }

/* the take as it is, but for its samples */
static UndoLevel level_now(const Track *t, int kind)
{
    UndoLevel u; memset(&u, 0, sizeof u);
    u.kind = kind; u.len = t->len; u.synced = t->synced;
    u.phase0 = t->phase0; u.cyc_rec = t->cyc_rec; u.cycles = t->cycles;
    memcpy(u.p, t->p, sizeof u.p);
    return u;
}

/* room for one more step of that many bytes */
static void undo_room(Engine *e, Track *t, size_t bytes)
{
    redo_reset(e, t);
    while (t->undo_n && (t->undo_n == CD_UNDO_LEVELS || t->undo_bytes + bytes > CD_UNDO_BYTES)) undo_drop_oldest(e, t);
}

static void undo_push(Engine *e, Track *t, int kind)
{
    undo_check(e, t);
    int len = t->len;
    if (len <= 0) return;
    size_t bytes = kind == UNDO_DUB ? take_bytes(len) : 0;
    if (bytes > CD_UNDO_BYTES) return;
    undo_room(e, t, bytes);
    UndoLevel u = level_now(t, kind);
    if (bytes) {
        /* the audio thread only reads the buffer until the overdub starts */
        if (!(u.data = take_buf(t))) return;
        memcpy(u.data, t->buf, bytes);
        t->undo_bytes += bytes;
    }
    t->undo[t->undo_n++] = u;
}

static void swap_buf(Engine *e, Track *t, float *b) { pthread_mutex_lock(&e->buf_mx); t->buf = b; edited(e, t); pthread_mutex_unlock(&e->buf_mx); }

/* another take in the track's place: its length and place in time */
static void take_state(Track *t, int len, int synced, double phase0, double cyc_rec, double cycles, float ls, float le)
{
    t->overdub = 0; t->clear_pending = 0; t->rec_state = ST_IDLE; t->counting = 0; t->decay_armed = 0;
    t->len = t->rec_pos = len; t->synced = synced; t->phase0 = phase0; t->cyc_rec = cyc_rec; t->cycles = cycles;
    t->p[P_LOOP_START] = ls; t->p[P_LOOP_END] = le;
    t->xleft = 0; t->snap = 1; t->last_od = -1; t->writing = 0; t->st.on = 0; t->sc.active = 0;
    if (len <= 0) { t->playing = 0; t->play_g = 0; }
    t->version++;
}

/* the newest step of from: its take and the track's change places, and the step goes over to to */
static int undo_step(Engine *e, Track *t, UndoLevel *from, int *nf, UndoLevel *to, int *nt)
{
    UndoLevel u = from[*nf - 1], was = level_now(t, u.kind);
    was.data = t->buf;
    if (u.kind == UNDO_DUB) {
        t->overdub = 0;
        swap_buf(e, t, u.data);
        t->version++;
    } else {
        swap_buf(e, t, u.data);
        if (u.kind == UNDO_PASTE) memcpy(t->p, u.p, sizeof t->p);
        take_state(t, u.len, u.synced, u.phase0, u.cyc_rec, u.cycles, u.p[P_LOOP_START], u.p[P_LOOP_END]);
    }
    t->undo_bytes += take_bytes(was.len); t->undo_bytes -= take_bytes(u.len);
    --*nf;
    to[(*nt)++] = was;
    return u.kind;
}

void eng_overdub_toggle(Engine *e, int ti)
{
    Track *t = &e->trk[ti];
    if (!t->overdub && t->len > 0 && t->rec_state == ST_IDLE && !e->busy && !t->clear_pending)
        undo_push(e, t, UNDO_DUB);
    __atomic_fetch_or(&t->cmd, CMD_ODUB, __ATOMIC_ACQ_REL);
}

void eng_erase(Engine *e, int ti)
{
    Track *t = &e->trk[ti];
    if (t->len > 0 && t->rec_state == ST_IDLE && !t->clear_pending) undo_push(e, t, UNDO_ERASE);
    __atomic_fetch_or(&t->cmd, CMD_CLEAR, __ATOMIC_ACQ_REL);
}

void eng_clear(Engine *e, int ti) { do_clear(e, &e->trk[ti]); undo_reset(e, &e->trk[ti]); }

int eng_undo_count(Engine *e, int ti) { undo_check(e, &e->trk[ti]); return e->trk[ti].undo_n; }
int eng_redo_count(Engine *e, int ti) { undo_check(e, &e->trk[ti]); return e->trk[ti].redo_n; }

void eng_ui_tick(Engine *e)
{
    free_dead(e);
    for (int k = 0; k < CD_TRACKS; k++) {
        Track *t = &e->trk[k];
        int want = t->p[P_DECAY_MODE] > 0.5f && t->p[P_DECAY] > 0.f && t->playing && t->len > 0
                   && t->rec_state == ST_IDLE && !t->clear_pending;
        if (want && !t->decay_armed) {
            /* the loop as it was before it starts to fade: undo gets it back */
            undo_push(e, t, UNDO_DUB);
            t->decay_armed = 1;
        } else if (!want && !t->overdub) t->decay_armed = 0;
    }
}

int eng_undo(Engine *e, int ti)
{
    Track *t = &e->trk[ti];
    undo_check(e, t);
    if (!t->undo_n || t->rec_state == ST_REC) return 0;
    UndoLevel *u = &t->undo[t->undo_n - 1];
    if (u->kind == UNDO_ERASE) {
        /* the samples are still in the buffer: give the take back, stopped */
        __atomic_fetch_and(&t->cmd, ~CMD_CLEAR, __ATOMIC_ACQ_REL);
        t->overdub = 0; t->clear_pending = 0; t->playing = 0; t->rec_state = ST_IDLE;
        t->len = t->rec_pos = u->len;
        t->p[P_LOOP_START] = u->p[P_LOOP_START]; t->p[P_LOOP_END] = u->p[P_LOOP_END];
        int ls, le; eng_loop_range(e, ti, &ls, &le);
        t->pos = ls; t->snap = 1;
        t->redo[t->redo_n++] = *u;
        t->undo_n--;
        t->version++; edited(e, t);
        return UNDO_ERASE;
    }
    if (u->kind == UNDO_DUB && t->len != u->len) { undo_reset(e, t); return 0; }
    return undo_step(e, t, t->undo, &t->undo_n, t->redo, &t->redo_n);
}

int eng_redo(Engine *e, int ti)
{
    Track *t = &e->trk[ti];
    undo_check(e, t);
    if (!t->redo_n || t->rec_state == ST_REC) return 0;
    UndoLevel *u = &t->redo[t->redo_n - 1];
    if (u->kind == UNDO_ERASE) {
        t->undo[t->undo_n++] = *u;
        t->redo_n--;
        __atomic_fetch_or(&t->cmd, CMD_CLEAR, __ATOMIC_ACQ_REL);
        return UNDO_ERASE;
    }
    if (u->kind == UNDO_DUB && t->len != u->len) { redo_reset(e, t); return 0; }
    return undo_step(e, t, t->redo, &t->redo_n, t->undo, &t->undo_n);
}

/* ------------------------------------------- whole takes: multiply, copy, capture */

void eng_take_drop(Take *k) { free(k->buf); k->buf = NULL; }

int eng_take_new(const Engine *e, Take *k)
{
    memset(k, 0, sizeof *k);
    k->le = 1.f; k->from = -1; k->playing = 1;
    return (k->buf = take_buf(&e->trk[0])) != NULL;
}

int eng_take_double(Engine *e, int ti, Take *k)
{
    const Track *t = &e->trk[ti];
    if (!eng_track_has(e, ti)) return 0;
    int ls, le, xf; loop_region(t->len, t->p, &ls, &le, &xf);
    int L = le - xf - ls;
    if (L < 4 * CD_XFADE) return -2;
    if (2 * (long)L + CD_XFADE > t->cap) return -1;
    if (!eng_take_new(e, k)) return 0;
    /* the window as it plays, seam and all, twice, and its start again for the new seam */
    for (int i = 0; i < 2 * L + CD_XFADE; i++) loop_val(t->buf, ls, le, xf, ls + i % L, &k->buf[2 * i], &k->buf[2 * i + 1]);
    k->len = 2 * L + CD_XFADE;
    k->synced = t->synced; k->cyc_rec = t->cyc_rec;
    if (t->cyc_rec > 0) { k->phase0 = t->phase0 + ls / t->cyc_rec; k->cycles = 2 * L / t->cyc_rec; }
    k->cont = 1; k->shift = ls; k->playing = t->playing;
    return 1;
}

int eng_take_copy(Engine *e, int from, Take *k)
{
    const Track *t = &e->trk[from];
    if (!eng_track_has(e, from) || !eng_take_new(e, k)) return 0;
    k->len = t->len;
    memcpy(k->buf, t->buf, take_bytes(k->len));
    k->synced = t->synced; k->phase0 = t->phase0; k->cyc_rec = t->cyc_rec; k->cycles = t->cycles;
    k->ls = t->p[P_LOOP_START]; k->le = t->p[P_LOOP_END];
    k->has_p = 1; memcpy(k->p, t->p, sizeof k->p);
    k->from = from; k->playing = t->playing;
    return 1;
}

void eng_take_put(Engine *e, int ti, Take *k)
{
    Track *t = &e->trk[ti];
    undo_check(e, t);
    __atomic_fetch_and(&t->cmd, ~CMD_CLEAR, __ATOMIC_ACQ_REL);
    undo_room(e, t, take_bytes(t->len));
    UndoLevel u = level_now(t, k->has_p ? UNDO_PASTE : UNDO_TAKE);
    u.data = t->buf;
    t->undo_bytes += take_bytes(u.len);
    t->undo[t->undo_n++] = u;
    swap_buf(e, t, k->buf);
    k->buf = NULL;
    if (k->has_p) memcpy(t->p, k->p, sizeof t->p);
    take_state(t, k->len, k->synced, k->phase0, k->cyc_rec, k->cycles, k->ls, k->le);
    if (k->cont) t->pos -= k->shift;
    else { t->play_g = 0; t->pos = k->from >= 0 ? e->trk[k->from].pos : 0; }
    if (t->pos < 0) t->pos = 0;
    t->playing = k->playing;
}

void eng_forget(Engine *e, int ti) { undo_reset(e, &e->trk[ti]); }

void eng_set_bar(Engine *e, double cyc)
{
    if (follows_now(e)) return;
    double set = eng_tempo_bar(e->p);
    if (set > 0) cyc = set;
    e->clk_beat = -1;
    bar_start(e, cyc);
}

int eng_swap(Engine *e, int a, int b)
{
    Track *x = &e->trk[a], *y = &e->trk[b];
    if (a == b || x->rec_state != ST_IDLE || y->rec_state != ST_IDLE) return 0;
    undo_check(e, x); undo_check(e, y);
    pthread_mutex_lock(&e->buf_mx);
    Track tmp = *x; *x = *y; *y = tmp;
    /* the sticks' and the X/Y pad's hold on a lane stays with the lane */
    float bd = x->bend, xy = x->xy; x->bend = y->bend; x->xy = y->xy; y->bend = bd; y->xy = xy;
    unsigned v = (x->version > y->version ? x->version : y->version) + 1;
    x->version = y->version = v;   /* (edit goes with the take: it is the same one) */
    pthread_mutex_unlock(&e->buf_mx);
    return 1;
}

/* the frames of input kept for track t (its own, Per track) */
static double cap_room(const Engine *e) { return (e->trk_in ? CD_CAP_RING_T : CD_CAP_RING) - CD_SR; }

int eng_capture_ask(Engine *e, int ti, int bars, CapReq *r)
{
    const Transport *tr = &e->tr;
    memset(r, 0, sizeof *r);
    r->trk = ti;
    double F = (double)e->out_total, oldest = F - cap_room(e);
    if (oldest < 0) oldest = 0;
    if (tr->cyc <= 0 || !tr->running || !eng_bar_used(e)) {
        /* no bar: the last thing played (eng_capture_take looks for it) */
        if (F - oldest < CD_SR / 2) return 0;
        r->start = (uint64_t)oldest; r->end = e->out_total;
        return 1;
    }
    if (oldest < (double)e->cap_run0) oldest = (double)e->cap_run0;
    /* the press, where it was heard: up to an eighth of a bar early is the bar line coming */
    double heard = tr->phase - e->lat_frames / tr->cyc;
    r->b1 = floor(heard + 0.125);
    double F1 = F + (r->b1 - tr->phase) * tr->cyc + e->cap_comp;
    while (bars > 1 && (F1 - bars * tr->cyc < oldest || bars * tr->cyc + CD_XFADE > e->trk[ti].cap)) bars >>= 1;
    if (F1 - bars * tr->cyc < oldest || bars * tr->cyc + CD_XFADE > e->trk[ti].cap) return 0;
    r->bars = bars; r->cyc = tr->cyc;
    r->start = (uint64_t)llround(F1 - bars * tr->cyc);
    r->end = r->start + (uint64_t)llround(bars * tr->cyc) + CD_XFADE;
    return 1;
}

int eng_capture_ready(const Engine *e, const CapReq *r) { return e->out_total >= r->end; }

int eng_capture_take(Engine *e, const CapReq *r, Take *k)
{
    int per = e->trk_in, st = per ? 2 * CD_TRACKS : 2;
    uint64_t mask = per ? CD_CAP_RING_T - 1 : CD_CAP_RING - 1, a = r->start, b = r->end;
    const float *ring = per ? e->cap_trk + 2 * r->trk : e->cap_ring;
#define CAP(F, c) ring[((F) & mask) * (uint64_t)st + (c)]
#define LOUD(F) (fabsf(CAP(F, 0)) > 0.01f || fabsf(CAP(F, 1)) > 0.01f)   /* -40 dB */
    if (!r->bars) {
        /* back from the end to the last sound, then on back to where a pause
         * of a second and a half came before it */
        uint64_t f = b, last;
        while (f > a && !LOUD(f - 1)) f--;
        if (f == a) return 0;
        last = f; b = last + CD_SR / 10 < r->end ? last + CD_SR / 10 : r->end;
        uint64_t first = f - 1;
        while (f > a && first - (f - 1) < (uint64_t)CD_SR * 3 / 2) { f--; if (LOUD(f)) first = f; }
        a = first > a + CD_SR / 100 ? first - CD_SR / 100 : a;
    }
    if (b - a > (uint64_t)e->trk[r->trk].cap) a = b - (uint64_t)e->trk[r->trk].cap;
    if (b - a < MIN_TAKE || !eng_take_new(e, k)) return 0;
    float pk = 0;
    k->len = (int)(b - a);
    for (int i = 0; i < k->len; i++)
        for (int c = 0; c < 2; c++) { float v = CAP(a + (uint64_t)i, c); k->buf[2 * i + c] = v; if (fabsf(v) > pk) pk = fabsf(v); }
#undef LOUD
#undef CAP
    if (pk < 0.001f) { eng_take_drop(k); return 0; }
    if (r->bars) {
        k->synced = 1; k->cycles = r->bars; k->phase0 = r->b1 - r->bars;
        k->cyc_rec = (double)(k->len - CD_XFADE) / r->bars;
    }
    return 1;
}

void eng_set_buffer(Engine *e, int ti, const float *st, int frames)
{
    Track *t = &e->trk[ti];
    if (frames > t->cap) frames = t->cap;
    t->playing = 0; t->overdub = 0; t->rec_state = ST_IDLE; later_off(&t->later, LT_PLAY);
    undo_reset(e, t);
    edited(e, t);
    t->st.on = 0; t->sc.active = 0; t->counting = 0;
    memcpy(t->buf, st, (size_t)frames * 2 * sizeof(float));
    t->len = frames; t->rec_pos = frames; t->pos = 0; t->play_g = 0; t->clear_pending = 0; t->decay_armed = 0;
    t->xleft = 0; t->snap = 1;
    t->p[P_LOOP_START] = 0.f; t->p[P_LOOP_END] = 1.f;
    t->synced = 0;
    if (t->p[P_SYNC] < 0.5f && frames > MIN_TAKE) {
        int ls, le; eng_loop_range(e, ti, &ls, &le);
        double play = le - ls, set = follows_now(e) ? 0 : eng_tempo_bar(e->p), cyc = set > 0 ? set : e->tr.cyc;
        double whole = cyc > 0 ? snap_near(frames / cyc) : 0;
        if (cyc > 0 && fabs(frames / cyc - whole) < 0.002 * whole && frames + CD_XFADE <= t->cap) {
            /* whole bars already (a mix or track Conduit saved, from bar 1):
             * it loops as it is, so its seam partner is its own start */
            memcpy(t->buf + 2 * (size_t)frames, t->buf, sizeof(float) * 2 * CD_XFADE);
            t->len = t->rec_pos = frames + CD_XFADE;
            t->cycles = whole; t->cyc_rec = frames / whole; t->phase0 = 0; t->synced = 1;
        } else if (!bar_used(e, t)) {
            /* the only synced track: it sets the bar */
            bar_start(e, play);
            t->phase0 = 0; t->cyc_rec = play; t->cycles = 1; t->synced = 1;
        } else if (cyc > 0) {
            /* fit it to the nearest whole length (a slight varispeed) */
            double c = snap_near(play / cyc);
            t->cycles = c; t->cyc_rec = play / c; t->phase0 = 0; t->synced = 1;
        }
    }
    t->version++;
}

/* ------------------------------------------------------------ mixdown */

static long gcdl(long a, long b) { while (b) { long t = a % b; a = b; b = t; } return a; }

/* q quarter bars, made long enough for a move to come round in */
static long whole_move(long q, const float *mp)
{
    long mq = lround(ceil(mv_cycle(mp) * 4));
    return mq > 0 ? q / gcdl(q, mq) * mq : q;
}

int eng_mix_begin(Engine *e, Mixdown *m, int max_frames)
{
    memset(m, 0, sizeof *m);
    memcpy(m->p, e->p, sizeof m->p);
    double cyc = e->tr.cyc;
    m->cyc = cyc;
    glue_reset(&m->glue);
    long q = 0;                /* quarter bars all synced tracks repeat in */
    double longest = 0;
    for (int k = 0; k < CD_TRACKS; k++) {
        Track *t = &e->trk[k];
        memcpy(m->tp[k], t->p, sizeof m->tp[k]);
        if (!eng_track_has(e, k)) continue;
        const float *tp = m->tp[k];
        loop_region(t->len, tp, &m->ls[k], &m->le[k], &m->xf[k]);
        int end = m->le[k] - m->xf[k], L = end - m->ls[k];
        if (L < 1) continue;
        m->on[k] = 1;
        double pitch = eng_rate(tp, 0), user = eng_time_rate(tp, 0);
        int rev = tp[P_REVERSE] > 0.5f;
        int sy = lock_mode(t) && cyc > 0;
        double sp = sy ? user * t->cyc_rec / cyc : user;
        m->str[k] = voice_speed(tp, L, pitch, sp, mv_has(tp, MV_PITCH), &m->speed[k], &m->vr[k]);
        m->turn[k] = 1;
        eq_prep(&m->eq[k], tp);
        if (sy) {
            /* from bar 1, where it would play there */
            double el = (0 - t->phase0) * t->cyc_rec;
            double d = fmod(el - m->ls[k], (double)L); if (d < 0) d += L;
            m->pos[k] = rev ? end - 1 - d : m->ls[k] + d;
            double bars = L / (t->cyc_rec * user);
            long qq = lround(bars * 4);
            if (qq >= 1 && fabs(qq / 4.0 - bars) < 0.01) q = q ? q / gcdl(q, qq) * qq : qq;
            if (tp[P_SC_MODE] >= 0.5f) {
                /* the whole scatter pattern: its random part, and its
                 * Euclidean cycle when that's a whole number of quarter bars */
                long pq = 4L << clampi((int)tp[P_SC_BARS], 0, 3);
                q = q ? q / gcdl(q, pq) * pq : pq;
                int beats = (int)m->p[P_BEATS], ec = sc_cycle(tp, beats);
                double eqf = ec * 4.0 / sc_bar_stepsf(tp, beats);
                long eq = lround(eqf);
                if (tp[P_SC_TRIG] >= 0.5f && eq >= 1 && fabs(eqf - eq) < 1e-6) q = q / gcdl(q, eq) * eq;
            }
            else if (bars * cyc > longest) longest = bars * cyc;
            for (int j = 0; j < 2; j++) q = whole_move(q, tp + P_MV1_TO + j * (P_MV2_TO - P_MV1_TO));
            if (q > 4 * 256) q = 4 * 256;
        } else {
            m->pos[k] = rev ? end - 1 : m->ls[k];
            if (L / user > longest) longest = L / user;
        }
        m->xy[k] = clampf(t->xy, 0.f, 1.f);   /* as heard, X/Y mix included */
        pan_gains(tp, tp[P_VOLUME] * m->xy[k], &m->gl[k], &m->gr[k]);
        m->mute[k] = tp[P_MUTE] > 0.5f;
        m->send[k] = clampf(tp[P_FX_SEND], 0.f, 1.f);
        m->vsend[k] = clampf(tp[P_VERB_SEND], 0.f, 1.f);
    }
    if (q && m->p[P_MSC_MODE] >= 0.5f) {
        /* the whole master scatter pattern too */
        long pq = 4L << clampi((int)m->p[P_MSC_BARS], 0, 3);
        q = q / gcdl(q, pq) * pq;
        float mtp[P_TRACK_N]; msc_params(m->p, mtp);
        int beats = (int)m->p[P_BEATS], ec = sc_cycle(mtp, beats);
        double eqf = ec * 4.0 / sc_bar_stepsf(mtp, beats);
        long eq = lround(eqf);
        if (mtp[P_SC_TRIG] >= 0.5f && eq >= 1 && fabs(eqf - eq) < 1e-6) q = q / gcdl(q, eq) * eq;
    }
    if (q) { q = whole_move(q, m->p + P_FMV_TO); if (q > 4 * 256) q = 4 * 256; }
    double frames = q ? q / 4.0 * cyc : longest;
    if (frames > max_frames) frames = max_frames;
    if (frames < 1 || fx_init(&m->fx)) { m->frames = 0; return 0; }
    if (verb_init(&m->verb)) { fx_free(&m->fx); m->frames = 0; return 0; }
    if (m->p[P_MSC_MODE] >= 0.5f && cyc > 0) {
        m->msc.ring = calloc((size_t)MSC_RING * 2, sizeof(float));
        m->msc.yring = calloc((size_t)MSC_RING * 2, sizeof(float));
        if (!m->msc.ring || !m->msc.yring) { free(m->msc.ring); free(m->msc.yring); m->msc.ring = m->msc.yring = NULL;
                                             fx_free(&m->fx); verb_free(&m->verb); m->frames = 0; return 0; }
    }
    fx_reset(&m->fx, m->p);
    m->frames = (int)(frames + 0.5);
    /* one pass first, thrown away, so the delay's tail wraps round seamlessly */
    double save[CD_TRACKS]; memcpy(save, m->pos, sizeof save);
    float blk[BLK * 2];
    for (int done = 0; done < m->frames; done += BLK) {
        int n = m->frames - done < BLK ? m->frames - done : BLK;
        eng_mix_render(e, m, blk, NULL, n);
    }
    /* where a move has pulled the tape to, going round for ever: from nothing it had got to wob, less what
     * it would have been drawn back by from there. The file starts where it ends */
    for (int k = 0; k < CD_TRACKS; k++) m->pos[k] = save[k] + (m->wob[k] /= 1.0 - pow(WOB_KEEP, m->frames));
    m->done = 0;
    return m->frames;
}

void eng_mix_render(Engine *e, Mixdown *m, float *mix, float *stems[CD_TRACKS], int n)
{
    float snd[BLK * 2], vb[BLK * 2];
    for (int done = 0; done < n; done += BLK) {
        int b = n - done < BLK ? n - done : BLK;
        float *mx = mix + 2 * done;
        /* the moves, as moves_step's, from bar 1 */
        double at = m->done + done, bars = at / (m->cyc > 0 ? m->cyc : 2.0 * CD_SR);
        mv_step(&m->fmv, m->p + P_FMV_TO, 2 * CD_TRACKS + 1, bars, at / CD_SR, 0.f, b);
        m->msc.s.hold = (int)m->p[P_FMV_TO] == FMV_SCATTER;
        float fpm[P_COUNT];
        const float *fp = fx_moved(m->p, fpm, &m->fmv, m->cyc);
        for (int i = 0; i < 2 * b; i++) { mx[i] = 0; snd[i] = 0; vb[i] = 0; }
        for (int k = 0; k < CD_TRACKS; k++) {
            float *sk = stems && stems[k] ? stems[k] + 2 * done : NULL;
            if (sk) memset(sk, 0, sizeof(float) * 2 * b);
            if (!m->on[k]) continue;
            const Track *t = &e->trk[k];
            const float *tp = m->tp[k];
            double pp = m->pos[k], wv = 1.0, vr = m->vr[k];
            float gl = m->gl[k], gr = m->gr[k], sd = m->send[k], vs = m->vsend[k], mt[P_TRACK_N];
            if (mv_on(tp)) {
                for (int j = 0; j < 2; j++)
                    mv_step(&m->mv[k][j], tp + P_MV1_TO + j * (P_MV2_TO - P_MV1_TO), (unsigned)(2 * k + j + 1), bars, at / CD_SR, 0.f, b);
                memcpy(mt, tp, sizeof mt);
                wv = mv_track(mt, m->mv[k]);
                if (m->str[k]) vr *= wv, wv = 1.0;
                pan_gains(mt, mt[P_VOLUME] * m->xy[k], &gl, &gr);
                sd = mt[P_FX_SEND]; vs = mt[P_VERB_SEND];
                eq_prep(&m->eq[k], mt);
                m->sc[k].hold = mv_has(tp, MV_AMOUNT);
                if (mv_has(tp, MV_WINDOW)) {
                    if (m->turn[k]) {
                        LoopWin was = { m->ls[k], m->le[k], m->xf[k] };
                        m->win[k] = mv_window(tp, m->mv[k]);
                        mv_put_window(mt, m->win[k]);
                        loop_region(t->len, mt, &m->ls[k], &m->le[k], &m->xf[k]);
                        int l0 = m->ls[k], L0 = m->le[k] - m->xf[k] - l0;
                        double to = wrap(pp, l0, L0);
                        if (win_cut(&was, l0, m->le[k], m->xf[k], pp)) { m->xwin[k] = was; m->xpos[k] = pp; m->xleft[k] = CD_FADE; }   /* as live: over to it */
                        pp = to;
                    }
                }
                m->turn[k] = 0;
                tp = mt;
            }
            int ls = m->ls[k], le = m->le[k], xf = m->xf[k], L = le - xf - ls;
            int scat = tp[P_SC_MODE] >= 0.5f;
            double scbar = t->synced && t->cyc_rec > 0 ? t->cyc_rec : 0;
            int beats = (int)m->p[P_BEATS];
            for (int i = 0; i < b; i++) {
                float l, r;
                pp = wrap(pp, ls, L);
                double spd = m->speed[k] + wobble(&m->wob[k], wv, m->speed[k]);
                if (scat) sc_read(&m->sc[k], tp, k, t->buf, ls, le, xf, pp, spd, scbar, beats,
                                  m->str[k] ? &m->st[k] : NULL, vr, &l, &r);
                else if (m->str[k]) st_read(&m->st[k], t->buf, ls, le, xf, pp, m->speed[k], vr, &l, &r);
                else {
                    loop_at(t->buf, ls, le, xf, pp, &l, &r);
                    if (m->xleft[k] > 0) {
                        float ol, orr, wo = (float)m->xleft[k] / CD_FADE;
                        const LoopWin *x = &m->xwin[k];
                        loop_at(t->buf, x->ls, x->le, x->xf, wrap(m->xpos[k], x->ls, x->le - x->xf - x->ls), &ol, &orr);
                        l = l * (1 - wo) + ol * wo; r = r * (1 - wo) + orr * wo;
                        m->xpos[k] += spd; m->xleft[k]--;
                    }
                }
                pp += spd;
                if (pp < ls || pp >= ls + L) m->turn[k] = 1;
                m->gl[k] += (gl - m->gl[k]) * 0.004f; m->gr[k] += (gr - m->gr[k]) * 0.004f;
                m->send[k] += (sd - m->send[k]) * 0.004f; m->vsend[k] += (vs - m->vsend[k]) * 0.004f;
                eq_run(&m->eq[k], &l, &r);
                l = warm_clip(l * m->gl[k], &m->dc[k][0]); r = warm_clip(r * m->gr[k], &m->dc[k][1]);
                if (sk) { sk[2 * i] = l; sk[2 * i + 1] = r; }
                if (!m->mute[k]) {
                    float s = m->send[k], v = m->vsend[k];
                    mx[2 * i] += l * (1 - s); mx[2 * i + 1] += r * (1 - s);
                    snd[2 * i] += l * s; snd[2 * i + 1] += r * s;
                    vb[2 * i] += l * v; vb[2 * i + 1] += r * v;
                }
            }
            m->pos[k] = wrap(pp, ls, L);
        }
        fx_block(&m->fx, fp, m->cyc, snd, b);
        verb_process(&m->verb, fp, vb, b);
        for (int i = 0; i < 2 * b; i++) mx[i] += snd[i] + vb[i];
        if (m->msc.ring) {
            /* the master scatter from bar 1; the bar before bar 1 is the
             * end of the first pass, as it would be going round */
            double ph[BLK]; uint8_t run[BLK];
            for (int i = 0; i < b; i++) { ph[i] = (m->done + done + i) / m->cyc; run[i] = 1; }
            msc_block(&m->msc, fp, (int)m->p[P_BEATS], mx, ph, run, m->cyc, m->msc_f, 0, b);
            m->msc_f += (uint64_t)b;
        }
        glue_block(&m->glue, m->p, mx, b);
        for (int i = 0; i < 2 * b; i++) mx[i] = clampf(mx[i] * m->p[P_MASTER], -1.f, 1.f);
    }
    m->done += n;
}

void eng_mix_end(Mixdown *m) { fx_free(&m->fx); verb_free(&m->verb); free(m->msc.ring); free(m->msc.yring); m->msc.ring = m->msc.yring = NULL; }
