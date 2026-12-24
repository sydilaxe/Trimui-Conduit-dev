/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Conduit audio engine: capture -> four looper tracks -> pan/mix -> master FX -> output. */
#pragma once
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include "verb.h"

#define CD_SR 48000
#define CD_TRACKS 4
#define CD_RING 32768          /* input FIFO frames (power of two) */
/* the input FIFO's lanes, each stereo: the shared input (what's monitored, and what
 * every track records from as before), then one for each track (its own input,
 * multichannel "Per track"; otherwise a copy of the shared one) */
#define CD_LANES (2 + 2 * CD_TRACKS)
#define CD_DLY_MAX (CD_SR * 2) /* 2 s delay line */
#define CD_XFADE (CD_SR / 100) /* loop-seam crossfade: 10 ms */
#define CD_FADE (CD_SR / 200)  /* play / stop / jump fade: 5 ms */
#define CD_PPQ 24              /* MIDI clock ticks per beat */

typedef enum {
    /* per track (Track.p) */
    P_LOOP_START, P_LOOP_END, P_PITCH, P_FINE, P_REVERSE, P_DECAY, P_DECAY_MODE,
    P_VOLUME, P_PAN, P_MUTE, P_FX_SEND, P_VERB_SEND, P_SYNC,
    /* scatter: the loop in slices on the beat, played in a pattern */
    P_SC_MODE, P_SC_DIV, P_SC_AMOUNT, P_SC_GATE, P_SC_BARS, P_SC_VAR,
    P_SC_TRIG, P_SC_HITS, P_SC_STEPS, P_SC_ROT, P_SC_EVOLVE,
    P_SC_ATTACK,               /* ms: a slice that jumps in fades in this long (the old one fades out) */
    P_STRETCH,                 /* pitch as tape (speed and pitch together), or time-stretched (it stays in time) */
    P_EQ_LOW, P_EQ_MID, P_EQ_HIGH,   /* the track's own EQ, dB */
    P_TFILT, P_TRES,           /* ... and filter: one knob, low-pass to the left, high-pass to the right, 0 off */
    /* two moves: what each moves (MV_*, motion.h), its shape, rate and depth (-1..1) */
    P_MV1_TO, P_MV1_SHAPE, P_MV1_RATE, P_MV1_DEPTH, P_MV2_TO, P_MV2_SHAPE, P_MV2_RATE, P_MV2_DEPTH,
    P_TRACK_N,
    /* global (Engine.p) */
    P_MASTER = P_TRACK_N, P_MONITOR,
    /* master FX */
    P_FILT_MODE, P_CUTOFF, P_RESO, P_DRIVE, P_BITS, P_DOWNS,
    P_DLY_SYNC, P_DLY_TIME, P_DLY_FB, P_DLY_MIX, P_PINGPONG,
    P_DLY_TONE, P_DLY_LOWCUT, P_DLY_WOW, P_DLY_WOW_RATE, P_DLY_DRIVE,
    P_GLUE, P_GLUE_ATT, P_GLUE_REL,  /* the glue compressor on the mix of the loops: how much, ms, ms */
    /* the reverb (its own send) */
    P_VERB_TYPE, P_VERB_TIME, P_VERB_LEVEL, P_VERB_PRE, P_VERB_SIZE, P_VERB_DAMP, P_VERB_DIFF,
    P_VERB_WIDTH, P_VERB_LOWCUT, P_VERB_HICUT,
    P_FMV_TO, P_FMV_SHAPE, P_FMV_RATE, P_FMV_DEPTH,   /* the effects' own move (FMV_*) */
    /* IO */
    P_IN_GAIN, P_TRIGGER, P_THRESH, P_AUTOPLAY, P_SAVE_FMT, P_DUB_ALIGN,
    P_IN_CHAN, P_OUT_MONO,     /* which input channels are taken; the output in mono */
    /* the live input through the effects */
    P_IN_FX_SEND, P_IN_VERB_SEND, P_IN_PRINT,
    /* master scatter: the whole mix (after the FX, before the live input),
     * its settings as a track's P_SC_* (same order) */
    P_MSC_MODE, P_MSC_DIV, P_MSC_AMOUNT, P_MSC_GATE, P_MSC_BARS, P_MSC_VAR,
    P_MSC_TRIG, P_MSC_HITS, P_MSC_STEPS, P_MSC_ROT, P_MSC_EVOLVE, P_MSC_ATTACK,
    P_MSC_FB, P_MSC_FREEZE,    /* the master's own: its output fed back, and held */
    /* sync */
    P_CLOCK, P_REC_WAIT, P_BEATS, P_CLOCK_OFS, P_CLOCK_START, P_CLOCK_OUT,
    P_START_OUT,               /* Start / Stop sent with the clock, or the clock alone */
    P_WIFI,                    /* tempo over Wi-Fi: off, auto, lead, follow (wifisync.h) */
    P_IN_DIV, P_OUT_DIV,       /* the clock in / out at a ratio of the tempo (CLKDIV_*) */
    P_TEMPO_ON, P_TEMPO,       /* the bar from a set tempo (BPM), not the first loop */
    P_CLICK, P_CLICK_LVL,      /* metronome (CLICK_*), how loud */
    P_COUNT_IN,                /* bars counted in before a synced take: 0, 1, 2 */
    P_SCENE_WHEN,              /* a scene comes in on the bar (0) or at once (1) */
    P_SCENE_GLIDE,             /* ... and glides in over 0 (it doesn't), 1/2, 1, 2, 4, 8, 16 bars (0-6) */
    P_CAP_BARS,                /* capture: the last 1, 2, 4, 8 bars (0-3) */
    P_AUTOSAVE,                /* the app keeps the session as it goes */
    P_WAIT,                    /* what the buttons switch waits for: nothing (0), the beat, 1, 2, 4 bars (eng_later) */
    /* multichannel (the app routes it, src/route.c; brickio only): on / off,
     * the output layout (RT_OUT_*), the tracks' input (RT_IN_*), and each
     * track's own input (RT_SRC_*: a mono channel or a pair) */
    P_MC, P_MC_OUT, P_MC_IN, P_TRK_IN1, P_TRK_IN2, P_TRK_IN3, P_TRK_IN4,
    P_COUNT
} ParamId;

/* the multichannel settings' values (src/route.h routes them). P_MC_OUT: 1-2 the mix and 3-6 the tracks,
 * each mono; or the tracks on 1-2, 3-4, 5-6, 7-8 and no mix. P_MC_IN: every track records from the
 * shared pair (the pop-up's), or each from its own P_TRK_IN*. P_TRK_IN*: a mono channel 1-8 (0-7) or a
 * pair 1-2 ... 7-8 (8-11) */
enum { MC_OUT_MIX_TRACKS = 0, MC_OUT_STEREO_TRACKS = 1 };
enum { MC_IN_SHARED = 0, MC_IN_PER_TRACK = 1 };
enum { MC_SRC_MONO1 = 0, MC_SRC_PAIR1 = 8, MC_SRC_N = 12 };

enum { CLICK_OFF = 0, CLICK_REC = 1, CLICK_ON = 2 };   /* P_CLICK: never, around a take, always */

typedef enum { ST_IDLE, ST_ARMED, ST_REC } RecState;
enum { SYNC_ON = 0, SYNC_FREE = 1 };       /* P_SYNC */
/* P_CLOCK: the first loop (and Conduit leads), the clock coming in, or
 * either: the clock (or a leading Brick on the USB link) while one comes,
 * else the first loop */
enum { CLOCK_INTERNAL = 0, CLOCK_MIDI = 1, CLOCK_AUTO = 2 };
enum { START_FOLLOW = 0, START_IGNORE = 1 }; /* P_CLOCK_START: the clock's Start / Stop / Continue */
/* P_IN_DIV, P_OUT_DIV: 1/4 1/3 1/2 2/3 x1 3/2 x2 x3 x4 (at 1/2 a clock at 120 runs the loops at 60;
 * out, x2 sends double time) */
enum { CLKDIV_X1 = 4, CLKDIV_N = 9 };
double eng_clkdiv(float v);
/* P_IN_PRINT: takes are the input as it comes (its effects only heard), or
 * the input through its effects (printed into the loop) */
enum { IN_PRINT_DRY = 0, IN_PRINT_WET = 1 };
/* P_IN_CHAN: the input as it comes (a mono device arrives on both sides),
 * both sides summed to the middle, or one side only on both (a guitar in
 * input 1 of a stereo interface) */
enum { IN_CH_STEREO = 0, IN_CH_MONO = 1, IN_CH_LEFT = 2, IN_CH_RIGHT = 3 };
/* P_SC_MODE: what the pattern does to the steps it picks (Chop: only they
 * sound) */
enum { SC_OFF, SC_SHUFFLE, SC_STUTTER, SC_REVERSE, SC_CHOP, SC_SCATTER, SC_GRAIN, SC_N };
/* P_SC_TRIG: which steps it picks: by chance (Amount), or a Euclidean
 * rhythm (Hits spread evenly over Steps, 0: a bar of them, turned by Rotate) */
enum { SC_TRIG_RANDOM, SC_TRIG_EUCLID };
/* P_SC_DIV: the slice (a step) as a note value, from a bar to a 64th, with
 * triplets and dotted ones; P_SC_BARS: the random choices repeat after 1,
 * 2, 4 or 8 bars */
enum { SC_SZ_BAR, SC_SZ_2, SC_SZ_4, SC_SZ_4T, SC_SZ_8D, SC_SZ_8, SC_SZ_8T, SC_SZ_16D, SC_SZ_16, SC_SZ_16T,
       SC_SZ_32, SC_SZ_64, SC_SIZES };

/* a slice fading out after a jump: it plays on from where it was, the way
 * it was going, so the fade starts from exactly what was heard */
#define SC_VOICES 4
typedef struct {
    double pos, vel;           /* where it reads, frames a frame (negative: backwards) */
    float g0;                  /* its level when the jump came (it may have been fading in) */
    int left, len;             /* frames of its fade left, and all of them (0: free) */
} ScFade;

/* Time-stretch: the loop's place in time (pos) and what is heard run at their
 * own speeds. A voice reads the take at the pitch asked for; when it has run
 * too far from pos it is spliced back near it, where the sound fits best
 * (crossfaded). It splices only when it must, so small shifts stay clean. */
typedef struct {
    int on;
    double a, b;               /* the voice, and the one fading out after a splice */
    int left, age;             /* frames of that fade left; since the last splice */
} Stretch;

/* a track's EQ and filter */
typedef struct {
    float v[5];                /* smoothed: low, mid, high (dB), the filter knob, resonance */
    float b[3][5];             /* biquads: b0 b1 b2 a1 a2 */
    float z[3][2][2];
    float a1, a2, a3, k, ic1[2], ic2[2];
    int eq_on, f_on, ready, hot;   /* f_on: -1 low-pass, 1 high-pass */
} TrackEq;

/* a loop window as it plays: [ls, le - xf), its first xf frames blended with the xf after its end */
typedef struct { int ls, le, xf; } LoopWin;

/* a move: Follow's level, and where it is now (-1..1; Follow 0..1) */
typedef struct { float env; volatile float out; } MoveState;

/* the glue compressor (stereo-linked, RMS, soft knee) */
typedef struct { float det, hp, gr, g, gt; int cnt; } Glue;

/* a track's scatter player: where it is in the pattern and what it last read */
typedef struct {
    int active;                /* it played the last frame */
    int step;                  /* slice the playhead is in */
    long pass;                 /* times round the loop */
    double last;               /* where it read the last frame */
    double vel;                /* how it was reading then: frames a frame (negative: backwards) */
    double rp, rv;             /* what was heard: the same, or the time-stretch's voice */
    float att;                 /* the slice's attack, 0..1 (shaped when applied) */
    ScFade fade[SC_VOICES];    /* the slices it jumped from, fading out */
    float env;                 /* the gate */
    /* the last step's decision (it holds for the whole step) and what it was for */
    long cg; int cn, cvalid;
    float ctp[P_SC_EVOLVE - P_SC_MODE + 1];
    int c_hit, c_slice, c_rev, c_rep, c_mute; double c_where;
    int hold;                  /* a move is on Amount: that alone doesn't change a step already playing */
} Scatter;

/* Undo: up to CD_UNDO_LEVELS steps per track, newest last. An overdub keeps a
 * copy of the take as it was before; an erase keeps only the take's length
 * and loop points (the samples stay in the buffer until something is recorded);
 * a take put in whole (multiply, capture, paste) keeps the one it replaced. Undoing
 * exchanges the step's buffer with the track's, so the same step redoes it.
 * Each buffer has room for a whole take (t->cap), used only as far as it's filled. */
#define CD_UNDO_LEVELS 16
#define CD_UNDO_BYTES ((size_t)64 << 20)   /* copies kept per track, at most */
enum { UNDO_DUB = 1, UNDO_ERASE = 2, UNDO_TAKE = 3, UNDO_PASTE = 4 /* the track's settings too */ };
typedef struct {
    int kind, len;
    int synced;                /* the take's place in time */
    double phase0, cyc_rec, cycles;
    float p[P_TRACK_N];        /* the track's settings (UNDO_PASTE puts them all back, the others the loop points) */
    float *data;               /* the take's frames 0..len (stereo); UNDO_ERASE: none */
} UndoLevel;

typedef struct {
    float ic1[2], ic2[2];      /* SVF state */
    float hold[2]; int hold_n; /* sample-rate reducer */
    float *dly;                /* stereo interleaved, CD_DLY_MAX frames */
    int dly_w;
    float dly_time_s;          /* smoothed, in frames */
    float damp[2];
    float hp[2];               /* the repeats' low-cut */
    double wow_ph;             /* the delay's tape wobble */
    float cutoff_s;            /* smoothed cutoff 0..1 */
    float fb_s, mix_s;         /* the delay's feedback and mix as the last block ended (a change is spread over the next) */
} FxState;

/* a loop worn by the head that writes it: what the last frames were before they were written (the highs go by a
 * filter of three frames in a row), and the flake coming off now */
typedef struct {
    struct { int i; float l, r; } was[2];   /* in the loop, and in its end that the start is blended with */
    int at, len; float depth;               /* the flake: this far into it, its length (0: none) */
    uint32_t rnd;
} Wear;

/* a switch pressed, waiting for its beat or bar (P_WAIT) */
enum { LT_PLAY, LT_MUTE, LT_REVERSE, LT_FX, LT_VERB, LT_SCATTER, LT_N };
typedef struct {
    volatile uint32_t on;      /* a bit each */
    volatile float v[LT_N];    /* what it goes to (LT_PLAY: playing or not) */
} Later;

typedef struct {
    float p[P_TRACK_N];        /* written by UI thread, read by audio thread */
    volatile float bend;       /* live pitch bend in semitones (stick / MIDI), not saved */
    volatile float xy;         /* the X/Y mixer's gain 0..1 (1: off), on top of the volume, not saved */

    float *buf;                /* stereo interleaved sample memory */
    int cap;                   /* capacity in frames */
    volatile int len;          /* frames recorded */
    volatile int rec_pos;
    volatile int rec_state;    /* RecState */
    volatile int playing;
    volatile int overdub;
    volatile int cmd;          /* pending UI commands */
    Later later;
    UndoLevel undo[CD_UNDO_LEVELS];   /* UI thread only */
    int undo_n;
    UndoLevel redo[CD_UNDO_LEVELS];   /* steps undone, newest last; a new change drops them */
    int redo_n;
    size_t undo_bytes;         /* both */
    volatile uint32_t edit;    /* a new number (Engine.edit_seq) whenever the take changes, but not as decay fades it */
    volatile int undo_stale;   /* set by the audio thread when a new take overwrites the buffer */
    double pos;                /* playhead (frames) */
    volatile int pos_i;        /* copy for UI */
    volatile unsigned version; /* bumps when buffer content changes */

    /* sync: a synced take's length is a whole number of bars (or 1/2, 1/4 bar)
     * and its playhead follows the transport */
    volatile int synced;       /* this take was recorded in sync */
    double phase0;             /* transport phase (bars) where the take starts */
    volatile double cyc_rec;   /* frames per bar when it was recorded */
    volatile double cycles;    /* its length in bars */
    int arm_sync;              /* ARMED: starts on the next bar line (else on the threshold) */
    double arm_cyc;            /* ... not before this bar (the count-in) */
    int counting;              /* ... it is being counted in, over this many bars */
    int rec_sync, rec_first;   /* REC: quantized take / the first take (sets the bar) */
    double stop_cyc;           /* REC: stop once this many bars are in */
    int stop_len;              /* REC: playable frames once known */

    int last_od;               /* last overdub write index */
    Wear wear;                 /* Decay: Wear, as the write head goes along */
    double od_comp;            /* overdub write offset, fixed when writing starts */
    float play_g;              /* play / stop fade */
    float gl, gr;              /* smoothed output gains (volume, pan, mute) */
    float gs, gv;              /* smoothed FX and reverb sends */
    float dc[2];               /* the soft clipper's DC blocker */
    double xpos; int xleft;    /* jump crossfade: the old playhead, fading out */
    LoopWin win_now, xwin;     /* the window the last frame played in; the old playhead's */
    int snap;                  /* next locked frame jumps without a crossfade */
    int clear_pending;         /* erase once the fade-out ends */
    volatile int decay_armed;  /* Decay: Always may degrade the loop (the UI saved an undo step first) */
    int dubbed;                /* an overdub wrote to it in this block */
    uint32_t wrote;            /* counts every write to it, a fade's (Decay) too, which edit doesn't */
    int writing;               /* the loop was written last frame (overdub or decay) */
    Scatter sc;                /* audio thread */
    Stretch st;
    TrackEq eq;
    MoveState mv[2];
    volatile float win;        /* how far a move has taken the window (mv_put_window) */
    int turn;                  /* the loop came round: it may go on to the next place */
    double wob;                /* tape: how far a move has pulled it ahead of its place (frames) */
    volatile int sc_pos_i;     /* where scatter reads (-1: off), for the UI */
    volatile int sc_step_i;    /* ... the step it's in, and times round the loop */
    volatile long sc_pass_i;
} Track;

/* the transport: bars since the start. Internal: the first synced loop is
 * one bar. MIDI: Beats per bar beats of the incoming MIDI clock. */
typedef struct {
    volatile double cyc;       /* frames per bar (0: none yet) */
    volatile double phase;     /* bars */
    double rate;               /* bars per frame (0 while stopped) */
    volatile int running;
    int bar_edge;              /* the last frame crossed a bar line */
    /* MIDI clock follower (audio thread) */
    long ticks;                /* since Start (-1: Start seen, waiting for the first tick) */
    double tick_t, hist[CD_PPQ * 4];
    int hist_n, hist_w;
    int ext_run, seen_transport, locked;
    double err_avg;
    volatile double bpm;       /* measured MIDI clock tempo (0: none), for the UI */
    /* a leading Brick's position over the USB link (link.h): where its sound
     * was (16ths) at lk_t, its exact tempo, whether it plays; lk_t 0: none */
    double lk_t, lk_pos, lk_bpm;
    int lk_play, lk_wifi;      /* ... and that it came over Wi-Fi (wifisync.h) */
    volatile int following;    /* the transport follows a clock or a Brick now (not the first loop) */
    volatile int linked;       /* ...a leading Brick's positions */
    volatile int wifi;         /* ...over Wi-Fi */
    /* where the sound is, for the clock out (written by the audio thread each
     * block, read by the MIDI thread through snap_seq): the phase (bars) heard
     * at snap_t (seconds), bars per second, beats per bar, running */
    volatile uint32_t snap_seq;
    double snap_t, snap_phase, snap_rate;
    int snap_beats, snap_run, snap_follow;
} Transport;

/* master scatter: the mix as it was, the last 21 s, and its player. The
 * steps it doesn't change play the mix as it is; the ones it changes play
 * from the bar before (or, a repeat, from the start of their own step). */
#define MSC_RING (1 << 20)
typedef struct {
    float *ring;               /* stereo, MSC_RING frames, indexed by frame count: what it cuts up */
    float *yring;              /* ... and what came out (fed back a bar later) */
    Scatter s;
    volatile int pos_ago;      /* frames back it reads now (0: the mix as it is, -1: off), for the UI */
    volatile long g;           /* the step now (since the transport started) */
} MScat;

/* Scenes: the mix as it stands (volumes, pans, mutes, sends, EQ, scatter, the
 * effects), kept to come back to on the bar */
#define CD_SCENES 4
typedef struct { int used; float t[CD_TRACKS][P_TRACK_N], g[P_COUNT]; } Scene;
int eng_scene_param(int id);   /* a setting a scene holds */
/* a scene on its way in: the settings slide over, switches change half way. One that's changed by hand
 * meanwhile is left as it is then */
typedef struct {
    volatile int on;
    volatile float at;         /* 0..1 */
    double bars;
    Scene from, to, last;      /* last: what was written, to tell a change by hand */
    uint8_t tskip[CD_TRACKS][P_TRACK_N], gskip[P_COUNT];
} Glide;

/* Capture: the input is always kept, the last 43 s of what a take would record
 * (and 21 s of each track's own, Per track) */
#define CD_CAP_RING (1 << 21)
#define CD_CAP_RING_T (1 << 20)

#define CD_EVQ 1024
typedef struct { uint8_t msg; double t, pos, bpm; } ClockEv; /* pos, bpm: a link position (msg 0xF0 / 0xF1; over Wi-Fi 0xF2 / 0xF3) */

typedef struct {
    float p[P_COUNT];          /* global params (the per-track ones are in Track.p) */
    Track trk[CD_TRACKS];
    Transport tr;
    volatile int busy;         /* UI holds the buffers (save/bounce): no writes */

    /* input FIFO (capture thread -> output thread), CD_LANES floats a frame */
    float ring[CD_RING * CD_LANES];
    volatile uint32_t ring_w, ring_r;
    double ring_frac;          /* fractional read position (drift follower) */
    float fill_avg;            /* smoothed FIFO fill at callback start */
    int priming;               /* 1: waiting for the FIFO to reach its target fill */
    int margin;                /* FIFO safety margin (frames): grows after an underrun */
    int in_block, lat_frames;  /* capture block size; device latency estimate (frames), set by the app */
    int trk_in;                /* each track records from its own lane (multichannel Per track), not the
                                * shared input; set by the app on the audio thread, before eng_render */

    /* input clock: how many capture frames arrive per output frame, measured.
     * A device that runs at another rate than the driver says (48 kHz sent
     * as 44.1 kHz is 1.5 semitones) is read at its real rate, so takes keep
     * their pitch. */
    double in_ratio;           /* 1.0: input and output agree */
    uint64_t out_total;        /* output frames rendered */
    uint64_t rm_o0, rm_ol;     /* measuring: anchor and window start (output frames) */
    uint32_t rm_w0, rm_wl;     /* ... and the input frames written then */
    int rm_state, rm_bad;      /* 0: warming up after (re)start, 1: measuring */
    volatile int in_restart;   /* set by the app when it (re)opens the capture device */

    /* MIDI clock events (MIDI thread -> output thread) */
    ClockEv evq[CD_EVQ];
    volatile uint32_t ev_w, ev_r;
    double (*now)(void);       /* seconds, monotonic (tests replace it) */

    float mon_g;               /* input monitor gain */
    volatile uint32_t underruns, overruns;
    volatile float in_peak, out_peak;
    FxState fx;
    Verb verb;
    Glue glue;
    float clk_ph; int clk_n; long clk_beat; float clk_hz;   /* the metronome (clk_n: frames into a click, -1: none) */
    Scene scene[CD_SCENES];    /* written by the UI [lock] */
    volatile int scene_req, scene_cur;   /* waiting for the bar; the one last brought in (-1: none) */
    Later later;               /* the master's (LT_SCATTER) */
    double lt_was, lt_u;       /* where the last block began, and the wait then (bars) */
    Glide glide;
    MoveState fmv;             /* the effects' move */
    float in_lev[CD_TRACKS + 1];   /* the last block's input, each track's (Per track) and the shared one, for Follow */
    float *cap_ring, *cap_trk; /* what came in, by frame count (out_total) */
    uint64_t cap_run0;         /* the bar has run on evenly since this frame */
    double cap_cyc;            /* ... at this length */
    int cap_comp;              /* frames from a sound being heard to what's played to it coming in */
    volatile uint32_t edit_seq;
    pthread_mutex_t buf_mx;    /* held while a track's buffer is exchanged, and by whoever reads one from
                                * another thread than the UI's (the session saver) */
    float *dead[160]; int ndead;   /* buffers to free outside the audio lock (eng_ui_tick) */
    /* the live input's sends: smoothed FX and reverb send, and its own FX
     * and reverb (the same settings) for when they're printed into takes */
    float in_gs, in_gv;
    int in_print;              /* the print mode the input chain last ran in */
    FxState fx_in;
    Verb verb_in;
    MScat msc;
} Engine;

int  eng_init(Engine *e, int max_seconds);   /* per track */
void eng_free(Engine *e);
void eng_default_params(float *p);
void eng_default_track(float *tp);
void eng_reset_fx_params(float *p);
void eng_default_verb(float *p);

/* capture callback side: stereo (the shared input; the tracks' lanes get a copy) */
void eng_push_input(Engine *e, const float *in, int frames);
/* ... or every lane: CD_LANES floats a frame (shared L R, track 1 L R, ... track 4 L R) */
void eng_push_lanes(Engine *e, const float *lanes, int frames);
/* output callback side: the mix, stereo */
void eng_render(Engine *e, float *out, int frames);
/* ... and, when trk isn't NULL, each track on its own (CD_TRACKS stereo pairs a frame: track 1 L R,
 * track 2 L R, ...): after its volume, pan, mute and fades, before the FX and reverb sends take their
 * part, times Master, rounded off as the mix is. The mix is the same either way */
void eng_render_mc(Engine *e, float *out, float *trk, int frames);
/* MIDI thread: a real-time message (0xF8 clock, 0xFA start, 0xFB continue,
 * 0xFC stop) that arrived at time t (seconds, on e->now's clock) */
void eng_midi_clock(Engine *e, uint8_t msg, double t);
double eng_clock(void);        /* the monotonic clock (seconds) MIDI times are on */
/* MIDI thread: a leading Brick's position over the USB link (link.h): where
 * its sound was at time t (16ths since its start), its exact tempo, whether
 * it plays. One producer at a time with eng_midi_clock. */
void eng_link_pos(Engine *e, double pos16, double bpm, int playing, double t);
/* the same from a leader over Wi-Fi, which is followed whatever P_CLOCK says */
void eng_wifi_pos(Engine *e, double pos16, double bpm, int playing, double t);
/* MIDI thread: where the sound is at time t (16ths since the transport
 * started), the tempo, and whether it runs and follows something else;
 * 0 until the audio has run */
int eng_heard(Engine *e, double t, double *pos16, double *bpm, int *running, int *following);

/* UI-side actions on track t. Those marked [lock] must be called with the
 * output device locked (or before audio starts). */
void eng_rec_button(Engine *e, int t);    /* idle->rec/armed, rec->stop (on the bar when synced) */
void eng_play_toggle(Engine *e, int t);
/* track k's switch (LT_*; LT_PLAY's v is its own, the other of what it does now; LT_SCATTER of CD_TRACKS: the master's) to v on the beat or bar Buttons wait says. 0: there is
 * nothing to wait for, do it now; 1: it waits; 2: it was waiting, and is called off */
int eng_later(Engine *e, int k, int what, float v);
void eng_later_drop(Engine *e, int k, int id);   /* the setting was changed another way meanwhile */
double eng_wait_bars(const float *p);            /* Buttons wait, in bars (0: off) */
void eng_overdub_toggle(Engine *e, int t);/* turning it on saves an undo step */
void eng_erase(Engine *e, int t);         /* stop (with a fade) and empty the track; undoable */
void eng_clear(Engine *e, int t);         /* [lock] */
int  eng_undo(Engine *e, int t);          /* [lock] 0: nothing to undo, UNDO_DUB or UNDO_ERASE */
int  eng_undo_count(Engine *e, int t);    /* undo steps available */
int  eng_redo(Engine *e, int t);          /* [lock] what eng_undo took back, again: its kind, 0 when there's nothing */
int  eng_redo_count(Engine *e, int t);

/* A take made aside, then put into a track in one go: making it is slow and
 * needs no lock (the track plays on), eng_take_put is quick. */
typedef struct {
    float *buf; int len, synced;
    double phase0, cyc_rec, cycles;
    float ls, le;              /* the window */
    double shift;              /* cont: the same sound, this many frames earlier in the buffer */
    int cont, playing, has_p, from;   /* from: a copy of that track (it plays where that one does), -1: none */
    float p[P_TRACK_N];        /* has_p: the track's settings with it */
} Take;
int  eng_take_double(Engine *e, int t, Take *k);   /* t's loop twice over: 1, 0: nothing there, -1: too long, -2: too short */
int  eng_take_copy(Engine *e, int from, Take *k);  /* 1, 0: nothing there */
int  eng_take_new(const Engine *e, Take *k);       /* an empty one, room for the longest take: 1, 0: out of memory */
void eng_take_put(Engine *e, int t, Take *k);      /* [lock] undoable; k's buffer is the track's now */
void eng_take_drop(Take *k);
void eng_forget(Engine *e, int t);                 /* [lock] the track's undo and redo steps gone */
void eng_set_bar(Engine *e, double cyc);           /* [lock] a bar of cyc frames, from its start (not when another clock leads) */
int  eng_swap(Engine *e, int a, int b);            /* [lock] everything in two tracks, undo steps too; 0: one is recording */

/* Capture: decide what to take [lock]: the last bars (up to bars, fewer when
 * there isn't that much) up to the bar line nearest the press, or, with no
 * bar yet, the last thing played. 0: not enough yet. It can end a moment from
 * now: when eng_capture_ready, eng_capture_take makes the take (no lock). */
typedef struct { int trk, bars; double b1, cyc; uint64_t start, end; } CapReq;
int  eng_capture_ask(Engine *e, int t, int bars, CapReq *r);
int  eng_capture_ready(const Engine *e, const CapReq *r);
int  eng_capture_take(Engine *e, const CapReq *r, Take *k);   /* 1, 0: silence (or out of memory) */

void eng_scene_store(Engine *e, int i);            /* [lock] */
void eng_scene_clear(Engine *e, int i);            /* [lock] */
int  eng_scene_recall(Engine *e, int i);           /* on the bar, or at once (Scenes change); 0: it's empty */
double eng_glide_bars(const float *p);              /* how long a scene takes to glide in (0: it doesn't) */
void eng_reset_track_tone(float *tp);              /* the EQ and filter flat */
float eng_tfilt_hz(float knob);                    /* the track filter's cutoff */
int eng_bar_used(const Engine *e);                 /* something is on the bar: a clock, a set tempo or a synced loop (not just one erased since) */
double eng_tempo_bar(const float *p);              /* the set tempo's bar in frames, 0: none set */
double eng_time_rate(const float *tp, float bend); /* how fast a track runs for its pitch: 1 when stretched */
void eng_ui_tick(Engine *e);              /* call often from the UI: saves an undo step before Decay: Always starts */
void eng_set_buffer(Engine *e, int t, const float *st, int frames); /* [lock] */

/* the playable loop of track t is [ls, le) (the 10 ms seam crossfade is
 * already taken off le) */
void eng_loop_range(const Engine *e, int t, int *ls, int *le);
void eng_play_range(const Engine *e, int t, int *ls, int *le);   /* ... where a move has it now */
double eng_rate(const float *tp, float bend);
/* scatter: the steps in a loop window L frames long (bar: the take's frames
 * per bar, 0 if it has none: the window is a bar), the steps in a bar, the
 * Euclidean cycle, and what the pattern does at step index g (passes *
 * steps + step): picked or not, which slice (or for Grain where, 0..1),
 * backwards, how many repeats, muted */
int  sc_steps(const float *tp, int L, double bar, int beats);
int  sc_bar_steps(const float *tp, int beats);      /* rounded */
double sc_bar_stepsf(const float *tp, int beats);   /* exact: a dotted 8th is 5 1/3 a bar of 4 */
int  sc_cycle(const float *tp, int beats);
void sc_decide(const float *tp, int track, long g, int st, int nsteps, int beats,
               int *hit, int *slice, double *where, int *rev, int *rep, int *mute);
/* the master scatter's settings from the global params, as a track's (tp[P_SC_*]) */
void msc_params(const float *p, float *tp);
/* [lock] the master scatter's output as heard: the last whole patterns (up
 * to max_frames, at most 8 bars) up to the last bar line, into st; frames,
 * 0 if there's no bar or not that much yet */
int  eng_msc_capture(Engine *e, float *st, int max_frames);
#define MSC_TRACK CD_TRACKS    /* its "track" number in sc_decide */
int  eng_track_synced(const Engine *e, int t);   /* plays in sync now */

/* Offline mixdown from bar 1: the mix (through the master FX) and each
 * track (volume and pan, no FX), so the files line up in a DAW. The length
 * is what all synced tracks repeat in (or the longest free one), at most
 * max_frames. The UI sets e->busy around it. */
typedef struct {
    int frames, done;
    float p[P_COUNT], tp[CD_TRACKS][P_TRACK_N];
    double pos[CD_TRACKS], speed[CD_TRACKS], cyc;
    double vr[CD_TRACKS]; int str[CD_TRACKS];   /* time-stretch: the voice's speed; on */
    Stretch st[CD_TRACKS]; TrackEq eq[CD_TRACKS]; Glue glue;
    int on[CD_TRACKS], ls[CD_TRACKS], le[CD_TRACKS], xf[CD_TRACKS];
    float gl[CD_TRACKS], gr[CD_TRACKS], mute[CD_TRACKS], send[CD_TRACKS], vsend[CD_TRACKS], dc[CD_TRACKS][2];
    Scatter sc[CD_TRACKS];
    /* the moves; what they do to the pitch (as live: Track.wob, .win, .turn), and the jump to a moved window */
    MoveState mv[CD_TRACKS][2], fmv;
    LoopWin xwin[CD_TRACKS];
    double wob[CD_TRACKS], xpos[CD_TRACKS]; int xleft[CD_TRACKS], turn[CD_TRACKS]; float win[CD_TRACKS], xy[CD_TRACKS];
    MScat msc;                 /* ring only while master scatter is on */
    uint64_t msc_f;            /* frames through it, the thrown-away first pass included */
    FxState fx;
    Verb verb;
} Mixdown;
int  eng_mix_begin(Engine *e, Mixdown *m, int max_frames);  /* frames, 0 if there's nothing */
void eng_mix_render(Engine *e, Mixdown *m, float *mix, float *stems[CD_TRACKS], int n);
void eng_mix_end(Mixdown *m);
int  eng_track_has(const Engine *e, int t);

/* FX building blocks (exposed for tests) */
int  fx_init(FxState *f);
void fx_free(FxState *f);
void fx_reset(FxState *f, const float *p);
/* process n stereo frames in place; bar = frames per bar (tempo-synced
 * delay), 0 if unknown */
void fx_block(FxState *f, const float *p, double bar, float *st, int n);
