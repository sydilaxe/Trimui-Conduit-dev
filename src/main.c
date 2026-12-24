/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Conduit — four-track USB audio looper / sampler for TrimUI Brick & Brick Pro.
 * SDL2 only (audio, video, input); built for MustardOS.
 */
#include <SDL2/SDL.h>
#include "dsp.h"
#include "motion.h"
#include "wav.h"
#include "session.h"
#include "clockmidi.h"
#include "wifisync.h"
#include "font_data.h"
#include "https.h"
#include "update.h"
#include "applog.h"
#include "usbaudio.h"   /* lib/brickio: the TrimUI apps' shared USB audio */
#include "uapanel.h"    /* lib/brickio: the audio pop-up every app shares (hold MENU) */
#include "padnav.h"     /* lib/brickio: the controls every app shares (here: the pace of held buttons, L2 fine) */
#include "namepop.h"    /* lib/brickio: the name pop-up (name a save, and the folder it goes in) */
#include "samplefs.h"   /* lib/brickio: sample names, folders and listing, the same in every app */
#include "route.h"      /* the routing page (lib/brickio uaroute): brickio's channels to and from the engine's lanes */
#include "safefile.h"   /* lib/brickio: a file saved whole or not at all */
#include "plat.h"       /* lib/brickio: the firmware (MustardOS or NextUI) and its board */

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <pthread.h>
#include <unistd.h>

#define SW 1024
#define SH 768
/* the version: the default for plain builds; releases are built with VERSION=<tag> (see the Makefile) */
#ifndef CONDUIT_VERSION
#define CONDUIT_VERSION "1.7"
#endif
#define MAX_SECONDS 120
#define MAX_DEVS 32
#define MAX_FILES 512
#define LANE_X 100
#define LANE_Y 58
#define LANE_W 908
#define LANE_H (G.screen ? LANE_H_SEQ : LANE_H_LOOP)
#define LANE_H_LOOP 158  /* the loop screen's lanes: the four of them fill it */
#define LANE_H_SEQ 140   /* the SEQ screen's, with the mix-scatter strip under them */
#define MSEQ_H 66   /* that strip */
/* a settings pop-up, over the lanes */
#define POP_X 20
#define POP_Y 54           /* under the header, down to the footer: big controls */
#define POP_W (SW - 40)
#define POP_H (722 - POP_Y)
#define TAB_Y (POP_Y + 6)      /* its pages' tabs */
#define TAB_H 36
#define PAGE_Y (TAB_Y + TAB_H + 8)   /* ... and under them, the page */
#define LIST_Y (PAGE_Y + 32)   /* MIDI and FILES: a list, under its title */
#define LIST_RH 42
#define LIST_ROWS ((POP_Y + POP_H - 6 - LIST_Y) / LIST_RH)
#define FILE_FIX 3       /* the SAVE / FILES pop-up's first rows: save the mix + tracks, the track, the session */
#define FILE_ACT (FILE_FIX + G.nsess)   /* ... then the sessions, then the WAVs */
#define MAX_SESS 64
#define LANE_STEP (LANE_H + 4)

/* ------------------------------------------------------------ params */

enum { K_PCT, K_LOOPPOS, K_ST, K_CENTS, K_ENUM, K_DB, K_MS, K_INT, K_GAIN, K_DECAY, K_PAN, K_SEND, K_SEC, K_HZ, K_BPM, K_TFILT };
typedef struct {
    const char *name; float min, max, step, coarse; int kind; const char *const *labels;
} ParamDesc;

static const char *const L_ONOFF[] = { "Off", "On" };
static const char *const L_FILT[] = { "Off", "Low-pass", "High-pass", "Band-pass" };
static const char *const L_DSYNC[] = { "Free (ms)", "1/16 bar", "1/8 bar", "1/4 bar", "1/3 bar", "1/2 bar", "1 bar" };
static const char *const L_TRIG[] = { "Instant", "Threshold" };
static const char *const L_FMT[] = { "16-bit PCM", "32-bit float" };
static const char *const L_DECAY[] = { "While overdubbing", "Always (loop fades)", "Always (loop wears like tape)" };
static const char *const L_LEN[] = { "Synced (whole bars)", "Free" };
static const char *const L_VERB[] = { "Bloom 1  exact MidiVerb II #45", "Bloom 2  exact MidiVerb II #49",
                                      "Bloom 1  adjustable", "Bloom 2  adjustable (+85 ms)" };
static const char *const L_CLOCK[] = { "Internal (first loop = 1 bar)", "MIDI clock (USB)", "Auto (follow a clock when one comes)" };
static const char *const L_START[] = { "Follow", "Ignore (the clock only)" };
static const char *const L_CLKDIV[] = { "1/4", "1/3", "1/2", "2/3", "x1", "3/2", "x2", "x3", "x4" };
static const char *const L_SCAT[] = { "Off", "Shuffle", "Stutter", "Reverse", "Chop (only the picked steps sound)",
                                      "Scatter (all of them)", "Grain" };
static const char *const L_SCTRIG[] = { "Random (Amount)", "Euclidean (Hits, Steps, Rotate)" };
static const char *const L_SCDIV[SC_SIZES] = { "1 bar", "1/2", "1/4 (a beat)", "1/4 triplet", "1/8 dotted", "1/8",
                                               "1/8 triplet", "1/16 dotted", "1/16", "1/16 triplet", "1/32", "1/64" };
static const char *const L_SCDIV_SHORT[SC_SIZES] = { "1 bar", "1/2", "1/4", "1/4T", "1/8.", "1/8", "1/8T", "1/16.", "1/16", "1/16T", "1/32", "1/64" };
static const char *const L_SCBARS[] = { "1 bar", "2 bars", "4 bars", "8 bars" };
static const char *const L_PRINT[] = { "Dry (FX heard only)", "With the live FX" };
static const char *const L_INCH[] = { "Stereo (as it comes)", "Mono (L+R summed)", "Left only", "Right only" };
static const char *const L_OUTCH[] = { "Stereo", "Mono" };
static const char *const L_TEMPO[] = { "First loop sets the bar", "Set tempo" };
static const char *const L_CLICK[] = { "Off", "While recording", "Always" };
static const char *const L_COUNT[] = { "Off", "1 bar", "2 bars" };
static const char *const L_WIFI[] = { "Off", "Auto (follow a leader, else lead)", "Lead", "Follow" };
static const char *const L_WAIT[] = { "At once", "For the beat", "For the bar", "For 2 bars", "For 4 bars" };
static const char *const L_WHEN[] = { "On the next bar", "At once" };
static const char *const L_GLIDE[] = { "Off (all at once)", "Over 1/2 bar", "Over 1 bar", "Over 2 bars", "Over 4 bars", "Over 8 bars", "Over 16 bars" };
static const char *const L_MVTO[MV_TARGETS] = { "Nothing", "Volume", "Pan", "Pitch", "Window", "Track filter", "Resonance", "EQ low", "EQ mid", "EQ high",
                                                "FX send", "Reverb send", "Scatter amount", "Scatter gate" };
static const char *const L_FMVTO[FMV_TARGETS] = { "Nothing", "Cutoff", "Resonance", "Downsample", "Delay time", "Delay feedback", "Delay mix", "Reverb level", "Master scatter" };
static const char *const L_MVSHAPE[MV_SHAPES] = { "Sine", "Triangle", "Rise", "Fall", "Square", "Random", "Drift", "Pattern", "Follow the input" };
static const char *const L_MVRATE[MV_RATES] = { "16 bars", "8 bars", "4 bars", "2 bars", "1 bar", "1/2 bar", "1/4 bar", "1/8 bar", "1/16 bar",
                                                "0.02 Hz", "0.05 Hz", "0.1 Hz", "0.2 Hz", "0.5 Hz", "1 Hz", "2 Hz", "4 Hz", "8 Hz" };
static const char *const L_CAPB[] = { "1 bar", "2 bars", "4 bars", "8 bars" };
static const char *const L_STRETCH[] = { "Tape (pitch and speed together)", "Time-stretch (stays in time)" };
static const char *const L_AUTOSAVE[] = { "Off", "On (LAST in FILES)", "On, reopened at the next start" };
static const char *const L_MCOUT[] = { "Mix + tracks (1-2 the mix, 3-6 tracks 1-4)", "Stereo tracks (1-2, 3-4, 5-6, 7-8, no mix)" };
static const char *const L_MCIN[] = { "Shared (1-2, or the pop-up's pair)", "Per track (each its own input)" };
static const char *const L_TRKIN[MC_SRC_N] = { "1 (mono)", "2 (mono)", "3 (mono)", "4 (mono)", "5 (mono)", "6 (mono)",
                                               "7 (mono)", "8 (mono)", "1-2", "3-4", "5-6", "7-8" };

static const ParamDesc PD[P_COUNT] = {
    [P_LOOP_START] = { "Window start", 0, 1, 0.002f, 0.02f, K_LOOPPOS, 0 },
    [P_LOOP_END]   = { "Window end",   0, 1, 0.002f, 0.02f, K_LOOPPOS, 0 },
    [P_PITCH]      = { "Pitch",    -24, 24, 1, 12, K_ST, 0 },
    [P_FINE]       = { "Fine tune", -100, 100, 5, 25, K_CENTS, 0 },
    [P_REVERSE]    = { "Reverse", 0, 1, 1, 1, K_ENUM, L_ONOFF },
    [P_DECAY]      = { "Loop decay", 0, 0.5f, 0.005f, 0.05f, K_DECAY, 0 },
    [P_DECAY_MODE] = { "Decay", 0, 2, 1, 1, K_ENUM, L_DECAY },
    [P_VOLUME]     = { "Volume", 0, 1.5f, 0.05f, 0.25f, K_PCT, 0 },
    [P_PAN]        = { "Pan", -1, 1, 0.05f, 0.25f, K_PAN, 0 },
    [P_MUTE]       = { "Mute", 0, 1, 1, 1, K_ENUM, L_ONOFF },
    [P_FX_SEND]    = { "FX send", 0, 1, 0.05f, 0.25f, K_SEND, 0 },
    [P_VERB_SEND]  = { "Reverb send", 0, 1, 0.05f, 0.25f, K_PCT, 0 },
    [P_SYNC]       = { "Length", 0, 1, 1, 1, K_ENUM, L_LEN },
    [P_SC_MODE]    = { "Scatter", 0, SC_N - 1, 1, 1, K_ENUM, L_SCAT },
    [P_SC_DIV]     = { "Slice size", 0, SC_SIZES - 1, 1, 1, K_ENUM, L_SCDIV },
    [P_SC_AMOUNT]  = { "Amount", 0, 1, 0.05f, 0.25f, K_PCT, 0 },
    [P_SC_GATE]    = { "Gate", 0.05f, 1, 0.05f, 0.25f, K_PCT, 0 },
    [P_SC_BARS]    = { "Pattern length", 0, 3, 1, 1, K_ENUM, L_SCBARS },
    [P_SC_VAR]     = { "Variation", 0, 999, 1, 10, K_INT, 0 },
    [P_SC_TRIG]    = { "Steps picked", 0, 1, 1, 1, K_ENUM, L_SCTRIG },
    [P_SC_HITS]    = { "Hits", 0, 64, 1, 4, K_INT, 0 },
    [P_SC_STEPS]   = { "Steps", 0, 64, 1, 4, K_INT, 0 },
    [P_SC_ROT]     = { "Rotate", 0, 63, 1, 4, K_INT, 0 },
    [P_SC_EVOLVE]  = { "Evolve", 0, 1, 0.05f, 0.25f, K_PCT, 0 },
    [P_SC_ATTACK]  = { "Slice attack", 1, 100, 1, 10, K_MS, 0 },
    [P_STRETCH]    = { "Pitch by", 0, 1, 1, 1, K_ENUM, L_STRETCH },
    [P_EQ_LOW]     = { "EQ low",  -18, 18, 1, 6, K_GAIN, 0 },
    [P_EQ_MID]     = { "EQ mid",  -18, 18, 1, 6, K_GAIN, 0 },
    [P_EQ_HIGH]    = { "EQ high", -18, 18, 1, 6, K_GAIN, 0 },
    [P_TFILT]      = { "Track filter", -1, 1, 0.02f, 0.2f, K_TFILT, 0 },
    [P_TRES]       = { "Filter resonance", 0, 0.97f, 0.05f, 0.2f, K_PCT, 0 },
    [P_GLUE]       = { "Glue", 0, 1, 0.05f, 0.25f, K_PCT, 0 },
    [P_GLUE_ATT]   = { "Glue attack", 1, 50, 1, 10, K_MS, 0 },
    [P_GLUE_REL]   = { "Glue release", 50, 1500, 25, 200, K_MS, 0 },
    [P_TEMPO_ON]   = { "Bar from", 0, 1, 1, 1, K_ENUM, L_TEMPO },
    [P_TEMPO]      = { "Set tempo", 20, 300, 1, 10, K_BPM, 0 },
    [P_CLICK]      = { "Metronome", 0, 2, 1, 1, K_ENUM, L_CLICK },
    [P_CLICK_LVL]  = { "Click level", 0, 1, 0.05f, 0.25f, K_PCT, 0 },
    [P_COUNT_IN]   = { "Count-in", 0, 2, 1, 1, K_ENUM, L_COUNT },
    [P_SCENE_WHEN] = { "Scenes change", 0, 1, 1, 1, K_ENUM, L_WHEN },
    [P_SCENE_GLIDE] = { "Scenes glide", 0, 6, 1, 1, K_ENUM, L_GLIDE },
    [P_MV1_TO]     = { "Move 1", 0, MV_TARGETS - 1, 1, 1, K_ENUM, L_MVTO },
    [P_MV1_SHAPE]  = { "Move 1 shape", 0, MV_SHAPES - 1, 1, 1, K_ENUM, L_MVSHAPE },
    [P_MV1_RATE]   = { "Move 1 rate", 0, MV_RATES - 1, 1, 1, K_ENUM, L_MVRATE },
    [P_MV1_DEPTH]  = { "Move 1 depth", -1, 1, 0.05f, 0.25f, K_PCT, 0 },
    [P_MV2_TO]     = { "Move 2", 0, MV_TARGETS - 1, 1, 1, K_ENUM, L_MVTO },
    [P_MV2_SHAPE]  = { "Move 2 shape", 0, MV_SHAPES - 1, 1, 1, K_ENUM, L_MVSHAPE },
    [P_MV2_RATE]   = { "Move 2 rate", 0, MV_RATES - 1, 1, 1, K_ENUM, L_MVRATE },
    [P_MV2_DEPTH]  = { "Move 2 depth", -1, 1, 0.05f, 0.25f, K_PCT, 0 },
    [P_FMV_TO]     = { "Effects move", 0, FMV_TARGETS - 1, 1, 1, K_ENUM, L_FMVTO },
    [P_FMV_SHAPE]  = { "Effects move shape", 0, MV_SHAPES - 1, 1, 1, K_ENUM, L_MVSHAPE },
    [P_FMV_RATE]   = { "Effects move rate", 0, MV_RATES - 1, 1, 1, K_ENUM, L_MVRATE },
    [P_FMV_DEPTH]  = { "Effects move depth", -1, 1, 0.05f, 0.25f, K_PCT, 0 },
    [P_CAP_BARS]   = { "Capture takes", 0, 3, 1, 1, K_ENUM, L_CAPB },
    [P_AUTOSAVE]   = { "Autosave", 0, 2, 1, 1, K_ENUM, L_AUTOSAVE },
    [P_MASTER]     = { "Master volume", 0, 1.5f, 0.05f, 0.25f, K_PCT, 0 },
    [P_MONITOR]    = { "Input monitor", 0, 1, 0.05f, 0.25f, K_PCT, 0 },
    [P_FILT_MODE]  = { "Filter", 0, 3, 1, 1, K_ENUM, L_FILT },
    [P_CUTOFF]     = { "Cutoff", 0, 1, 0.01f, 0.1f, K_PCT, 0 },
    [P_RESO]       = { "Resonance", 0, 0.97f, 0.03f, 0.15f, K_PCT, 0 },
    [P_DRIVE]      = { "Drive", 0, 1, 0.05f, 0.2f, K_PCT, 0 },
    [P_BITS]       = { "Bit depth", 1, 16, 1, 4, K_INT, 0 },
    [P_DOWNS]      = { "Downsample", 1, 32, 1, 4, K_INT, 0 },
    [P_DLY_SYNC]   = { "Delay sync", 0, 6, 1, 1, K_ENUM, L_DSYNC },
    [P_DLY_TIME]   = { "Delay time", 10, 1900, 10, 100, K_MS, 0 },
    [P_DLY_FB]     = { "Delay feedback", 0, 0.95f, 0.05f, 0.2f, K_PCT, 0 },
    [P_DLY_MIX]    = { "Delay mix", 0, 1, 0.05f, 0.25f, K_PCT, 0 },
    [P_PINGPONG]   = { "Ping-pong", 0, 1, 1, 1, K_ENUM, L_ONOFF },
    [P_DLY_TONE]   = { "Delay tone", 0, 1, 0.05f, 0.2f, K_PCT, 0 },
    [P_DLY_LOWCUT] = { "Delay low-cut", 20, 2000, 10, 100, K_HZ, 0 },
    [P_DLY_WOW]    = { "Delay wow", 0, 1, 0.05f, 0.2f, K_PCT, 0 },
    [P_DLY_WOW_RATE] = { "Wow rate", 0.05f, 10, 0.05f, 0.5f, K_HZ, 0 },
    [P_DLY_DRIVE]  = { "Delay saturation", 0, 1, 0.05f, 0.2f, K_PCT, 0 },
    [P_VERB_TYPE]  = { "Reverb", 0, 3, 1, 1, K_ENUM, L_VERB },
    [P_VERB_TIME]  = { "Reverb time", 1, 30, 0.5f, 2, K_SEC, 0 },
    [P_VERB_LEVEL] = { "Reverb level", 0, 1.5f, 0.05f, 0.25f, K_PCT, 0 },
    [P_VERB_PRE]   = { "Pre-delay", 0, 500, 5, 50, K_MS, 0 },
    [P_VERB_SIZE]  = { "Size", 0.5f, 1.5f, 0.05f, 0.25f, K_PCT, 0 },
    [P_VERB_DAMP]  = { "Damping", 0, 1, 0.05f, 0.25f, K_PCT, 0 },
    [P_VERB_DIFF]  = { "Diffusion", 0, 1, 0.05f, 0.25f, K_PCT, 0 },
    [P_VERB_WIDTH] = { "Width", 0, 1.5f, 0.05f, 0.25f, K_PCT, 0 },
    [P_VERB_LOWCUT] = { "Reverb low-cut", 20, 1000, 10, 100, K_HZ, 0 },
    [P_VERB_HICUT] = { "Reverb high-cut", 1000, 16000, 250, 2000, K_HZ, 0 },
    [P_IN_GAIN]    = { "Input gain", -12, 24, 1, 6, K_GAIN, 0 },
    [P_TRIGGER]    = { "Rec trigger", 0, 1, 1, 1, K_ENUM, L_TRIG },
    [P_THRESH]     = { "Threshold", -60, -6, 1, 6, K_DB, 0 },
    [P_AUTOPLAY]   = { "Loop after rec", 0, 1, 1, 1, K_ENUM, L_ONOFF },
    [P_SAVE_FMT]   = { "Save format", 0, 1, 1, 1, K_ENUM, L_FMT },
    [P_DUB_ALIGN]  = { "Dub align", -60, 120, 1, 10, K_MS, 0 },
    [P_IN_CHAN]    = { "Input channels", 0, 3, 1, 1, K_ENUM, L_INCH },
    [P_OUT_MONO]   = { "Output channels", 0, 1, 1, 1, K_ENUM, L_OUTCH },
    [P_IN_FX_SEND] = { "Live FX send", 0, 1, 0.05f, 0.25f, K_SEND, 0 },
    [P_IN_VERB_SEND] = { "Live reverb send", 0, 1, 0.05f, 0.25f, K_PCT, 0 },
    [P_IN_PRINT]   = { "Record live input", 0, 1, 1, 1, K_ENUM, L_PRINT },
    [P_MSC_MODE]   = { "Master scatter", 0, SC_N - 1, 1, 1, K_ENUM, L_SCAT },
    [P_MSC_DIV]    = { "Master slice size", 0, SC_SIZES - 1, 1, 1, K_ENUM, L_SCDIV },
    [P_MSC_AMOUNT] = { "Master amount", 0, 1, 0.05f, 0.25f, K_PCT, 0 },
    [P_MSC_GATE]   = { "Master gate", 0.05f, 1, 0.05f, 0.25f, K_PCT, 0 },
    [P_MSC_BARS]   = { "Master pattern len", 0, 3, 1, 1, K_ENUM, L_SCBARS },
    [P_MSC_VAR]    = { "Master variation", 0, 999, 1, 10, K_INT, 0 },
    [P_MSC_TRIG]   = { "Master steps picked", 0, 1, 1, 1, K_ENUM, L_SCTRIG },
    [P_MSC_HITS]   = { "Master hits", 0, 64, 1, 4, K_INT, 0 },
    [P_MSC_STEPS]  = { "Master steps", 0, 64, 1, 4, K_INT, 0 },
    [P_MSC_ROT]    = { "Master rotate", 0, 63, 1, 4, K_INT, 0 },
    [P_MSC_EVOLVE] = { "Master evolve", 0, 1, 0.05f, 0.25f, K_PCT, 0 },
    [P_MSC_ATTACK] = { "Master slice attack", 1, 100, 1, 10, K_MS, 0 },
    [P_MSC_FB]     = { "Master feedback", 0, 0.95f, 0.05f, 0.25f, K_PCT, 0 },
    [P_MSC_FREEZE] = { "Master freeze", 0, 1, 1, 1, K_ENUM, L_ONOFF },
    [P_CLOCK]      = { "Sync to", 0, 2, 1, 1, K_ENUM, L_CLOCK },
    [P_WAIT]       = { "Buttons wait", 0, 4, 1, 1, K_ENUM, L_WAIT },
    [P_WIFI]       = { "Wi-Fi sync", 0, 3, 1, 1, K_ENUM, L_WIFI },
    [P_REC_WAIT]   = { "Rec waits for bar", 0, 1, 1, 1, K_ENUM, L_ONOFF },
    [P_BEATS]      = { "Beats per bar", 1, 16, 1, 4, K_INT, 0 },
    [P_CLOCK_OFS]  = { "Clock offset", -100, 100, 1, 10, K_MS, 0 },
    [P_CLOCK_START] = { "MIDI Start/Stop", 0, 1, 1, 1, K_ENUM, L_START },
    [P_CLOCK_OUT]  = { "Send MIDI clock", 0, 1, 1, 1, K_ENUM, L_ONOFF },
    [P_START_OUT]  = { "Send Start/Stop", 0, 1, 1, 1, K_ENUM, L_ONOFF },
    [P_IN_DIV]     = { "Clock in ratio", 0, CLKDIV_N - 1, 1, 1, K_ENUM, L_CLKDIV },
    [P_OUT_DIV]    = { "Clock out ratio", 0, CLKDIV_N - 1, 1, 1, K_ENUM, L_CLKDIV },
    [P_MC]         = { "Multichannel", 0, 1, 1, 1, K_ENUM, L_ONOFF },
    [P_MC_OUT]     = { "Outputs", 0, 1, 1, 1, K_ENUM, L_MCOUT },
    [P_MC_IN]      = { "Track inputs", 0, 1, 1, 1, K_ENUM, L_MCIN },
    [P_TRK_IN1]    = { "Track 1 input", 0, MC_SRC_N - 1, 1, 4, K_ENUM, L_TRKIN },
    [P_TRK_IN2]    = { "Track 2 input", 0, MC_SRC_N - 1, 1, 4, K_ENUM, L_TRKIN },
    [P_TRK_IN3]    = { "Track 3 input", 0, MC_SRC_N - 1, 1, 4, K_ENUM, L_TRKIN },
    [P_TRK_IN4]    = { "Track 4 input", 0, MC_SRC_N - 1, 1, 4, K_ENUM, L_TRKIN },
};
/* config / MIDI-map keys (loop_decay ... keep the names older versions saved) */
static const char *const PKEY[P_COUNT] = {
    [P_LOOP_START] = "win_start", [P_LOOP_END] = "win_end", [P_PITCH] = "pitch", [P_FINE] = "fine",
    [P_REVERSE] = "reverse", [P_DECAY] = "loop_decay", [P_DECAY_MODE] = "decay_mode", [P_VOLUME] = "volume",
    [P_PAN] = "pan", [P_MUTE] = "mute", [P_FX_SEND] = "fx_send", [P_VERB_SEND] = "reverb_send", [P_SYNC] = "length",
    [P_SC_MODE] = "scatter", [P_SC_DIV] = "scatter_slice_size", [P_SC_AMOUNT] = "scatter_amount", [P_SC_GATE] = "scatter_gate",
    [P_SC_BARS] = "scatter_bars", [P_SC_VAR] = "scatter_variation", [P_SC_TRIG] = "scatter_picks",
    [P_SC_HITS] = "scatter_hits", [P_SC_STEPS] = "scatter_steps", [P_SC_ROT] = "scatter_rotate", [P_SC_EVOLVE] = "scatter_evolve", [P_SC_ATTACK] = "scatter_attack_ms", [P_MASTER] = "master", [P_MONITOR] = "monitor",
    [P_FILT_MODE] = "filter", [P_CUTOFF] = "cutoff", [P_RESO] = "resonance", [P_DRIVE] = "drive",
    [P_BITS] = "bits", [P_DOWNS] = "downsample", [P_DLY_SYNC] = "delay_sync", [P_DLY_TIME] = "delay_time",
    [P_DLY_FB] = "delay_feedback", [P_DLY_MIX] = "delay_mix", [P_PINGPONG] = "pingpong", [P_DLY_TONE] = "delay_tone", [P_DLY_LOWCUT] = "delay_lowcut", [P_DLY_WOW] = "delay_wow",
    [P_DLY_WOW_RATE] = "delay_wow_rate", [P_DLY_DRIVE] = "delay_saturation",
    [P_VERB_TYPE] = "reverb", [P_VERB_TIME] = "reverb_time", [P_VERB_LEVEL] = "reverb_level",
    [P_VERB_PRE] = "reverb_predelay_ms", [P_VERB_SIZE] = "reverb_size", [P_VERB_DAMP] = "reverb_damping",
    [P_VERB_DIFF] = "reverb_diffusion", [P_VERB_WIDTH] = "reverb_width", [P_VERB_LOWCUT] = "reverb_lowcut",
    [P_VERB_HICUT] = "reverb_highcut",
    [P_IN_GAIN] = "in_gain", [P_TRIGGER] = "trigger", [P_THRESH] = "threshold", [P_AUTOPLAY] = "autoplay",
    [P_SAVE_FMT] = "save_format", [P_DUB_ALIGN] = "dub_align_ms", [P_IN_CHAN] = "input_channels", [P_OUT_MONO] = "output_mono",
    [P_IN_FX_SEND] = "live_fx_send", [P_IN_VERB_SEND] = "live_reverb_send", [P_IN_PRINT] = "record_live_fx",
    [P_MSC_MODE] = "master_scatter", [P_MSC_DIV] = "master_scatter_slice_size", [P_MSC_AMOUNT] = "master_scatter_amount",
    [P_MSC_GATE] = "master_scatter_gate", [P_MSC_BARS] = "master_scatter_bars", [P_MSC_VAR] = "master_scatter_variation",
    [P_MSC_TRIG] = "master_scatter_picks", [P_MSC_HITS] = "master_scatter_hits", [P_MSC_STEPS] = "master_scatter_steps",
    [P_MSC_ROT] = "master_scatter_rotate", [P_MSC_EVOLVE] = "master_scatter_evolve", [P_MSC_ATTACK] = "master_scatter_attack_ms",
    [P_MSC_FB] = "master_scatter_feedback", [P_MSC_FREEZE] = "master_scatter_freeze", [P_CLOCK] = "sync_to",
    [P_WIFI] = "wifi_sync", [P_REC_WAIT] = "rec_wait", [P_WAIT] = "buttons_wait", [P_BEATS] = "beats_per_bar", [P_CLOCK_OFS] = "clock_offset_ms",
    [P_CLOCK_START] = "midi_start_stop", [P_CLOCK_OUT] = "midi_clock_send",
    [P_START_OUT] = "midi_start_out", [P_IN_DIV] = "midi_in_div", [P_OUT_DIV] = "midi_out_div",
    [P_STRETCH] = "stretch", [P_EQ_LOW] = "eq_low", [P_EQ_MID] = "eq_mid", [P_EQ_HIGH] = "eq_high",
    [P_TFILT] = "track_filter", [P_TRES] = "track_filter_reso", [P_GLUE] = "glue", [P_GLUE_ATT] = "glue_attack_ms",
    [P_GLUE_REL] = "glue_release_ms", [P_TEMPO_ON] = "tempo_set", [P_TEMPO] = "tempo_bpm", [P_CLICK] = "metronome",
    [P_CLICK_LVL] = "metronome_level", [P_COUNT_IN] = "count_in", [P_SCENE_WHEN] = "scene_change", [P_SCENE_GLIDE] = "scene_glide",
    [P_MV1_TO] = "move1", [P_MV1_SHAPE] = "move1_shape", [P_MV1_RATE] = "move1_rate", [P_MV1_DEPTH] = "move1_depth",
    [P_MV2_TO] = "move2", [P_MV2_SHAPE] = "move2_shape", [P_MV2_RATE] = "move2_rate", [P_MV2_DEPTH] = "move2_depth",
    [P_FMV_TO] = "fx_move", [P_FMV_SHAPE] = "fx_move_shape", [P_FMV_RATE] = "fx_move_rate", [P_FMV_DEPTH] = "fx_move_depth",
    [P_CAP_BARS] = "capture_bars", [P_AUTOSAVE] = "autosave",
    [P_MC] = "multichannel", [P_MC_OUT] = "mc_outputs", [P_MC_IN] = "mc_track_inputs",
    [P_TRK_IN1] = "t1_input", [P_TRK_IN2] = "t2_input", [P_TRK_IN3] = "t3_input", [P_TRK_IN4] = "t4_input",
};

enum { ROW_IN_DEV = -1, ROW_OUT_DEV = -2, ROW_FOLDER = -3, ROW_DIAG = -4, ROW_TEMPO = -5, ROW_MIDI_DEV = -6,
       ROW_BUFFER = -12, ROW_LATENCY = -13,   /* brickio's buffer and its round-trip test */
       ROW_ROUTING = -14,                     /* brickio's routing page: its preset */
       ROW_SCENE1 = -15, ROW_SCENE4 = -18,    /* the scenes */
       ROW_END = -100 };
static int row_scene(int id) { return id <= ROW_SCENE1 && id >= ROW_SCENE4 ? ROW_SCENE1 - id : -1; }   /* which scene's (-1: no scene's) */
enum { PG_TRACK, PG_SEQ, PG_FX, PG_MIX, PG_SYNC, PG_IO, PG_MIDI, PG_FILES, PG_N };
static const char *const PAGE_NAME[PG_N] = { "TRACK", "SEQ", "EFFECTS", "MIX", "SYNC", "IO", "MIDI", "FILES" };
/* a page's controls in columns, each under a title. UP/DOWN walk them column by column: PAGE_ROWS,
 * worked out from this at the start (MIDI and FILES are lists, and have none) */
#define GCOL(t) (-200 - (t))
#define GPAIR (-150)   /* the next two share a row */
#define GBREAK (-151)  /* a page too full for big controls: the columns from here on a second screen of it (UP / DOWN go on to it) */
enum { GT_WINDOW, GT_PITCH, GT_LEVEL, GT_TSC_PAT, GT_TSC_SHAPE, GT_MSC_PAT, GT_MSC_SHAPE,
       GT_TONE, GT_DLY, GT_DLY2, GT_VERB, GT_VERB2,
       GT_CLOCK, GT_MIDI, GT_MIDI_OUT, GT_INPUT, GT_LIVE, GT_DEVS, GT_MULTI, GT_EQ, GT_SCENES, GT_GLUE, GT_KEEP, GT_TEMPO, GT_MSC_FB, GT_OUT, GT_MV1, GT_MV2, GT_FMV, GT_N };
static const char *const GRID_TITLE[GT_N] = { "LOOP", "PITCH  DECAY", "LEVEL  SENDS", "TRACK %d PATTERN",
    "TRACK %d SHAPE", "MIX PATTERN", "MIX SHAPE", "DRIVE  CRUSH  FILTER", "DELAY", "DELAY COLOUR", "REVERB", "REVERB TONE",
    "BAR", "MIDI CLOCK IN", "MIDI CLOCK OUT", "INPUT", "LIVE FX  TAKES", "DEVICES", "ROUTING",
    "EQ  FILTER", "SCENES", "GLUE  (THE MIX)", "CAPTURE  SESSION", "TEMPO  CLICK", "MIX FEEDBACK", "OUTPUT", "MOVE 1", "MOVE 2", "EFFECTS MOVE" };
static const int GRID[PG_N][64] = {
    [PG_TRACK] = { GCOL(GT_WINDOW), GPAIR, P_LOOP_START, P_LOOP_END, GPAIR, P_SYNC, P_REVERSE,
                   GCOL(GT_PITCH), GPAIR, P_PITCH, P_FINE, GPAIR, P_DECAY, P_DECAY_MODE, P_STRETCH,
                   GCOL(GT_LEVEL), GPAIR, P_VOLUME, P_PAN, GPAIR, P_FX_SEND, P_VERB_SEND, P_MUTE, GBREAK,
                   GCOL(GT_EQ), GPAIR, P_EQ_LOW, P_EQ_MID, GPAIR, P_EQ_HIGH, P_TFILT, P_TRES,
                   GCOL(GT_MV1), P_MV1_TO, GPAIR, P_MV1_SHAPE, P_MV1_RATE, P_MV1_DEPTH,
                   GCOL(GT_MV2), P_MV2_TO, GPAIR, P_MV2_SHAPE, P_MV2_RATE, P_MV2_DEPTH, ROW_END },
    [PG_SEQ] = { GCOL(GT_TSC_PAT), GPAIR, P_SC_MODE, P_SC_DIV, GPAIR, P_SC_TRIG, P_SC_ROT, GPAIR, P_SC_HITS, P_SC_STEPS,
                 GCOL(GT_TSC_SHAPE), GPAIR, P_SC_AMOUNT, P_SC_GATE, GPAIR, P_SC_ATTACK, P_SC_BARS, GPAIR, P_SC_EVOLVE, P_SC_VAR, GBREAK,
                 GCOL(GT_MSC_PAT), GPAIR, P_MSC_MODE, P_MSC_DIV, GPAIR, P_MSC_TRIG, P_MSC_ROT, GPAIR, P_MSC_HITS, P_MSC_STEPS,
                 GCOL(GT_MSC_SHAPE), GPAIR, P_MSC_AMOUNT, P_MSC_GATE, GPAIR, P_MSC_ATTACK, P_MSC_BARS, GPAIR, P_MSC_EVOLVE, P_MSC_VAR,
                 GCOL(GT_MSC_FB), P_MSC_FB, P_MSC_FREEZE, ROW_END },
    [PG_FX] = { GCOL(GT_TONE), GPAIR, P_DRIVE, P_FILT_MODE, GPAIR, P_BITS, P_DOWNS, GPAIR, P_CUTOFF, P_RESO,
                GCOL(GT_DLY), GPAIR, P_DLY_MIX, P_DLY_FB, P_DLY_SYNC, GPAIR, P_DLY_TIME, P_PINGPONG,
                GCOL(GT_DLY2), GPAIR, P_DLY_TONE, P_DLY_LOWCUT, GPAIR, P_DLY_WOW, P_DLY_WOW_RATE, P_DLY_DRIVE, GBREAK,
                GCOL(GT_VERB), P_VERB_TYPE, GPAIR, P_VERB_LEVEL, P_VERB_TIME, GPAIR, P_VERB_PRE, P_VERB_SIZE,
                GCOL(GT_VERB2), GPAIR, P_VERB_DAMP, P_VERB_DIFF, GPAIR, P_VERB_WIDTH, P_VERB_LOWCUT, P_VERB_HICUT,
                GCOL(GT_FMV), P_FMV_TO, GPAIR, P_FMV_SHAPE, P_FMV_RATE, P_FMV_DEPTH, ROW_END },
    [PG_MIX] = { GCOL(GT_SCENES), ROW_SCENE1, ROW_SCENE1 - 1, ROW_SCENE1 - 2, ROW_SCENE4,
                 GCOL(GT_GLUE), P_GLUE, GPAIR, P_GLUE_ATT, P_GLUE_REL,
                 GCOL(GT_KEEP), GPAIR, P_SCENE_WHEN, P_SCENE_GLIDE, P_CAP_BARS, P_AUTOSAVE, ROW_END },
    [PG_SYNC] = { GCOL(GT_CLOCK), GPAIR, P_BEATS, P_REC_WAIT, GPAIR, P_WAIT, P_CLOCK_OFS, P_WIFI, ROW_TEMPO,
                  GCOL(GT_TEMPO), GPAIR, P_TEMPO_ON, P_TEMPO, GPAIR, P_CLICK, P_CLICK_LVL, P_COUNT_IN, GBREAK,
                  GCOL(GT_MIDI), P_CLOCK, GPAIR, P_CLOCK_START, P_IN_DIV, ROW_MIDI_DEV,
                  GCOL(GT_MIDI_OUT), GPAIR, P_CLOCK_OUT, P_START_OUT, P_OUT_DIV, ROW_END },
    [PG_IO] = { GCOL(GT_INPUT), GPAIR, P_IN_GAIN, P_MONITOR, GPAIR, P_TRIGGER, P_THRESH, P_IN_CHAN,
                GCOL(GT_LIVE), GPAIR, P_IN_FX_SEND, P_IN_VERB_SEND, P_IN_PRINT, GPAIR, P_AUTOPLAY, P_DUB_ALIGN,
                GCOL(GT_OUT), P_MASTER, P_OUT_MONO, P_SAVE_FMT, GBREAK,
                GCOL(GT_DEVS), ROW_IN_DEV, ROW_OUT_DEV, GPAIR, ROW_BUFFER, ROW_LATENCY,
                GCOL(GT_MULTI), ROW_ROUTING, ROW_FOLDER, ROW_DIAG, ROW_END },
};
static int PAGE_ROWS[PG_N][64];
static int grid_page(int pg) { return GRID[pg][0] <= GCOL(0); }
static void page_rows_init(void)
{
    for (int pg = 0; pg < PG_N; pg++) {
        int n = 0;
        for (int i = 0; grid_page(pg) && GRID[pg][i] != ROW_END; i++)
            if (GRID[pg][i] > GCOL(0) && GRID[pg][i] != GPAIR && GRID[pg][i] != GBREAK) PAGE_ROWS[pg][n++] = GRID[pg][i];
        PAGE_ROWS[pg][n] = ROW_END;
    }
}
static int page_count(int pg) { int n = 0; while (PAGE_ROWS[pg][n] != ROW_END) n++; return n; }

/* ------------------------------------------------------------- input */

enum { A_UP, A_DOWN, A_LEFT, A_RIGHT, A_A, A_B, A_X, A_Y, A_L1, A_R1, A_L2, A_R2,
       A_SEL, A_START, A_MENU, A_N };
static const char *const ACT_KEY[A_N] = { "up", "down", "left", "right", "a", "b", "x", "y",
                                          "l1", "r1", "l2", "r2", "select", "start", "menu" };

/* things a button or a MIDI note / CC can do */
enum { ACT_REC, ACT_PLAY, ACT_DUB, ACT_ERASE, ACT_UNDO, ACT_REVERSE, ACT_MUTE, ACT_NEXT, ACT_PREV,
       ACT_SEL, ACT_SAVE_ALL, ACT_SAVE_TRACK, ACT_RESAMPLE, ACT_PLAY_ALL, ACT_FX, ACT_VERB, ACT_XY, ACT_SCATTER, ACT_SC_NEXT, ACT_MSC, ACT_MSC_NEXT, ACT_MSC_FREEZE,
       ACT_CAPTURE, ACT_MULTIPLY, ACT_REDO, ACT_COPY, ACT_SWAP_UP, ACT_SWAP_DOWN, ACT_TAP, ACT_SCENE_PREV, ACT_SCENE_NEXT,
       ACT_SCENE, ACT_SCENE_SET /* k: the scene */ };
/* the live controls (analog sticks, or mapped knobs) */
enum { LIVE_WPOS, LIVE_WSIZE, LIVE_BEND, LIVE_DIR, LIVE_MIX_X, LIVE_MIX_Y };

/* MIDI map: every target can take one note, CC or the pitch wheel */
enum { MT_ACT, MT_PARAM, MT_LIVE };
typedef struct { char key[32], name[48]; int kind, id, trk; } Target;   /* trk -1: the selected track */
typedef struct { uint8_t type, ch, num, hi; } Bind;                      /* type 0: none */
#define MAX_TARGETS 256

/* ---------------------------------------------------------------- app */

typedef struct {
    Engine eng;
    SDL_Window *win; SDL_Renderer *ren;
    SDL_AudioDeviceID out_dev, in_dev;
    char in_name[256], out_name[256];      /* "" = system default */
    char in_open[256], out_open[256];       /* what is actually open */
    int in_failed, out_block;
    int bio;                                /* the audio through lib/brickio (usbaudio.c); 0: SDL's own devices, as before */
    int audio_sdl;                          /* conduit.cfg audio_path=sdl: the old SDL path (from the next start) */
    int b_hold;                             /* B, still down, played the track: held on, it erases it */
    int sel;                                /* selected track */
    float send_mem[CD_TRACKS], verb_mem[CD_TRACKS];              /* the FX send to go back to when it's switched on again */
    float sc_mem[CD_TRACKS], msc_mem;       /* the scatter mode to go back to when it's switched on again */
    int trig_used[A_N];                     /* L2/R2 used as a fine / coarse modifier while held */

    int page, sel_row[PG_N], scroll[PG_N];
    /* two screens, the four lanes looping (0) or their scatter steps (1, SEQ),
     * and every setting in a pop-up over them (pop: one is up, showing page) */
    int screen, pop, pop_last;
    char files[MAX_FILES][256]; long fsize[MAX_FILES]; int nfiles;
    int del_confirm; Uint32 confirm_until; int clear_confirm;

    SessInfo sess[MAX_SESS]; int nsess;
    char sess_name[NP_NAME_MAX + 1];        /* the session last saved or opened: saving offers it again */
    int np_sess;                            /* the name pop-up is naming a session, not a WAV */
    int auto_on, auto_said; Uint32 auto_next;   /* the autosave */
    int cap_on; CapReq cap;                 /* a capture waiting for its last frames */
    int cap_to;                             /* the track the capture goes into */
    int copy_k; Uint32 copy_until;          /* a track picked up to copy: its number (1-4), 0 none */
    Uint32 tap[8]; int ntap;

    char toast[200]; Uint32 toast_until; int toast_bad;
    char rec_dir[512], cfg_path[512];

    float peak[CD_TRACKS][LANE_W]; unsigned pk_version[CD_TRACKS]; int pk_len[CD_TRACKS]; Uint32 pk_time[CD_TRACKS];

    int held[A_N]; Uint32 next_rep[A_N], held_since[A_N];
    /* the self-update prompt (update.h): up once a newer release is found, the sound going on underneath;
     * upd_ate: a press it took, so letting go of that button does nothing either */
    int upd_auto, upd_open, upd_asked, upd_tries, upd_ate[A_N];
    Uint32 upd_next, relaunch_at;
    int joy_map[A_N];   /* raw joystick button index, -1 = none */
    int joy_trig_axes;  /* NextUI: L2 / R2 are the raw joystick's axes 2 and 5, not buttons */
    int have_gc, swap_ab, last_raw_btn, axis_held[2];
    float ax[4];        /* sticks: left x/y, right x/y, -1..1 */
    int flick[4];       /* a stick pushed past halfway (edge-triggered moves) */
    int bend_on, bend_trk;  /* the right stick is bending this track */
    /* X/Y mix: the sticks mix the four tracks, one in each corner of a pad
     * (1 top left, 2 top right, 3 bottom left, 4 bottom right). The left
     * stick moves the point and leaves it there; the right stick throws it
     * from there and springs back. -1..1, y down. */
    int xy_on;
    float xy_x, xy_y;       /* where the left stick (or MIDI) left it */
    float xy_px, xy_py;     /* where it is, with the right stick's throw */
    Uint32 last_tick;

    Target tg[MAX_TARGETS]; Bind bind[MAX_TARGETS]; int ntg;
    int learn;          /* target waiting for a MIDI control, -1 none */
    char midi_last[64];
    int running;
    const char *quit_why;   /* for the log's END line */
    Uint32 ev_ms;           /* when the event being handled happened (SDL ticks) */
} App;

static App G;

static void toast(int bad, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void toast(int bad, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    vsnprintf(G.toast, sizeof G.toast, fmt, ap);
    va_end(ap);
    G.toast_until = SDL_GetTicks() + 2600; G.toast_bad = bad;
    perf_log(bad ? "ERROR" : "NOTE", "%s", G.toast);
}

static Track *trk(int k) { return &G.eng.trk[k]; }
static float *pp(int id) { return id < P_TRACK_N ? &G.eng.trk[G.sel].p[id] : &G.eng.p[id]; }

/* --------------------------------------------------------- utilities */

static void mkdirs(const char *path)
{
    char t[512]; snprintf(t, sizeof t, "%s", path);
    for (char *p = t + 1; *p; p++) if (*p == '/') { *p = 0; mkdir(t, 0775); *p = '/'; }
    mkdir(t, 0775);
}

static int ci_contains(const char *s, const char *needle)
{
    size_t n = strlen(needle);
    for (; s && *s; s++) if (!strncasecmp(s, needle, n)) return 1;
    return 0;
}

/* recordings/conduit_<time>[_n] -- one stamp for the files saved together */
/* what the last save from the buttons wrote, for the name pop-up to rename and move: base + "_" + sfx + ".wav" */
static struct { char base[600]; char sfx[CD_TRACKS + 1][8]; int n; } saved;

static void stamp_base(char *out, size_t sz, const char *probe_suffix)
{
    char ts[32]; time_t t = time(NULL); struct tm tmv; localtime_r(&t, &tmv);
    strftime(ts, sizeof ts, "%Y%m%d_%H%M%S", &tmv);
    snprintf(out, sz, "%s/conduit_%s", G.rec_dir, ts);
    char probe[700]; struct stat st;
    snprintf(probe, sizeof probe, "%s_%s.wav", out, probe_suffix);
    for (int i = 2; stat(probe, &st) == 0 && i < 100; i++) {
        snprintf(out, sz, "%s/conduit_%s_%d", G.rec_dir, ts, i);
        snprintf(probe, sizeof probe, "%s_%s.wav", out, probe_suffix);
    }
}

/* the sessions, in a folder of recordings/ that isn't one of its own (samplefs skips the name) */
static const char *sess_root(void)
{
    static char p[600];
    snprintf(p, sizeof p, "%s/_sessions", G.rec_dir);
    return p;
}

/* the WAVs in recordings/ and in its folders ("FOLDER/name.wav"), newest first (brickio's samplefs) */
static void scan_files(void)
{
    static SfsEntry ents[MAX_FILES];
    int n = sfs_list_wavs(G.rec_dir, ents, MAX_FILES, SFS_NEWEST);
    for (int i = 0; i < n; i++) { snprintf(G.files[i], sizeof G.files[i], "%.*s", SFS_REL - 1, ents[i].rel); G.fsize[i] = (long)ents[i].size; }
    G.nfiles = n;
    G.nsess = sess_list(sess_root(), G.sess, MAX_SESS);
    if (G.sel_row[PG_FILES] >= G.nfiles + FILE_ACT) G.sel_row[PG_FILES] = G.nfiles + FILE_ACT - 1;
}

/* the pop-ups: up, a page's controls take the buttons; down, the lanes do */
static void pop_show(int pg)
{
    G.page = pg; G.pop = 1; G.learn = -1; G.del_confirm = 0;
    if (pg != PG_SEQ) G.pop_last = pg;
    if (pg == PG_FILES) scan_files();
}
static void pop_close(void) { G.pop = 0; G.learn = -1; G.del_confirm = 0; }

/* --------------------------------------------------------- MIDI map */

static void add_target(int kind, int id, int t, const char *key, const char *fmt, ...) __attribute__((format(printf, 5, 6)));
static void add_target(int kind, int id, int t, const char *key, const char *fmt, ...)
{
    if (G.ntg >= MAX_TARGETS) return;
    Target *g = &G.tg[G.ntg++];
    g->kind = kind; g->id = id; g->trk = t;
    snprintf(g->key, sizeof g->key, "%s", key);
    va_list ap; va_start(ap, fmt); vsnprintf(g->name, sizeof g->name, fmt, ap); va_end(ap);
}

static void build_targets(void)
{
    static const struct { int act; const char *key, *name; } acts[] = {
        { ACT_REC, "rec", "Record / stop" }, { ACT_PLAY, "play", "Play / stop" },
        { ACT_DUB, "overdub", "Overdub" }, { ACT_ERASE, "erase", "Erase" }, { ACT_UNDO, "undo", "Undo" },
        { ACT_REVERSE, "reverse_toggle", "Reverse on/off" }, { ACT_MUTE, "mute_toggle", "Mute on/off" },
        { ACT_FX, "fx_toggle", "FX send on/off" }, { ACT_VERB, "reverb_toggle", "Reverb send on/off" },
        { ACT_NEXT, "next_track", "Next track" }, { ACT_PREV, "prev_track", "Previous track" },
        { ACT_PLAY_ALL, "play_all", "Play / stop all tracks" },
        { ACT_SAVE_ALL, "save_all", "Save mix + tracks" }, { ACT_SAVE_TRACK, "save_track", "Save track" },
        { ACT_RESAMPLE, "resample", "Resample mix into track" },
        { ACT_XY, "xy_toggle", "X/Y mix on/off (sticks)" },
        { ACT_SCATTER, "scatter_toggle", "Scatter on/off" }, { ACT_SC_NEXT, "scatter_next", "Scatter: next variation" },
        { ACT_MSC, "master_scatter_toggle", "Master scatter on/off" },
        { ACT_MSC_NEXT, "master_scatter_next", "Master scatter: next variation" },
        { ACT_MSC_FREEZE, "master_freeze_toggle", "Master scatter: freeze on/off" },
        { ACT_CAPTURE, "capture", "Capture what was just played" }, { ACT_MULTIPLY, "multiply", "Loop twice as long" },
        { ACT_REDO, "redo", "Redo" }, { ACT_COPY, "copy", "Copy track: pick up / put down" },
        { ACT_SWAP_UP, "swap_up", "Swap with the track above" }, { ACT_SWAP_DOWN, "swap_down", "Swap with the track below" },
        { ACT_TAP, "tap_tempo", "Tap tempo" }, { ACT_SCENE_PREV, "scene_prev", "Previous scene" }, { ACT_SCENE_NEXT, "scene_next", "Next scene" },
    };
    char k[32];
    G.ntg = 0;
    for (size_t i = 0; i < sizeof acts / sizeof acts[0]; i++) add_target(MT_ACT, acts[i].act, -1, acts[i].key, "%s", acts[i].name);
    for (int t = 0; t < CD_TRACKS; t++) { snprintf(k, sizeof k, "select_%d", t + 1); add_target(MT_ACT, ACT_SEL, t, k, "Select track %d", t + 1); }
    for (int i = 0; i < CD_SCENES; i++) {
        snprintf(k, sizeof k, "scene_%d", i + 1); add_target(MT_ACT, ACT_SCENE, i, k, "Scene %d", i + 1);
        snprintf(k, sizeof k, "scene_%d_keep", i + 1); add_target(MT_ACT, ACT_SCENE_SET, i, k, "Keep the mix as scene %d", i + 1);
    }
    add_target(MT_LIVE, LIVE_WPOS, -1, "window_pos", "Window position (scrub)");
    add_target(MT_LIVE, LIVE_WSIZE, -1, "window_size", "Window size");
    add_target(MT_LIVE, LIVE_BEND, -1, "bend", "Pitch bend (+-12 st)");
    add_target(MT_LIVE, LIVE_DIR, -1, "direction", "Direction (rev / fwd)");
    add_target(MT_LIVE, LIVE_MIX_X, -1, "xy_mix_x", "X/Y mix: left - right");
    add_target(MT_LIVE, LIVE_MIX_Y, -1, "xy_mix_y", "X/Y mix: top - bottom");
    for (int t = 0; t < CD_TRACKS; t++) {
        snprintf(k, sizeof k, "t%d_rec", t + 1); add_target(MT_ACT, ACT_REC, t, k, "Track %d record / stop", t + 1);
        snprintf(k, sizeof k, "t%d_play", t + 1); add_target(MT_ACT, ACT_PLAY, t, k, "Track %d play / stop", t + 1);
        snprintf(k, sizeof k, "t%d_overdub", t + 1); add_target(MT_ACT, ACT_DUB, t, k, "Track %d overdub", t + 1);
        snprintf(k, sizeof k, "t%d_erase", t + 1); add_target(MT_ACT, ACT_ERASE, t, k, "Track %d erase", t + 1);
        snprintf(k, sizeof k, "t%d_undo", t + 1); add_target(MT_ACT, ACT_UNDO, t, k, "Track %d undo", t + 1);
        snprintf(k, sizeof k, "t%d_mute_toggle", t + 1); add_target(MT_ACT, ACT_MUTE, t, k, "Track %d mute on/off", t + 1);
        snprintf(k, sizeof k, "t%d_volume", t + 1); add_target(MT_PARAM, P_VOLUME, t, k, "Track %d volume", t + 1);
        snprintf(k, sizeof k, "t%d_pan", t + 1); add_target(MT_PARAM, P_PAN, t, k, "Track %d pan", t + 1);
        snprintf(k, sizeof k, "t%d_fx_toggle", t + 1); add_target(MT_ACT, ACT_FX, t, k, "Track %d FX send on/off", t + 1);
        snprintf(k, sizeof k, "t%d_fx_send", t + 1); add_target(MT_PARAM, P_FX_SEND, t, k, "Track %d FX send", t + 1);
        snprintf(k, sizeof k, "t%d_reverb_toggle", t + 1); add_target(MT_ACT, ACT_VERB, t, k, "Track %d reverb send on/off", t + 1);
        snprintf(k, sizeof k, "t%d_reverb_send", t + 1); add_target(MT_PARAM, P_VERB_SEND, t, k, "Track %d reverb send", t + 1);
    }
    for (int id = 0; id < P_TRACK_N; id++) add_target(MT_PARAM, id, -1, PKEY[id], "Track: %s", PD[id].name);
    for (int id = P_TRACK_N; id < P_MC; id++)   /* (P_MC on: the old multichannel settings, which the routing page replaced) */
        add_target(MT_PARAM, id, -1, PKEY[id], "%s", PD[id].name);
    for (int i = 0; i < MAX_TARGETS; i++) memset(&G.bind[i], 0, sizeof G.bind[i]);
    G.learn = -1;
}

static void bind_str(const Bind *b, char *o, size_t sz)
{
    static const char *nn[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    if (b->type == MM_NOTE) snprintf(o, sz, "Note %s%d (%d)  ch %d", nn[b->num % 12], b->num / 12 - 1, b->num, b->ch + 1);
    else if (b->type == MM_CC) snprintf(o, sz, "CC %d  ch %d", b->num, b->ch + 1);
    else if (b->type == MM_PB) snprintf(o, sz, "Pitch wheel  ch %d", b->ch + 1);
    else snprintf(o, sz, "-");
}

/* ------------------------------------------------------------ config */

static const int PERSIST[] = { P_MASTER, P_MONITOR, P_IN_GAIN, P_IN_CHAN, P_OUT_MONO, P_TRIGGER, P_THRESH, P_AUTOPLAY, P_SAVE_FMT,
                               P_DUB_ALIGN, P_CLOCK, P_REC_WAIT, P_BEATS, P_CLOCK_OFS, P_CLOCK_START, P_CLOCK_OUT,
                               P_START_OUT, P_IN_DIV, P_OUT_DIV, P_VERB_TYPE, P_VERB_TIME, P_VERB_LEVEL, P_VERB_PRE, P_VERB_SIZE, P_VERB_DAMP,
                               P_VERB_DIFF, P_VERB_WIDTH, P_VERB_LOWCUT, P_VERB_HICUT,
                               P_IN_FX_SEND, P_IN_VERB_SEND, P_IN_PRINT,
                               P_MSC_DIV, P_MSC_AMOUNT, P_MSC_GATE, P_MSC_BARS, P_MSC_TRIG, P_MSC_HITS, P_MSC_STEPS, P_MSC_ROT,
                               P_MSC_EVOLVE, P_MSC_ATTACK, P_MSC_FB,
                               P_GLUE, P_GLUE_ATT, P_GLUE_REL, P_TEMPO_ON, P_TEMPO, P_CLICK, P_CLICK_LVL, P_COUNT_IN,
                               P_SCENE_WHEN, P_SCENE_GLIDE, P_CAP_BARS, P_AUTOSAVE, P_WAIT, P_WIFI };
/* the old multichannel settings: read from conduit.cfg (no longer written), into routing.txt once (route_load) */
static const int LEGACY[] = { P_MC, P_MC_OUT, P_MC_IN, P_TRK_IN1, P_TRK_IN2, P_TRK_IN3, P_TRK_IN4 };
static int legacy_seen;
static const int PERSIST_T[] = { P_DECAY, P_DECAY_MODE, P_VOLUME, P_PAN, P_FX_SEND, P_VERB_SEND, P_SYNC,
                                  P_SC_DIV, P_SC_AMOUNT, P_SC_GATE, P_SC_BARS, P_SC_TRIG, P_SC_HITS, P_SC_STEPS, P_SC_ROT,
                                  P_SC_EVOLVE, P_SC_ATTACK, P_STRETCH };
#define NPERSIST (int)(sizeof PERSIST / sizeof PERSIST[0])
#define NPERSIST_T (int)(sizeof PERSIST_T / sizeof PERSIST_T[0])

static float clamp_param(int id, float x) { const ParamDesc *d = &PD[id]; return x < d->min ? d->min : x > d->max ? d->max : x; }

static void load_cfg(void)
{
    /* defaults for the raw joystick when SDL has no GameController mapping; override with joy_<action>= in
     * conduit.cfg. MustardOS's "muOS-Keys", numbered as in its device/tui-brick* maps (the Brick Pro's one
     * higher, the board MustardOS names telling them apart). NextUI's, as its tg5040 platform.h numbers them
     * (the same on the Brick and the Brick Pro), with L2 / R2 on axes 2 and 5 */
    static const int brick[A_N] = { -1, -1, -1, -1, 5, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14 };
    static const int brickpro[A_N] = { -1, -1, -1, -1, 6, 5, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
    static const int nextui[A_N] = { -1, -1, -1, -1, 1, 0, 3, 2, 4, 5, -1, -1, 6, 7, 8 };
    Plat plat = plat_get();
    char board[64];
    plat_board(plat, board, sizeof board);
    G.joy_trig_axes = plat == PLAT_NEXTUI;
    if (plat == PLAT_NEXTUI) memcpy(G.joy_map, nextui, sizeof nextui);
    else memcpy(G.joy_map, plat_is_pro(board) == 1 ? brickpro : brick, sizeof brick);
    FILE *f = fopen(G.cfg_path, "r");
    if (!f) return;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (!eq || line[0] == '#') continue;
        *eq = 0; char *k = line, *v = eq + 1;
        v[strcspn(v, "\r\n")] = 0;
        if (!strcmp(k, "in_device")) snprintf(G.in_name, sizeof G.in_name, "%s", v);
        else if (!strcmp(k, "out_device")) snprintf(G.out_name, sizeof G.out_name, "%s", v);
        else if (!strcmp(k, "swap_ab")) G.swap_ab = atoi(v);
        else if (!strcmp(k, "audio_path")) G.audio_sdl = !strcmp(v, "sdl");
        else if (!strncmp(k, "joy_", 4)) {
            for (int a = 0; a < A_N; a++) if (!strcmp(k + 4, ACT_KEY[a])) G.joy_map[a] = atoi(v);
        } else if (!strncmp(k, "midi_", 5)) {
            char ty[8] = { 0 }; int ch = 0, num = 0;
            if (sscanf(v, "%7[a-z],%d,%d", ty, &ch, &num) != 3 || ch < 1 || ch > 16 || num < 0 || num > 127) continue;
            int type = !strcmp(ty, "note") ? MM_NOTE : !strcmp(ty, "cc") ? MM_CC : !strcmp(ty, "bend") ? MM_PB : 0;
            for (int i = 0; i < G.ntg && type; i++)
                if (!strcmp(k + 5, G.tg[i].key)) { G.bind[i].type = (uint8_t)type; G.bind[i].ch = (uint8_t)(ch - 1); G.bind[i].num = (uint8_t)num; }
        } else if (k[0] == 't' && k[1] >= '1' && k[1] <= '0' + CD_TRACKS && k[2] == '_') {
            for (int i = 0; i < NPERSIST_T; i++)
                if (!strcmp(k + 3, PKEY[PERSIST_T[i]])) trk(k[1] - '1')->p[PERSIST_T[i]] = clamp_param(PERSIST_T[i], (float)atof(v));
        } else {
            for (int i = 0; i < NPERSIST; i++)
                if (!strcmp(k, PKEY[PERSIST[i]])) G.eng.p[PERSIST[i]] = clamp_param(PERSIST[i], (float)atof(v));
            for (size_t i = 0; i < sizeof LEGACY / sizeof LEGACY[0]; i++)
                if (!strcmp(k, PKEY[LEGACY[i]])) G.eng.p[LEGACY[i]] = clamp_param(LEGACY[i], (float)atof(v)), legacy_seen = 1;
            /* settings from the one-track versions apply to every track */
            for (int i = 0; i < NPERSIST_T; i++)
                if (!strcmp(k, PKEY[PERSIST_T[i]]))
                    for (int t = 0; t < CD_TRACKS; t++) trk(t)->p[PERSIST_T[i]] = clamp_param(PERSIST_T[i], (float)atof(v));
        }
    }
    fclose(f);
}

static void save_cfg(void)
{
    SafeFile sf;
    FILE *f = safe_open(&sf, G.cfg_path);
    if (!f) { perf_log("NOTE", "the settings weren't saved to %s: %s", G.cfg_path, strerror(errno)); return; }
    fprintf(f, "# Conduit settings (edit while the app is closed)\n");
    fprintf(f, "in_device=%s\nout_device=%s\nswap_ab=%d\n", G.in_name, G.out_name, G.swap_ab);
    fprintf(f, "# audio_path=brickio (straight to a USB interface; its choices in audio.txt) or sdl (the old path: in_device, out_device)\n");
    fprintf(f, "audio_path=%s\n", G.audio_sdl ? "sdl" : "brickio");
    for (int i = 0; i < NPERSIST; i++) fprintf(f, "%s=%g\n", PKEY[PERSIST[i]], G.eng.p[PERSIST[i]]);
    for (int t = 0; t < CD_TRACKS; t++)
        for (int i = 0; i < NPERSIST_T; i++) fprintf(f, "t%d_%s=%g\n", t + 1, PKEY[PERSIST_T[i]], trk(t)->p[PERSIST_T[i]]);
    fprintf(f, "# MIDI map: midi_<target>=note|cc|bend,<channel 1-16>,<number>\n");
    for (int i = 0; i < G.ntg; i++) {
        Bind *b = &G.bind[i];
        if (b->type) fprintf(f, "midi_%s=%s,%d,%d\n", G.tg[i].key,
                             b->type == MM_NOTE ? "note" : b->type == MM_CC ? "cc" : "bend", b->ch + 1, b->num);
    }
    fprintf(f, "# raw joystick buttons (used only without an SDL controller mapping)\n");
    for (int a = 0; a < A_N; a++) fprintf(f, "joy_%s=%d\n", ACT_KEY[a], G.joy_map[a]);
    /* (only on the way out, so it can wait for the card) */
    if (!safe_close(&sf, 1)) perf_log("NOTE", "the settings weren't saved to %s (the old ones are kept): %s", G.cfg_path, strerror(errno));
}

/* ------------------------------------------------------------- audio */

/* the engine is changed from the main thread only with the audio stopped for a moment: SDL's device
 * lock, or with brickio (its own audio threads) this mutex, which its process callback holds */
static pthread_mutex_t bio_mx = PTHREAD_MUTEX_INITIALIZER;
static void aud_lock(void) { if (G.bio) pthread_mutex_lock(&bio_mx); else if (G.out_dev) SDL_LockAudioDevice(G.out_dev); }
static void aud_unlock(void) { if (G.bio) pthread_mutex_unlock(&bio_mx); else if (G.out_dev) SDL_UnlockAudioDevice(G.out_dev); }

/* The routing (route.h, brickio's routing page). The main thread changes it (the page, the IO tab's ROUTING row,
 * the pop-up's) and publishes it (route_box); the audio thread follows it with a 10 ms dip around a change and
 * resolves it each call for the interface of the moment. The pop-up's pairs go over as two atomics */
static int rt_in_pair, rt_out_pair;     /* (__atomic) UaStatus in_pair / out_pair */
static int rt_live;                     /* (__atomic) what the audio thread routes, for the self-test: track 1's
                                         * OUT, + 256 tracks out, + 512 the mix out, + 1024 per-track inputs */
static char routing_path[600];

static void route_log(void)
{
    Route r;
    route_build(&r, &route_r, 8, 8, 0, 0);
    char t[200]; int l = 0;
    l += snprintf(t + l, sizeof t - (size_t)l, "routing %s:", uar_page_preset_name(&route_page));
    for (int k = 0; k < CD_TRACKS && l < (int)sizeof t - 1; k++)
        l += snprintf(t + l, sizeof t - (size_t)l, " T%d %s>%s", k + 1, uar_in_name(route_r.l[k].in), uar_out_name(route_r.l[k].out));
    perf_log("AUDIO", "%s%s", t, r.need_trk && r.mix_base < 0 ? " (no mix: a track on the main pair)" : "");
}
static void route_changed(void *ud)
{
    (void)ud;
    uar_box_publish(&route_box, &route_r);
    uar_save(&route_page, routing_path);
    route_log();
}
static void route_channels(UarChannels *c, void *ud)
{
    (void)ud;
    if (!G.bio) { *c = (UarChannels){ 2, 2, 0, 0 }; return; }
    UaStatus a; ua_status(&a);
    *c = (UarChannels){ a.in_ch, a.out_ch, a.in_pair, a.out_pair };
}
/* routing.txt beside conduit.cfg; without one, the old multichannel settings of conduit.cfg, once */
static void route_load(void)
{
    const char *sl = strrchr(G.cfg_path, '/');
    snprintf(routing_path, sizeof routing_path, "%.*srouting.txt", sl ? (int)(sl - G.cfg_path + 1) : 0, G.cfg_path);
    route_page.changed = route_changed;
    route_page.channels = route_channels;
    route_default(&route_r);
    if (!uar_load(&route_page, routing_path)) {
        if (legacy_seen) route_legacy(&route_r, G.eng.p);
        uar_page_fix(&route_page);
        if (legacy_seen) {
            uar_save(&route_page, routing_path);
            perf_log("AUDIO", "routing: conduit.cfg's multichannel settings moved to %s", routing_path);
        }
    }
    uar_box_publish(&route_box, &route_r);
    route_log();
}
/* each frame: the pop-up's pairs, for the audio thread */
static void bio_route(void)
{
    UaStatus a; ua_status(&a);
    __atomic_store_n(&rt_in_pair, a.in_pair, __ATOMIC_RELAXED);
    __atomic_store_n(&rt_out_pair, a.out_pair, __ATOMIC_RELAXED);
}

/* the audio pop-up's one row of Conduit's own: ROUTING, the routing page's preset (left / right step them, A opens
 * the page) */
static const UapRow POP_ROWS[] = { { "ROUTING", uar_row_value, uar_row_adjust, uar_row_press, &route_page, 0 } };

#define BIO_MAXFR 4096   /* brickio's most frames a call */
static float bio_mix[BIO_MAXFR * 2], bio_trk[BIO_MAXFR * 2 * CD_TRACKS], bio_lanes[BIO_MAXFR * CD_LANES];

/* brickio's audio thread: every channel in (when there is input) and out, at 48 kHz, in one call
 * (UaConfig.process_mc). The input, routed into the engine's lanes, goes through its own FIFO, as from
 * SDL's capture callback; the mix (and the tracks, multichannel) are routed into the output's channels.
 * in_ch and out_ch can change with each call (a hot-plug): the routing reads them each time */
static void bio_process_mc(const float *in, int in_ch, float *out, int out_ch, int frames, int have_input, void *ud)
{
    Engine *e = ud;
    static int had_input, last_frames;
    static UarFollow fol;
    if (frames > BIO_MAXFR) frames = BIO_MAXFR;   /* (never: brickio's own limit) */
    uint64_t t0 = perf_audio_begin(frames);
    float g0, g1;
    uar_follow(&fol, &route_box, frames, CD_SR, &g0, &g1);
    Route route;
    route_build(&route, &fol.cur, have_input ? in_ch : 0, out_ch, __atomic_load_n(&rt_in_pair, __ATOMIC_RELAXED),
                __atomic_load_n(&rt_out_pair, __ATOMIC_RELAXED));
    const Route *rt = &route;
    __atomic_store_n(&rt_live, fol.cur.l[0].out | rt->need_trk << 8 | (rt->mix_base >= 0) << 9 | rt->per_track << 10, __ATOMIC_RELAXED);
    if (have_input) route_input(rt, in, in_ch, bio_lanes, frames);
    pthread_mutex_lock(&bio_mx);
    if (frames != last_frames) {
        /* the buffer changed: the FIFO's target and the overdubs' latency follow it (the output's
         * buffer, about two blocks, and the input's block, as set_latency counts them) */
        last_frames = frames;
        e->in_block = frames;
        e->lat_frames = 3 * frames;
        e->in_restart = 1;
    }
    if (have_input) {
        if (!had_input) e->in_restart = 1;
        eng_push_lanes(e, bio_lanes, frames);
    }
    had_input = have_input;
    e->trk_in = rt->per_track;
    eng_render_mc(e, bio_mix, rt->need_trk ? bio_trk : NULL, frames);
    pthread_mutex_unlock(&bio_mx);
    route_output(rt, bio_mix, rt->need_trk ? bio_trk : NULL, out, out_ch, frames);
    if (g0 != 1.f || g1 != 1.f)   /* a routing change: the 10 ms dip */
        for (int i = 0; i < frames; i++) {
            float g = g0 + (g1 - g0) * (float)i / (float)frames;
            for (int c = 0; c < out_ch; c++) out[(size_t)i * (size_t)out_ch + c] *= g;
        }
    perf_audio_output(bio_mix, frames);
    perf_audio_end(t0);
}

static void bio_opened(int frames, const char *device)
{
    G.out_block = frames;
    perf_audio_open(0, CD_SR, frames, 2, device);
}

/* each frame: what brickio has open, for the screen and the log; its notes as toasts; a latency
 * test's result */
static void bio_tick(void)
{
    char nb[160];
    int notes = ua_tick();
    for (int b = 1; b <= UA_NOTE_LAST; b <<= 1)   /* (UA_NOTE_LAST: CLOCK ... NOT LOCKED, and any later notes) */
        if ((notes & b) && ua_note_text(b, nb, sizeof nb)) toast(b == UA_NOTE_REOPEN || b == UA_NOTE_CLOCK, "%s", nb);
    bio_route();
    UaStatus a;
    ua_status(&a);
    static char was_in[128];
    if (strcmp(was_in, a.in_name)) {
        if (a.in_name[0]) perf_audio_open(1, a.rate, a.buffer, a.in_ch, a.in_name);
        else if (was_in[0]) perf_audio_closed(1);
        snprintf(was_in, sizeof was_in, "%s", a.in_name);
    }
    snprintf(G.in_open, sizeof G.in_open, "%s", a.in_name[0] ? a.in_name : "None");
    snprintf(G.out_open, sizeof G.out_open, "%s", a.out_name[0] ? a.out_name : "None");
    G.in_failed = !a.have_input;
    static int lt_was;
    float ms = 0.f;
    int lt = ua_latency_result(&ms);
    if (lt_was == 1 && lt != 1) {
        if (lt == 2) {
            perf_log("LATENCY", "measured %.1f ms round trip (out, through the cable, in: the interface's converters and USB "
                                "included), buffer %d, %s", ms, a.buffer, a.duplex ? "DUPLEX" : a.direct_out ? "DIRECT" : "shared");
            toast(0, "Round trip %.1f ms", ms);
        } else {
            perf_log("LATENCY", "nothing came back within 0.5 s: no cable from the output to the input?");
            toast(1, "Latency test: nothing came back (a cable from the output to the input?)");
        }
    }
    lt_was = lt;
}

/* how far behind the playhead an overdub lands (besides the input FIFO,
 * which the engine adds): the output's buffer (SDL's block and the driver's,
 * about two blocks) and the capture block */
static void set_latency(void)
{
    aud_lock();
    G.eng.lat_frames = 2 * (G.out_block ? G.out_block : 512) + G.eng.in_block;
    aud_unlock();
}

static void out_cb(void *u, Uint8 *s, int len)
{
    uint64_t t0 = perf_audio_begin(len / 8);
    eng_render((Engine *)u, (float *)s, len / 8);
    perf_audio_output((const float *)s, len / 8);
    perf_audio_end(t0);
}
static void in_cb(void *u, Uint8 *s, int len) { eng_push_input((Engine *)u, (const float *)s, len / 8); }

static SDL_AudioSpec want_spec(int capture)
{
    SDL_AudioSpec w; memset(&w, 0, sizeof w);
    /* CONDUIT_BUFFER (launch.sh): frames a buffer, a power of two 128..4096 (512 by default); bigger
     * rides out a busy processor (the log's HINT says when), smaller answers sooner */
    int frames = 512;
    const char *bs = getenv("CONDUIT_BUFFER");
    if (bs && atoi(bs) > 0) {
        frames = 128;
        while (frames < 4096 && frames < atoi(bs)) frames *= 2;
    }
    w.freq = CD_SR; w.format = AUDIO_F32SYS; w.channels = 2; w.samples = (Uint16)frames;
    w.callback = capture ? in_cb : out_cb; w.userdata = &G.eng;
    return w;
}

/* the output to open: the one chosen, else the first USB playback device (the interface, so the
 * mix goes there and not to the speakers), else the system default (NULL) */
static const char *choose_output(void)
{
    if (G.out_name[0]) return G.out_name;
    int n = SDL_GetNumAudioDevices(0);
    for (int i = 0; i < n; i++) {
        const char *nm = SDL_GetAudioDeviceName(i, 0);
        if (ci_contains(nm, "usb")) return nm;
    }
    return NULL;
}

static int open_output(void)
{
    if (G.out_dev) { SDL_CloseAudioDevice(G.out_dev); G.out_dev = 0; perf_audio_closed(0); }
    SDL_AudioSpec w = want_spec(0), got;
    const char *want = choose_output();
    char wn[256]; snprintf(wn, sizeof wn, "%s", want ? want : "");
    G.out_dev = SDL_OpenAudioDevice(want, 0, &w, &got, 0);
    if (!G.out_dev && want) {
        toast(1, "Output '%s' unavailable, using default", wn);
        want = NULL;
        G.out_dev = SDL_OpenAudioDevice(NULL, 0, &w, &got, 0);
    }
    snprintf(G.out_open, sizeof G.out_open, "%s", G.out_dev ? (want ? wn : "System default") : "None");
    if (!G.out_dev) { perf_log("ERROR", "no audio output: %s", SDL_GetError()); return -1; }
    G.out_block = got.samples;
    perf_audio_open(0, got.freq, got.samples, got.channels, G.out_open);
    set_latency();
    SDL_PauseAudioDevice(G.out_dev, 0);
    return 0;
}

/* pick the device to open: explicit name, else first USB capture device */
static const char *choose_input(void)
{
    if (G.in_name[0]) return G.in_name;
    int n = SDL_GetNumAudioDevices(1);
    for (int i = 0; i < n; i++) {
        const char *nm = SDL_GetAudioDeviceName(i, 1);
        if (ci_contains(nm, "usb")) return nm;
    }
    return NULL;
}

static void open_input(int announce)
{
    if (G.in_dev) { SDL_CloseAudioDevice(G.in_dev); G.in_dev = 0; perf_audio_closed(1); }
    const char *want = choose_input();
    SDL_AudioSpec w = want_spec(1), got;
    G.in_dev = SDL_OpenAudioDevice(want, 1, &w, &got, 0);
    if (!G.in_dev && want) {
        if (announce) toast(1, "Couldn't open '%s', trying default", want);
        want = NULL;
        G.in_dev = SDL_OpenAudioDevice(NULL, 1, &w, &got, 0);
    }
    G.in_failed = !G.in_dev;
    snprintf(G.in_open, sizeof G.in_open, "%s", G.in_dev ? (want ? want : "System default") : "None");
    if (G.in_dev) {
        aud_lock();
        G.eng.in_block = got.samples;
        G.eng.in_restart = 1;
        aud_unlock();
        perf_audio_open(1, got.freq, got.samples, got.channels, G.in_open);
        set_latency();
        SDL_PauseAudioDevice(G.in_dev, 0);
        if (announce) toast(0, "Input: %s", G.in_open);
    } else if (announce) toast(1, "No capture device: %s", SDL_GetError());
}

/* cycle through [default, dev0..devN-1] */
static void cycle_device(int capture, int dir)
{
    char *cur = capture ? G.in_name : G.out_name;
    int n = SDL_GetNumAudioDevices(capture), idx = 0;
    if (n > MAX_DEVS) n = MAX_DEVS;
    for (int i = 0; i < n; i++)
        if (cur[0] && !strcmp(cur, SDL_GetAudioDeviceName(i, capture))) idx = i + 1;
    idx = (idx + dir + n + 1) % (n + 1);
    if (idx == 0) cur[0] = 0;
    else snprintf(cur, 256, "%s", SDL_GetAudioDeviceName(idx - 1, capture));
    if (capture) open_input(1);
    else { open_output(); toast(0, "Output: %s", G.out_open); }
}

/* ----------------------------------------------------------- actions */

static void begin_busy(void) { for (int k = 0; k < CD_TRACKS; k++) trk(k)->overdub = 0; G.eng.busy = 1; SDL_Delay(25); }
static void end_busy(void) { G.eng.busy = 0; }
static void draw(void);

static int any_recording(void)
{
    for (int k = 0; k < CD_TRACKS; k++) if (trk(k)->rec_state == ST_REC) return 1;
    return 0;
}

static void busy_note(const char *msg)
{
    perf_where(msg);   /* "Saving...": what a STALL was */
    perf_log("NOTE", "%s", msg);
    snprintf(G.toast, sizeof G.toast, "%s", msg);
    G.toast_until = SDL_GetTicks() + 5000; G.toast_bad = 0;
    if (G.ren) draw();
}

static void describe_len(char *o, size_t sz, int frames, double cyc)
{
    double bars = cyc > 0 ? frames / cyc : 0;
    if (cyc > 0 && fabs(bars * 4 - floor(bars * 4 + 0.5)) < 0.02) {
        if (bars < 0.9) snprintf(o, sz, "%s bar", bars < 0.4 ? "1/4" : "1/2");
        else snprintf(o, sz, "%.0f bar%s", bars, bars > 1.5 ? "s" : "");
    } else snprintf(o, sz, "%.1f s", frames / (double)CD_SR);
}

/* the mix (through the FX) and every track, from bar 1, to WAV files that
 * line up in a DAW */
/* 1: saved (saved.* says what) */
static int save_all(void)
{
    saved.n = 0;
    if (any_recording()) { toast(1, "Stop recording first"); return 0; }
    int have = 0;
    for (int k = 0; k < CD_TRACKS; k++) have += eng_track_has(&G.eng, k);
    if (!have) { toast(1, "Nothing recorded yet"); return 0; }
    busy_note("Saving...");
    char base[600], path[700];
    stamp_base(base, sizeof base, "mix");
    int bits = G.eng.p[P_SAVE_FMT] > 0.5f ? 32 : 16;
    begin_busy();
    Mixdown *m = calloc(1, sizeof *m);
    int n = m ? eng_mix_begin(&G.eng, m, MAX_SECONDS * CD_SR) : 0;
    WavOut *mw = NULL, *tw[CD_TRACKS] = { 0 };
    float *stems[CD_TRACKS] = { 0 }, *mix = NULL;
    int ok = n > 0, files = 0;
    if (ok) {
        snprintf(path, sizeof path, "%s_mix.wav", base);
        mw = wav_open(path, CD_SR, bits);
        mix = malloc(sizeof(float) * 2 * 4096);
        ok = mw && mix;
        for (int k = 0; ok && k < CD_TRACKS; k++)
            if (m->on[k]) {
                snprintf(path, sizeof path, "%s_t%d.wav", base, k + 1);
                tw[k] = wav_open(path, CD_SR, bits);
                stems[k] = malloc(sizeof(float) * 2 * 4096);
                ok = tw[k] && stems[k];
            }
    }
    for (int done = 0; ok && done < n; done += 4096) {
        int b = n - done < 4096 ? n - done : 4096;
        eng_mix_render(&G.eng, m, mix, stems, b);
        ok = wav_append(mw, mix, b) == 0;
        for (int k = 0; ok && k < CD_TRACKS; k++) if (tw[k]) ok = wav_append(tw[k], stems[k], b) == 0;
    }
    if (mw) { if (wav_close(mw, ok)) ok = 0; else files++; }
    for (int k = 0; k < CD_TRACKS; k++) {
        if (tw[k]) { if (wav_close(tw[k], ok)) ok = 0; else files++; }
        free(stems[k]);
    }
    free(mix);
    if (m) { if (n) eng_mix_end(m); free(m); }
    end_busy();
    sync();
    if (!ok) { toast(1, "Save failed: %s", n ? strerror(errno) : "out of memory?"); return 0; }
    char len[32]; describe_len(len, sizeof len, n, G.eng.tr.cyc);
    toast(0, "Saved the mix + %d track%s (%s): %s_*", files - 1, files == 2 ? "" : "s", len, strrchr(base, '/') + 1);
    scan_files();
    snprintf(saved.base, sizeof saved.base, "%s", base);
    snprintf(saved.sfx[saved.n++], 8, "mix");
    for (int k = 0; k < CD_TRACKS; k++) if (tw[k]) snprintf(saved.sfx[saved.n++], 8, "t%d", k + 1);
    return 1;
}

/* the selected track's loop window as it is (no FX) */
static int save_track(int k)
{
    Track *t = trk(k);
    saved.n = 0;
    if (t->rec_state == ST_REC) { toast(1, "Stop recording first (A)"); return 0; }
    if (t->len < 2) { toast(1, "Track %d is empty", k + 1); return 0; }
    char base[600], path[700], sfx[16]; snprintf(sfx, sizeof sfx, "t%d", k + 1);
    stamp_base(base, sizeof base, sfx);
    snprintf(path, sizeof path, "%s_%s.wav", base, sfx);
    begin_busy();
    int ls, le; eng_loop_range(&G.eng, k, &ls, &le);
    int bits = G.eng.p[P_SAVE_FMT] > 0.5f ? 32 : 16;
    int r = wav_write(path, t->buf + 2 * (size_t)ls, le - ls, CD_SR, bits);
    end_busy();
    if (r) { toast(1, "Save failed: %s", strerror(errno)); return 0; }
    toast(0, "Saved track %d: %s", k + 1, strrchr(path, '/') + 1); scan_files();
    snprintf(saved.base, sizeof saved.base, "%s", base);
    snprintf(saved.sfx[saved.n++], 8, "%.7s", sfx);
    return 1;
}

/* ---------------------------------------------- the name pop-up (after a save from the buttons) */

/* recordings/ itself first, then its folders, + NEW as SAMPLES<n>: brickio's samplefs (docs/samples.md there) */
static SfsPick np_pick;

/* name what was just saved, and the folder in recordings/ it goes in (what it is in now: recordings/ itself) */
static void name_open(void)
{
    if (!saved.n) return;
    sfs_pick_scan(&np_pick, G.rec_dir, "RECORDINGS", "SAMPLES");
    char nm[NP_NAME_MAX + 1];
    sfs_stamp_name(nm, sizeof nm, "TAKE", time(NULL));
    char title[64];
    if (saved.n == 1) snprintf(title, sizeof title, "NAME THE SAVED TRACK %s", saved.sfx[0] + 1);
    else snprintf(title, sizeof title, "NAME THE SAVED MIX + %d TRACK%s", saved.n - 1, saved.n == 2 ? "" : "S");
    sfs_pick_open(&np_pick, title, nm, 0);
}

/* move and rename what was saved: <folder>/<NAME>_<sfx>.wav (NAME-2 ... when that's taken) */
static void name_saved(void)
{
    char nm[NP_NAME_MAX + 1], sub[NP_NAME_MAX + 1], dir[SFS_PATH], err[128] = "";
    if (!saved.n) return;
    int r = sfs_pick_result(&np_pick, nm, sizeof nm, dir, sizeof dir, sub, sizeof sub, NULL, NULL);
    if (r) { toast(1, "Can't make the folder: %s", strerror(r)); return; }
    if (!*nm) return;
    /* a name none of the files takes yet */
    char tails[CD_TRACKS + 1][16], name[NP_NAME_MAX + 1];
    const char *tl[CD_TRACKS + 1];
    for (int j = 0; j < saved.n; j++) { snprintf(tails[j], sizeof tails[j], "_%s.wav", saved.sfx[j]); tl[j] = tails[j]; }
    if (sfs_free_name(dir, nm, tl, saved.n, name, sizeof name)) { toast(1, "%s is taken there", nm); return; }
    int moved = 0;
    for (int j = 0; j < saved.n; j++) {
        char from[700];
        snprintf(from, sizeof from, "%s_%s.wav", saved.base, saved.sfx[j]);
        int e = sfs_move(from, dir, name, tails[j], NULL, 0);
        if (!e) moved++;
        else if (!*err) snprintf(err, sizeof err, "%s", strerror(e));
    }
    sync();
    saved.n = 0;
    scan_files();
    if (*err) toast(1, "Moved %d file%s, then: %s", moved, moved == 1 ? "" : "s", err);
    else toast(0, "Saved as %s%s%s_*", sub, *sub ? "/" : "", name);
}

/* the buttons while the name pop-up is up (MENU cancels, as B) */
static void session_save(void);
static void name_button(int a)
{
    static const int map[A_N] = { [A_UP] = NP_UP + 1, [A_DOWN] = NP_DOWN + 1, [A_LEFT] = NP_LEFT + 1,
                                  [A_RIGHT] = NP_RIGHT + 1, [A_A] = NP_A + 1, [A_B] = NP_B + 1, [A_X] = NP_X + 1,
                                  [A_Y] = NP_Y + 1, [A_L1] = NP_L1 + 1, [A_R1] = NP_R1 + 1, [A_START] = NP_START + 1,
                                  [A_SEL] = NP_SELECT + 1, [A_MENU] = NP_B + 1 };
    if (a < 0 || a >= A_N || !map[a]) return;
    int r = np_button(map[a] - 1);
    if (G.np_sess) {
        if (r == NP_SAVED || r == NP_CANCELLED) G.np_sess = 0;
        if (r == NP_SAVED) session_save();
        return;
    }
    if (r == NP_SAVED) name_saved();
    else if (r == NP_CANCELLED) { saved.n = 0; toast(0, "Kept as saved (in recordings/)"); }
}

/* what is printed into a track's take already mustn't be done to it again */
static void track_printed(Track *t)
{
    t->p[P_MUTE] = t->p[P_PITCH] = t->p[P_FINE] = t->p[P_REVERSE] = t->p[P_PAN] = t->p[P_VERB_SEND] = 0;
    t->p[P_VOLUME] = 1; t->p[P_SC_MODE] = SC_OFF;
    eng_reset_track_tone(t->p);
}

/* print the mix (with its FX) into track k; the tracks that went into it are muted */
/* resample a master scatter mosaic: what was heard, the last whole
 * patterns up to the bar line (a mosaic that feeds back or evolves can't be
 * rendered again) */
static int resample_mosaic(int k)
{
    Engine *e = &G.eng;
    if (e->p[P_MSC_MODE] < 0.5f || !(e->p[P_MSC_FB] > 0.005f || e->p[P_MSC_FREEZE] >= 0.5f || e->p[P_MSC_EVOLVE] > 0.005f))
        return 0;
    Track *t = trk(k);
    float *b = malloc(sizeof(float) * 2 * (size_t)t->cap);
    if (!b) { toast(1, "Resample failed (out of memory?)"); return 1; }
    aud_lock();
    int n = eng_msc_capture(e, b, t->cap);
    if (n > 0) {
        for (int j = 0; j < CD_TRACKS; j++) if (j != k && trk(j)->playing) trk(j)->p[P_MUTE] = 1;
        track_printed(t);
        eng_set_buffer(e, k, b, n);
        float glue = e->p[P_GLUE], ga = e->p[P_GLUE_ATT], gr = e->p[P_GLUE_REL];   /* it comes after the mosaic: not in what was kept */
        eng_reset_fx_params(e->p);
        e->p[P_GLUE] = glue; e->p[P_GLUE_ATT] = ga; e->p[P_GLUE_REL] = gr;
        fx_reset(&e->fx, e->p);
        e->p[P_MSC_MODE] = SC_OFF; e->p[P_MSC_FREEZE] = 0;
        t->playing = 1;
    }
    aud_unlock();
    free(b);
    if (n > 0) toast(0, "Mosaic resampled into track %d: %.0f bar%s as heard (FX and master scatter off, the others muted)",
                     k + 1, n / e->tr.cyc, n / e->tr.cyc > 1.5 ? "s" : "");
    else toast(1, "Nothing to resample yet: the mosaic needs a whole pattern first");
    return 1;
}

static void resample(int k)
{
    if (any_recording()) { toast(1, "Stop recording first"); return; }
    if (resample_mosaic(k)) return;
    busy_note("Rendering...");
    begin_busy();
    Mixdown *m = calloc(1, sizeof *m);
    int n = m ? eng_mix_begin(&G.eng, m, trk(k)->cap) : 0;
    float *b = n ? malloc(sizeof(float) * 2 * (size_t)n) : NULL;
    if (b) for (int done = 0; done < n; done += 4096) {
        int c = n - done < 4096 ? n - done : 4096;
        eng_mix_render(&G.eng, m, b + 2 * (size_t)done, NULL, c);
    }
    int used[CD_TRACKS] = { 0 };
    if (m) { for (int j = 0; j < CD_TRACKS; j++) used[j] = m->on[j] && !(m->mute[j]); if (n) eng_mix_end(m); free(m); }
    end_busy();
    if (!n) { toast(1, "Nothing to resample"); return; }
    if (!b) { toast(1, "Resample failed (out of memory?)"); return; }
    aud_lock();
    for (int j = 0; j < CD_TRACKS; j++) if (used[j] && j != k) trk(j)->p[P_MUTE] = 1;
    Track *t = trk(k);
    track_printed(t);
    G.eng.p[P_MSC_MODE] = SC_OFF;   /* (the mix's scatter is printed in too) */
    eng_set_buffer(&G.eng, k, b, n);
    eng_reset_fx_params(G.eng.p);
    fx_reset(&G.eng.fx, G.eng.p);
    t->playing = 1;
    aud_unlock();
    free(b);
    toast(0, "Mix resampled into track %d (FX reset, the others muted)", k + 1);
}

static void load_file(int i)
{
    if (i < 0 || i >= G.nfiles) return;
    char path[800]; snprintf(path, sizeof path, "%s/%s", G.rec_dir, G.files[i]);
    Track *t = trk(G.sel);
    if (t->rec_state == ST_REC) { toast(1, "Track %d is recording", G.sel + 1); return; }
    int n; float *b = wav_read(path, CD_SR, t->cap, &n);
    if (!b) { toast(1, "Can't read %s", G.files[i]); return; }
    aud_lock();
    eng_set_buffer(&G.eng, G.sel, b, n);
    aud_unlock();
    free(b);
    eng_play_toggle(&G.eng, G.sel);
    toast(0, "Track %d: %s (%.1fs)", G.sel + 1, G.files[i], n / (double)CD_SR);
}

static const char *wait_text(void)
{
    static const char *const w[] = { "now", "on the next beat", "on the next bar", "with the next 2 bars", "with the next 4 bars" };
    return w[(int)G.eng.p[P_WAIT]];
}

/* a switch pressed: *p to v, now or when Buttons wait says (k CD_TRACKS: the master's). 0: it was done at once */
static int switch_to(int k, int what, float *p, float v, const char *name)
{
    int r = eng_later(&G.eng, k, what, v);
    if (!r) { *p = v; return 0; }
    char who[24] = "Master"; if (k < CD_TRACKS) snprintf(who, sizeof who, "Track %d", k + 1);
    if (r == 2) toast(0, "%s %s: stays %s", who, name, *p > 0.f ? "on" : "off");
    else toast(0, "%s %s %s: %s", who, name, v > 0.f ? "on" : "off", wait_text());
    return r;
}

static void play_press(int k)
{
    int r = eng_later(&G.eng, k, LT_PLAY, 0);
    if (!r) eng_play_toggle(&G.eng, k);
    else if (r == 2) toast(0, "Track %d %s", k + 1, trk(k)->playing ? "plays on" : "stays stopped");
    else toast(0, "Track %d %s: %s", k + 1, trk(k)->playing ? "stops" : "plays", wait_text());
}

static void play_all(void)
{
    int any = 0, all[CD_TRACKS], n = 0, waiting = 0, r = 0;
    for (int k = 0; k < CD_TRACKS; k++) any |= trk(k)->playing;
    for (int k = 0; k < CD_TRACKS; k++)
        if (trk(k)->len > 0 && trk(k)->rec_state != ST_REC && trk(k)->playing == any) {
            all[n++] = k; waiting += trk(k)->later.on >> LT_PLAY & 1;
        }
    for (int i = 0; i < n; i++) {
        if (waiting && waiting < n && (trk(all[i])->later.on >> LT_PLAY & 1)) { r = 1; continue; }   /* one of them waits already */
        int l = eng_later(&G.eng, all[i], LT_PLAY, 0);
        if (l) r = l; else eng_play_toggle(&G.eng, all[i]);
    }
    if (r == 2) toast(0, any ? "All tracks play on" : "All tracks stay stopped");
    else if (r) toast(0, "All tracks %s: %s", any ? "stop" : "play", wait_text());
    else toast(0, any ? "All tracks stopped" : "All tracks playing");
}

static void undid(int k, int u, int left, int redo)
{
    const char *re = redo ? "re" : "un", *what = u == UNDO_ERASE ? (redo ? "erased again" : "loop back (stopped), B plays it")
        : u == UNDO_TAKE ? "take" : u == UNDO_PASTE ? "copy" : "overdub";
    if (!u) toast(1, "Track %d: nothing to %sdo", k + 1, re);
    else toast(0, "Track %d: %s%s%s (%d more)", k + 1, u == UNDO_ERASE ? "" : re, u == UNDO_ERASE ? "" : "did ", what, left);
}

static void do_undo(int k)
{
    aud_lock();
    int u = eng_undo(&G.eng, k), left = eng_undo_count(&G.eng, k);
    aud_unlock();
    undid(k, u, left, 0);
}

static void do_redo(int k)
{
    aud_lock();
    int u = eng_redo(&G.eng, k), left = eng_redo_count(&G.eng, k);
    aud_unlock();
    undid(k, u, left, 1);
}

/* a track that is free to be given another take: any overdub on it stopped, and its last frames written */
static int settle(int k)
{
    Track *t = trk(k);
    if (t->rec_state == ST_REC) { toast(1, "Track %d is recording", k + 1); return 0; }
    if (t->overdub) { t->overdub = 0; SDL_Delay(30); }
    return 1;
}

static void do_multiply(int k)
{
    Take n;
    if (!settle(k)) return;
    int r = eng_take_double(&G.eng, k, &n);
    if (r == -1) toast(1, "Track %d can't be longer (%d s at most)", k + 1, MAX_SECONDS);
    else if (r == -2) toast(1, "Track %d's window is too short to double", k + 1);
    else if (r != 1) toast(1, "Track %d: nothing to double", k + 1);
    else {
        aud_lock(); eng_take_put(&G.eng, k, &n); aud_unlock();
        int ls, le; eng_loop_range(&G.eng, k, &ls, &le);
        char len[32]; describe_len(len, sizeof len, le - ls, eng_track_synced(&G.eng, k) ? trk(k)->cyc_rec : 0);
        toast(0, "Track %d twice as long: %s", k + 1, len);
    }
}

/* once: the track picked up; again on another track: a copy of it put there */
static void do_copy(int k)
{
    if (!G.copy_k || SDL_GetTicks() > G.copy_until) {
        if (!eng_track_has(&G.eng, k)) { toast(1, "Track %d: nothing to copy", k + 1); return; }
        G.copy_k = k + 1; G.copy_until = SDL_GetTicks() + 20000;
        toast(0, "Track %d picked up: go to another track, START+Y puts a copy there", k + 1);
        return;
    }
    int from = G.copy_k - 1;
    G.copy_k = 0;
    if (from == k) { toast(0, "Copy put away"); return; }
    if (!settle(from) || !settle(k)) return;
    Take n;
    if (eng_take_copy(&G.eng, from, &n) != 1) { toast(1, "Nothing left to copy on track %d", from + 1); return; }
    aud_lock(); eng_take_put(&G.eng, k, &n); aud_unlock();
    toast(0, "Track %d copied to track %d", from + 1, k + 1);
}

static void do_swap(int k, int dir)
{
    int o = k + dir;
    if (o < 0 || o >= CD_TRACKS) return;
    aud_lock();
    int r = eng_swap(&G.eng, k, o);
    aud_unlock();
    if (!r) { toast(1, "Stop recording first"); return; }
#define SWAPF(a) do { float x_ = G.a[k]; G.a[k] = G.a[o]; G.a[o] = x_; } while (0)
    SWAPF(send_mem); SWAPF(verb_mem); SWAPF(sc_mem);
#undef SWAPF
    /* what is on its way between tracks goes with them */
    if (G.copy_k == k + 1) G.copy_k = o + 1; else if (G.copy_k == o + 1) G.copy_k = k + 1;
    if (G.cap_to == k) G.cap_to = o; else if (G.cap_to == o) G.cap_to = k;   /* (G.cap.trk stays: the input it was played on) */
    if (G.sel == k) G.sel = o;
    toast(0, "Tracks %d and %d changed places", k + 1, o + 1);
}

/* what was just played, as a loop: into the selected track when it's empty, else the first one that is
 * (each track hears its own input Per track: then always the selected one). It can take a moment for the last of
 * it to come in: capture_tick puts it there */
static void do_capture(int k)
{
    if (G.cap_on) return;
    if (!G.eng.trk_in && trk(k)->len > 1)
        for (int j = 0; j < CD_TRACKS; j++) if (trk(j)->len < 2 && trk(j)->rec_state == ST_IDLE) { k = j; break; }
    if (trk(k)->rec_state == ST_REC) { toast(1, "Track %d is recording", k + 1); return; }
    aud_lock();
    G.cap_on = eng_capture_ask(&G.eng, k, 1 << (int)G.eng.p[P_CAP_BARS], &G.cap);
    aud_unlock();
    G.cap_to = k;
    if (!G.cap_on) toast(1, "Nothing to capture yet");
}

static void capture_tick(void)
{
    if (!G.cap_on || !eng_capture_ready(&G.eng, &G.cap)) return;
    G.cap_on = 0;
    int k = G.cap_to;
    Take n;
    if (!settle(k)) return;
    if (!eng_capture_take(&G.eng, &G.cap, &n)) { toast(1, "Nothing to capture: the input was silent"); return; }
    int len = n.len - (n.synced ? CD_XFADE : 0);
    aud_lock(); eng_take_put(&G.eng, k, &n); aud_unlock();
    G.sel = k;
    char ls[32]; describe_len(ls, sizeof ls, len, G.cap.bars ? G.cap.cyc : 0);
    toast(0, "Captured %s into track %d (SELECT+B takes it back)", ls, k + 1);
}

/* the bar from a set tempo, going on at the loop's own when there is one */
static int first_take(void)
{
    for (int k = 0; k < CD_TRACKS; k++)
        if (trk(k)->rec_state == ST_REC && trk(k)->rec_first) { toast(1, "This loop is setting the bar: finish it first"); return 1; }
    return 0;
}

static int tempo_on(void)
{
    Engine *e = &G.eng;
    if (e->p[P_TEMPO_ON] > 0.5f) return 1;
    if (first_take()) return 0;
    if (e->tr.cyc > 0 && eng_bar_used(e)) {
        double bpm = 60.0 * CD_SR * (int)e->p[P_BEATS] / e->tr.cyc;
        if (bpm < PD[P_TEMPO].min || bpm > PD[P_TEMPO].max) { toast(1, "The loop's bar is %.1f BPM: change Beats per bar first", bpm); return 0; }
        e->p[P_TEMPO] = (float)bpm;
    }
    e->p[P_TEMPO_ON] = 1;
    return 1;
}

static void do_tap(void)
{
    Engine *e = &G.eng;
    Uint32 now = G.ev_ms ? G.ev_ms : SDL_GetTicks();
    if (e->tr.following) { toast(1, "The tempo comes from the MIDI clock"); return; }
    if (e->p[P_TEMPO_ON] < 0.5f && first_take()) return;
    if (G.ntap && now - G.tap[G.ntap - 1] > 2500) G.ntap = 0;
    if (G.ntap == 8) { memmove(G.tap, G.tap + 1, sizeof G.tap - sizeof G.tap[0]); G.ntap--; }
    G.tap[G.ntap++] = now;
    if (G.ntap < 4 || now == G.tap[0]) { toast(0, "Tap tempo: %d", G.ntap); return; }
    float bpm = 60000.f * (float)(G.ntap - 1) / (float)(now - G.tap[0]);
    e->p[P_TEMPO] = clamp_param(P_TEMPO, floorf(bpm * 10 + 0.5f) / 10); e->p[P_TEMPO_ON] = 1;
    toast(0, "Tempo %.1f BPM", e->p[P_TEMPO]);
}

static void scene_recall(int i)
{
    if (!eng_scene_recall(&G.eng, i)) toast(1, "Scene %d is empty (MIX page: X keeps the mix there)", i + 1);
    else {
        char over[40] = ""; int g = (int)G.eng.p[P_SCENE_GLIDE];
        if (g) snprintf(over, sizeof over, ", o%s", L_GLIDE[g] + 1);
        toast(0, "Scene %d%s%s", i + 1, G.eng.p[P_SCENE_WHEN] < 0.5f && G.eng.tr.running ? " on the next bar" : "", over);
    }
}

static void scene_store(int i)
{
    aud_lock(); eng_scene_store(&G.eng, i); aud_unlock();
    toast(0, "The mix kept as scene %d", i + 1);
}

static void scene_step(int dir)
{
    int at = G.eng.scene_req >= 0 ? G.eng.scene_req : G.eng.scene_cur;
    if (at < 0) at = dir > 0 ? CD_SCENES - 1 : 0;
    for (int n = 0; n < CD_SCENES; n++) {
        at = (at + dir + CD_SCENES) % CD_SCENES;
        if (G.eng.scene[at].used) { scene_recall(at); return; }
    }
    toast(1, "No scenes yet (START+R2 keeps the mix as one)");
}

/* ------------------------------------------------------------ sessions */

/* a session's folder, and whether there is one in it */
static void sess_dir(char *o, size_t n, const char *name) { snprintf(o, n, "%s/%s", sess_root(), name); }
static int sess_there(const char *name)
{
    char d[700], p[720]; sess_dir(d, sizeof d, name); snprintf(p, sizeof p, "%s/session.txt", d);
    return !access(p, F_OK);
}
static int sess_own(const char *name) { return !strcmp(name, SESS_AUTO) || !strcmp(name, SESS_LAST); }   /* the autosave's */

static int any_take(void) { for (int k = 0; k < CD_TRACKS; k++) if (trk(k)->len > 1) return 1; return 0; }

static void session_ask(void)
{
    if (any_recording()) { toast(1, "Stop recording first"); return; }
    if (!any_take()) { toast(1, "Nothing recorded yet"); return; }
    char nm[NP_NAME_MAX + 1];
    if (*G.sess_name) snprintf(nm, sizeof nm, "%s", G.sess_name);
    else sfs_stamp_name(nm, sizeof nm, "SET", time(NULL));
    NpOpen o = { .title = "SAVE THE SESSION AS", .name = nm };
    np_open(&o);
    G.np_sess = 1;
}

static void session_save(void)
{
    char nm[NP_NAME_MAX + 1] = "", to[NP_NAME_MAX + 8], dir[700], nf[NP_NAME_MAX + 1]; int fo;
    np_result(nm, sizeof nm, &fo, nf, sizeof nf);
    if (!*nm) return;
    /* its own name again: saved over. Another session's (or the autosave's): the next free one */
    snprintf(to, sizeof to, "%s", nm);
    sess_dir(dir, sizeof dir, to);
    for (int i = 2; i < 1000 && (sess_own(to) || (strcmp(to, G.sess_name) && !access(dir, F_OK))); i++) {
        char num[8]; snprintf(num, sizeof num, "-%d", i % 1000);
        snprintf(to, sizeof to, "%.*s%s", NP_NAME_MAX - (int)strlen(num), nm, num);
        sess_dir(dir, sizeof dir, to);
    }
    for (int k = 0; k < CD_TRACKS; k++) if (!settle(k)) return;
    busy_note("Saving the session...");
    mkdirs(sess_root());
    SessSnap *s = malloc(sizeof *s);
    if (!s) { toast(1, "Save failed: out of memory"); return; }
    aud_lock(); sess_snap(&G.eng, s); aud_unlock();
    int n = 0; double t0 = eng_clock();
    int r = sess_write(&G.eng, s, dir, &n);
    free(s);
    if (r) { toast(1, "Save failed: %s", r < 0 ? "a loop changed meanwhile, try again" : strerror(r)); return; }
    snprintf(G.sess_name, sizeof G.sess_name, "%.*s", NP_NAME_MAX, to);
    perf_log("NOTE", "session: %d loop%s written in %.1f s", n, n == 1 ? "" : "s", eng_clock() - t0);
    toast(0, "Session saved: %s", to);
    scan_files();
}

static int session_open(const char *name)
{
    for (int k = 0; k < CD_TRACKS; k++) if (!settle(k)) return 0;
    char dir[700]; sess_dir(dir, sizeof dir, name);
    busy_note("Opening the session...");
    SessLoad *l = malloc(sizeof *l);
    int r = l ? sess_read(&G.eng, dir, l) : ENOMEM;
    if (l && r == ENOMEM) {
        /* the undo steps go when it opens: their memory may be enough */
        aud_lock(); for (int k = 0; k < CD_TRACKS; k++) eng_forget(&G.eng, k); aud_unlock();
        eng_ui_tick(&G.eng);
        r = sess_read(&G.eng, dir, l);
    }
    if (r) {
        if (r == ENOMEM) toast(1, "Not enough memory to open %s: restart Conduit, then open it first", name);
        else toast(1, "Can't open %s: %s", name, r == EINVAL ? "it isn't whole" : strerror(r));
        free(l);
        return 0;
    }
    int n = l->tracks;
    G.cap_on = G.copy_k = 0;
    aud_lock(); sess_put(&G.eng, l); aud_unlock();
    free(l);
    if (!sess_own(name)) snprintf(G.sess_name, sizeof G.sess_name, "%.*s", NP_NAME_MAX, name);
    else G.sess_name[0] = 0;
    toast(0, "Session %s: %d track%s, START plays", name, n, n == 1 ? "" : "s");
    return 1;
}



/* the autosave: twenty seconds after the last one, when something changed and nothing is being recorded. An empty
 * looper isn't kept, so erasing everything leaves the last one there */
static void auto_tick(void)
{
    Uint32 now = SDL_GetTicks();
    if ((Sint32)(now - G.auto_next) < 0) return;
    G.auto_next = now + 1000;
    if (G.eng.p[P_AUTOSAVE] < 0.5f || !any_take()) return;
    if (!G.auto_on) {
        mkdirs(sess_root());
        G.auto_on = 1;
        sess_auto_begin(&G.eng, sess_root());
    }
    int err; float secs;
    if (sess_auto_result(&err, &secs)) {
        if (err > 0) {
            if (!G.auto_said) toast(1, "Autosave failed: %s", strerror(err));
            else perf_log("ERROR", "autosave failed: %s", strerror(err));
            G.auto_said = 1; G.auto_next = now + 60000;
            return;
        }
        if (!err) { perf_log("NOTE", "autosave: the session kept in %.1f s", secs); G.auto_said = 0; }
        G.auto_next = now + (err ? 5000 : 20000);
        return;
    }
    if (!sess_steady(&G.eng) || !sess_auto_due(&G.eng)) return;
    static SessSnap s;
    aud_lock(); sess_snap(&G.eng, &s); aud_unlock();
    sess_auto_save(&s);
}

/* closing, the audio stopped: what hasn't been kept yet */
static void auto_close(void)
{
    if (!G.auto_on) return;
    static SessSnap s;
    sess_snap(&G.eng, &s);
    int keep = G.eng.p[P_AUTOSAVE] > 0.5f && sess_any(&s);
    if (keep) { perf_where("keeping the session"); perf_log("NOTE", "keeping the session"); }
    sess_auto_end(keep ? &s : NULL);
}

/* the X/Y mix: each track's gain from the point. Bilinear corner weights,
 * each over the largest, so the nearest corner stays at its own volume
 * (the middle is the mix as it was) and the far ones fade (square root:
 * equal power along an edge) */
static void xy_gains(float x, float y, float g[CD_TRACKS])
{
    float u = (x + 1) * 0.5f, v = (y + 1) * 0.5f;
    u = u < 0 ? 0 : u > 1 ? 1 : u; v = v < 0 ? 0 : v > 1 ? 1 : v;
    float w[CD_TRACKS] = { (1 - u) * (1 - v), u * (1 - v), (1 - u) * v, u * v }, mx = 0;
    for (int k = 0; k < CD_TRACKS; k++) if (w[k] > mx) mx = w[k];
    for (int k = 0; k < CD_TRACKS; k++) g[k] = mx > 0 ? sqrtf(w[k] / mx) : 1.f;
}

static void xy_apply(void)
{
    float g[CD_TRACKS];
    xy_gains(G.xy_px, G.xy_py, g);
    for (int k = 0; k < CD_TRACKS; k++) trk(k)->xy = G.xy_on ? g[k] : 1.f;
}

static void xy_toggle(void)
{
    G.xy_on = !G.xy_on;
    if (G.xy_on && G.bend_on) { trk(G.bend_trk)->bend = 0.f; G.bend_on = 0; }
    for (int i = 0; i < 4; i++) G.flick[i] = 1;   /* a stick held over doesn't flick when it's switched off */
    xy_apply();
    toast(0, G.xy_on ? "Sticks: X/Y mix (1 2 / 3 4 in the corners; SELECT+left centres it)"
                     : "Sticks: window and bend (X/Y mix off, every track back to its volume)");
}

static void xy_centre(void)
{
    G.xy_x = G.xy_y = 0.f;
    if (!G.xy_on) { toast(0, "X/Y mix centred (SELECT+right switches it on)"); return; }
    toast(0, "X/Y mix centred");
}

static void do_action(int act, int k)
{
    Track *t = trk(k);
    switch (act) {
    case ACT_REC: eng_rec_button(&G.eng, k); break;
    case ACT_PLAY: play_press(k); break;
    case ACT_DUB: eng_overdub_toggle(&G.eng, k); break;
    case ACT_ERASE:
        if (t->len > 0 || t->rec_state != ST_IDLE) { eng_erase(&G.eng, k); toast(0, "Track %d erased", k + 1); }
        break;
    case ACT_UNDO: do_undo(k); break;
    case ACT_REDO: do_redo(k); break;
    case ACT_CAPTURE: do_capture(k); break;
    case ACT_MULTIPLY: do_multiply(k); break;
    case ACT_COPY: do_copy(k); break;
    case ACT_SWAP_UP: do_swap(k, -1); break;
    case ACT_SWAP_DOWN: do_swap(k, 1); break;
    case ACT_TAP: do_tap(); break;
    case ACT_SCENE_PREV: scene_step(-1); break;
    case ACT_SCENE_NEXT: scene_step(1); break;
    case ACT_SCENE: scene_recall(k); break;
    case ACT_SCENE_SET: scene_store(k); break;
    case ACT_REVERSE: switch_to(k, LT_REVERSE, &t->p[P_REVERSE], t->p[P_REVERSE] > 0.5f ? 0.f : 1.f, "reverse"); break;
    case ACT_MUTE:
        if (switch_to(k, LT_MUTE, &t->p[P_MUTE], t->p[P_MUTE] > 0.5f ? 0.f : 1.f, "mute")) break;
        toast(0, "Track %d %s", k + 1, t->p[P_MUTE] > 0.5f ? "muted" : "unmuted");
        break;
    case ACT_NEXT: G.sel = (G.sel + 1) % CD_TRACKS; break;
    case ACT_PREV: G.sel = (G.sel + CD_TRACKS - 1) % CD_TRACKS; break;
    case ACT_SEL: G.sel = k; break;
    case ACT_SAVE_ALL: save_all(); break;
    case ACT_SAVE_TRACK: save_track(k); break;
    case ACT_RESAMPLE: resample(k); break;
    case ACT_PLAY_ALL: play_all(); break;
    case ACT_FX:
        if (t->p[P_FX_SEND] > 0.f) G.send_mem[k] = t->p[P_FX_SEND];
        if (switch_to(k, LT_FX, &t->p[P_FX_SEND], t->p[P_FX_SEND] > 0.f ? 0.f : G.send_mem[k] > 0.f ? G.send_mem[k] : 1.f, "FX send")) break;
        toast(0, "Track %d FX send %s", k + 1, t->p[P_FX_SEND] > 0.f ? "on" : "off (dry)");
        break;
    case ACT_XY: xy_toggle(); break;
    case ACT_SCATTER:
        if (t->p[P_SC_MODE] >= 0.5f) G.sc_mem[k] = t->p[P_SC_MODE];
        if (switch_to(k, LT_SCATTER, &t->p[P_SC_MODE], t->p[P_SC_MODE] >= 0.5f ? SC_OFF : G.sc_mem[k] >= 0.5f ? G.sc_mem[k] : SC_SCATTER, "scatter")) break;
        toast(0, "Track %d scatter: %s", k + 1, L_SCAT[(int)t->p[P_SC_MODE]]);
        break;
    case ACT_MSC: {
        float *m = &G.eng.p[P_MSC_MODE];
        if (*m >= 0.5f) G.msc_mem = *m;
        if (switch_to(CD_TRACKS, LT_SCATTER, m, *m >= 0.5f ? SC_OFF : G.msc_mem >= 0.5f ? G.msc_mem : SC_SCATTER, "scatter")) break;
        toast(0, "Master scatter: %s%s", L_SCAT[(int)*m], *m >= 0.5f && !G.eng.tr.running ? "  (waits for the bar)" : "");
        break;
    }
    case ACT_MSC_FREEZE:
        G.eng.p[P_MSC_FREEZE] = G.eng.p[P_MSC_FREEZE] >= 0.5f ? 0.f : 1.f;
        toast(0, "Master scatter: %s", G.eng.p[P_MSC_FREEZE] >= 0.5f
              ? (G.eng.p[P_MSC_MODE] >= 0.5f ? "frozen (no more of the mix)" : "freeze (once it's on)") : "freeze off");
        break;
    case ACT_MSC_NEXT:
        G.eng.p[P_MSC_VAR] = (float)(((int)G.eng.p[P_MSC_VAR] + 1) % 1000);
        toast(0, "Master scatter: variation %d", (int)G.eng.p[P_MSC_VAR]);
        break;
    case ACT_SC_NEXT:
        t->p[P_SC_VAR] = (float)(((int)t->p[P_SC_VAR] + 1) % 1000);
        toast(0, "Track %d scatter: variation %d", k + 1, (int)t->p[P_SC_VAR]);
        break;
    case ACT_VERB:
        if (t->p[P_VERB_SEND] > 0.f) G.verb_mem[k] = t->p[P_VERB_SEND];
        if (switch_to(k, LT_VERB, &t->p[P_VERB_SEND], t->p[P_VERB_SEND] > 0.f ? 0.f : G.verb_mem[k] > 0.f ? G.verb_mem[k] : 0.5f, "reverb send")) break;
        toast(0, "Track %d reverb send %s", k + 1, t->p[P_VERB_SEND] > 0.f ? "on" : "off");
        break;
    }
}

/* ------------------------------------------------ the loop window */

static void win_set(Track *t, float s, float z)
{
    float zmin = t->len > 0 ? fmaxf(1.f / 256, (float)(CD_SR / 50) / t->len) : 1.f / 256;
    if (z < zmin) z = zmin;
    if (z > 1) z = 1;
    if (s < 0) s = 0;
    if (s > 1 - z) s = 1 - z;
    t->p[P_LOOP_START] = s; t->p[P_LOOP_END] = s + z;
}

static void live_set(int what, int k, float v)   /* v 0..1 (bend: 0.5 = none) */
{
    Track *t = trk(k);
    float s = t->p[P_LOOP_START], z = t->p[P_LOOP_END] - s;
    switch (what) {
    case LIVE_WPOS: win_set(t, v * (1 - z), z); break;
    case LIVE_WSIZE: {
        /* 1/64 .. the whole track; synced tracks in halves, so the window stays in time */
        float e = (1 - v) * 6;
        z = eng_track_synced(&G.eng, k) ? powf(2.f, -floorf(e + 0.5f)) : powf(2.f, -e);
        win_set(t, s, z);
        break;
    }
    case LIVE_BEND: {
        float d = v - 0.5f;
        t->bend = fabsf(d) < 0.01f ? 0.f : d * 24.f;
        break;
    }
    case LIVE_DIR: eng_later_drop(&G.eng, k, P_REVERSE); t->p[P_REVERSE] = v < 0.5f ? 1.f : 0.f; break;
    case LIVE_MIX_X: case LIVE_MIX_Y:
        if (what == LIVE_MIX_X) G.xy_x = v * 2 - 1; else G.xy_y = v * 2 - 1;
        if (!G.xy_on) xy_toggle();
        break;
    }
}

/* a setting changed by hand, from the buttons or MIDI (track k's, or the mix's) */
static void set_param(int id, int k, float v)
{
    float *p = id < P_TRACK_N ? trk(k)->p : G.eng.p;
    v = clamp_param(id, v);
    if (id == P_TEMPO_ON && v > 0.5f) { tempo_on(); return; }   /* it takes over the loops' own tempo */
    if (id == P_LOOP_START && v > p[P_LOOP_END] - 0.001f) v = p[P_LOOP_END] - 0.001f;
    if (id == P_LOOP_END && v < p[P_LOOP_START] + 0.001f) v = p[P_LOOP_START] + 0.001f;
    p[id] = v < PD[id].min ? PD[id].min : v;
    eng_later_drop(&G.eng, k, id);   /* by hand now: not again on the bar */
}

/* ------------------------------------------------------------- MIDI */

static void midi_apply(int i, const MidiMsg *m)
{
    Target *g = &G.tg[i];
    Bind *b = &G.bind[i];
    int k = g->trk >= 0 ? g->trk : G.sel;
    float v = m->type == MM_PB ? m->val / 16383.f : m->val / 127.f;
    int on = m->type == MM_NOTE ? 1 : m->type == MM_NOTE_OFF ? 0 : v >= 0.5f;
    int rise = on && !b->hi;
    b->hi = (uint8_t)on;
    switch (g->kind) {
    case MT_ACT: if (rise) do_action(g->id, k); break;
    case MT_PARAM: {
        const ParamDesc *d = &PD[g->id];
        float cur = g->id < P_TRACK_N ? trk(k)->p[g->id] : G.eng.p[g->id];
        if (m->type == MM_NOTE || m->type == MM_NOTE_OFF) {
            /* a pad steps through a switch's values */
            if (rise && d->kind == K_ENUM) set_param(g->id, k, (float)(((int)cur + 1) % ((int)d->max + 1)));
            else if (rise && g->id == P_FX_SEND) do_action(ACT_FX, k);   /* a pad switches the send */
            else if (rise && g->id == P_VERB_SEND) do_action(ACT_VERB, k);
        } else {
            float x = d->min + v * (d->max - d->min);
            if (d->kind == K_ENUM || d->kind == K_INT) x = floorf(x + 0.5f);
            set_param(g->id, k, x);
        }
        break;
    }
    case MT_LIVE:
        if (m->type == MM_NOTE || m->type == MM_NOTE_OFF) { if (rise && g->id == LIVE_DIR) do_action(ACT_REVERSE, k); }
        else live_set(g->id, k, v);
        break;
    }
}

static void midi_tick(void)
{
    MidiMsg m;
    while (cm_poll(&m)) {
        perf_midi_in(1);
        char b[48]; Bind tmp = { m.type == MM_NOTE_OFF ? MM_NOTE : m.type, m.ch, m.num, 0 };
        bind_str(&tmp, b, sizeof b);
        snprintf(G.midi_last, sizeof G.midi_last, "%s%s", b, m.type == MM_CC || m.type == MM_PB ? "" : m.type == MM_NOTE ? " on" : " off");
        if (G.learn >= 0) {
            if (m.type != MM_NOTE && m.type != MM_CC && m.type != MM_PB) continue;
            /* one control, one target */
            for (int i = 0; i < G.ntg; i++) {
                Bind *o = &G.bind[i];
                if (o->type == m.type && o->ch == m.ch && (m.type == MM_PB || o->num == m.num)) memset(o, 0, sizeof *o);
            }
            Bind *nb = &G.bind[G.learn];
            nb->type = m.type; nb->ch = m.ch; nb->num = m.type == MM_PB ? 0 : m.num; nb->hi = 0;
            bind_str(nb, b, sizeof b);
            toast(0, "%s  <-  %s", G.tg[G.learn].name, b);
            G.learn = -1;
            continue;
        }
        int type = m.type == MM_NOTE_OFF ? MM_NOTE : m.type;
        for (int i = 0; i < G.ntg; i++) {
            Bind *o = &G.bind[i];
            if (o->type == type && o->ch == m.ch && (type == MM_PB || o->num == m.num)) midi_apply(i, &m);
        }
    }
}

/* ----------------------------------------------------- the sticks */

static float dead(float v, float d) { return fabsf(v) < d ? 0.f : (v - (v > 0 ? d : -d)) / (1 - d); }

/* X/Y mix: the left stick moves the point (full tilt crosses the pad in about
 * a second and a half) and it stays; the right stick throws it from there */
static void xy_sticks(float dt)
{
    if (G.have_gc) {
        for (int i = 0; i < 2; i++) {
            float v = dead(G.ax[i], 0.15f), *p = i ? &G.xy_y : &G.xy_x;
            *p += (v > 0 ? v * v : -v * v) * 1.4f * dt;
            *p = *p < -1 ? -1 : *p > 1 ? 1 : *p;
        }
    }
    float tx = G.have_gc ? dead(G.ax[2], 0.12f) : 0.f, ty = G.have_gc ? dead(G.ax[3], 0.12f) : 0.f;
    G.xy_px = G.xy_x + tx * 2; G.xy_py = G.xy_y + ty * 2;
    G.xy_px = G.xy_px < -1 ? -1 : G.xy_px > 1 ? 1 : G.xy_px;
    G.xy_py = G.xy_py < -1 ? -1 : G.xy_py > 1 ? 1 : G.xy_py;
    xy_apply();
}

/* left stick: x scrubs the window along the track, y doubles / halves it.
 * right stick: y bends the pitch (springs back), x flicks the direction.
 * With the X/Y mix on, both mix the tracks instead (xy_sticks). */
static void sticks_tick(void)
{
    Uint32 now = SDL_GetTicks();
    float dt = G.last_tick ? (now - G.last_tick) / 1000.f : 0.f;
    if (dt > 0.1f) dt = 0.1f;
    G.last_tick = now;
    if (G.xy_on) { xy_sticks(dt); return; }
    if (!G.have_gc) return;
    Track *t = trk(G.sel);
    /* scrub: full tilt moves the window 60% of the track a second */
    float x = G.ax[0];
    if (fabsf(x) > 0.15f && t->len > 0) {
        float s = t->p[P_LOOP_START], z = t->p[P_LOOP_END] - s;
        float sp = (fabsf(x) - 0.15f) / 0.85f;
        win_set(t, s + (x > 0 ? 1 : -1) * sp * sp * 0.6f * dt, z);
    }
    /* flicks: past 60% once, then back under 30% before the next */
    for (int ax = 1; ax <= 2; ax++) {
        float v = G.ax[ax];
        int f = v > 0.6f ? 1 : v < -0.6f ? -1 : 0;
        if (f && !G.flick[ax] && t->len > 0) {
            if (ax == 1) {
                float s = t->p[P_LOOP_START], z = t->p[P_LOOP_END] - s;
                win_set(t, s, f < 0 ? z * 2 : z / 2);
                toast(0, "Track %d window: %.1f%% of the track", G.sel + 1, (t->p[P_LOOP_END] - t->p[P_LOOP_START]) * 100);
            } else { eng_later_drop(&G.eng, G.sel, P_REVERSE); t->p[P_REVERSE] = f < 0 ? 1.f : 0.f; }
        }
        if (f) G.flick[ax] = 1;
        else if (fabsf(v) < 0.3f) G.flick[ax] = 0;
    }
    /* bend: +-12 semitones, back to none when the stick is let go */
    float y = -G.ax[3];
    float bend = fabsf(y) < 0.12f ? 0.f : (y - (y > 0 ? 0.12f : -0.12f)) / 0.88f * 12.f;
    if (G.bend_on && (bend == 0.f || G.bend_trk != G.sel)) { trk(G.bend_trk)->bend = 0.f; G.bend_on = 0; }
    if (bend != 0.f) { t->bend = bend; G.bend_trk = G.sel; G.bend_on = 1; }
}

/* -------------------------------------------------------- the UI */

static void adjust(int id, int dir)
{
    const ParamDesc *d = &PD[id];
    float step = G.held[A_R2] ? d->coarse : d->step;
    if (G.held[A_R2]) G.trig_used[A_R2] = 1;
    if (G.held[A_L2]) G.trig_used[A_L2] = 1;
    if (G.held[A_L2] && d->kind != K_ENUM && d->kind != K_INT) step *= 0.1f;
    float cur = *pp(id), v = cur + dir * step;
    if (d->kind == K_ENUM) {
        int n = (int)d->max + 1;
        v = (float)(((int)cur + dir + n) % n);
    }
    set_param(id, G.sel, fabsf(v) < 1e-6f ? 0 : v);
}

static int row_count(int pg) { return pg == PG_FILES ? G.nfiles + FILE_ACT : pg == PG_MIDI ? G.ntg : page_count(pg); }

static void move_sel(int dir)
{
    int n = row_count(G.page);
    if (n <= 0) return;
    int s = G.sel_row[G.page] + dir;
    s = s < 0 ? n - 1 : s >= n ? 0 : s;
    G.sel_row[G.page] = s;
    if (s < G.scroll[G.page]) G.scroll[G.page] = s;
    if (s >= G.scroll[G.page] + LIST_ROWS) G.scroll[G.page] = s - LIST_ROWS + 1;
    G.del_confirm = 0;
}

static void press(int a)
{
    Uint32 now = SDL_GetTicks();
    if (now > G.confirm_until) { G.del_confirm = 0; G.clear_confirm = 0; }
    if (a == A_L2 || a == A_R2 || a == A_START || a == A_SEL) G.trig_used[a] = 0;
    if (a == A_START || a == A_SEL) G.b_hold = 0;

    if (G.held[A_SEL] && a != A_SEL) {
        G.trig_used[A_SEL] = 1;   /* a combination: letting SELECT go isn't a tap */
        switch (a) {
        case A_START: G.trig_used[A_START] = 1; if (save_all()) name_open(); break;
        case A_Y: resample(G.sel); break;
        case A_B: do_undo(G.sel); break;
        case A_X:
            if (!G.clear_confirm) { G.clear_confirm = 1; G.confirm_until = now + 2500; toast(1, "Press SELECT+X again to erase track %d", G.sel + 1); }
            else { do_action(ACT_ERASE, G.sel); G.clear_confirm = 0; }
            break;
        case A_A: if (save_track(G.sel)) name_open(); break;
        case A_L2: G.trig_used[A_L2] = 1; do_action(ACT_MUTE, G.sel); break;
        case A_R2: G.trig_used[A_R2] = 1; play_all(); break;
        case A_UP: do_action(ACT_FX, G.sel); break;
        case A_DOWN: do_action(ACT_VERB, G.sel); break;
        case A_RIGHT: xy_toggle(); break;
        case A_LEFT: xy_centre(); break;
        case A_MENU: G.running = 0; G.quit_why = "closed with SELECT + MENU"; break;
        case A_L1: case A_R1:
            /* both: quit. One: scatter on / off (L1), its next variation (R1);
             * neither is saved, so pressing one first on the way out is harmless */
            if (G.held[A_L1] && G.held[A_R1]) { G.running = 0; G.quit_why = "closed with SELECT + L1 + R1"; }
            else {
                /* on the SEQ page's mix rows, the master scatter */
                int r = G.page == PG_SEQ && G.pop ? PAGE_ROWS[PG_SEQ][G.sel_row[PG_SEQ]] : 0;
                int master = r >= P_MSC_MODE && r <= P_MSC_FREEZE;
                do_action(a == A_L1 ? (master ? ACT_MSC : ACT_SCATTER) : (master ? ACT_MSC_NEXT : ACT_SC_NEXT), G.sel);
            }
            break;
        }
        return;
    }

    /* START held: the d-pad's up / down pick the track, as the lanes are stacked, left / right swap it
     * with its neighbour; the face buttons and shoulders do what the README's table says; a tap plays / stops them all */
    if (G.held[A_START] && a != A_START && a != A_MENU) {
        G.trig_used[A_START] = 1;
        if (a == A_L2 || a == A_R2) G.trig_used[a] = 1;
        switch (a) {
        case A_UP: do_action(ACT_PREV, G.sel); break;
        case A_DOWN: do_action(ACT_NEXT, G.sel); break;
        case A_LEFT: do_action(ACT_SWAP_UP, G.sel); break;
        case A_RIGHT: do_action(ACT_SWAP_DOWN, G.sel); break;
        case A_A: do_action(ACT_CAPTURE, G.sel); break;
        case A_B: do_action(ACT_REDO, G.sel); break;
        case A_X: do_action(ACT_MULTIPLY, G.sel); break;
        case A_Y: do_action(ACT_COPY, G.sel); break;
        case A_L1: do_action(ACT_SCENE_PREV, G.sel); break;
        case A_R1: do_action(ACT_SCENE_NEXT, G.sel); break;
        case A_L2: do_action(ACT_TAP, G.sel); break;
        case A_R2: {
            /* the mix kept as the next empty scene */
            int i = 0; while (i < CD_SCENES && G.eng.scene[i].used) i++;
            if (i < CD_SCENES) scene_store(i); else toast(1, "All %d scenes are taken (MIX page: X keeps the mix over one)", CD_SCENES);
            break;
        }
        }
        return;
    }

    if (!G.pop) {
        /* the lanes on their own: the d-pad picks the track, L1 / R1 switch the screen (loop / SEQ),
         * the face buttons work the selected track (a SELECT tap brings up the settings) */
        switch (a) {
        case A_MENU: G.running = 0; G.quit_why = "closed with MENU"; break;
        case A_UP: case A_DOWN: do_action(a == A_UP ? ACT_PREV : ACT_NEXT, G.sel); break;
        case A_L1: case A_R1: G.screen = !G.screen; break;
        case A_A: do_action(ACT_REC, G.sel); break;
        case A_B: G.b_hold = 1; do_action(ACT_PLAY, G.sel); break;
        case A_X: do_action(ACT_DUB, G.sel); break;
        case A_Y: do_action(ACT_REVERSE, G.sel); break;
        }
        return;
    }

    int row = G.page >= PG_MIDI ? 0 : PAGE_ROWS[G.page][G.sel_row[G.page]];
    int i = row_scene(row);
    if (i >= 0 && (a == A_A || a == A_X || a == A_Y)) {
        if (a == A_A) scene_recall(i);
        else if (a == A_X) scene_store(i);
        else if (G.eng.scene[i].used) {
            aud_lock(); eng_scene_clear(&G.eng, i); aud_unlock();
            toast(0, "Scene %d emptied", i + 1);
        }
        return;
    }
    switch (a) {
    case A_MENU: G.running = 0; G.quit_why = "closed with MENU"; break;
    case A_L1: case A_R1: pop_show((G.page + (a == A_R1 ? 1 : PG_N - 1)) % PG_N); break;
    case A_UP: move_sel(-1); break;
    case A_DOWN: move_sel(1); break;
    case A_LEFT: case A_RIGHT: {
        int dir = a == A_RIGHT ? 1 : -1;
        if (G.page == PG_FILES || G.page == PG_MIDI) { move_sel(dir * LIST_ROWS); break; }
        if (row >= 0) adjust(row, dir);
        else if (row == ROW_IN_DEV) { if (G.bio) ua_cycle_device(1, dir); else cycle_device(1, dir); }
        else if (row == ROW_OUT_DEV) { if (G.bio) ua_cycle_device(0, dir); else cycle_device(0, dir); }
        else if (row == ROW_BUFFER && G.bio) ua_cycle_buffer(dir);
        else if (row == ROW_ROUTING && G.bio) uar_row_adjust(dir, &route_page);
        else if (row == ROW_LATENCY && G.bio) { ua_latency_test(); toast(0, "Latency test: a cable from the output to the input"); }
        break;
    }
    case A_A:
        if (G.page == PG_FILES) {
            int i = G.sel_row[PG_FILES];
            if (i == 0) { if (save_all()) name_open(); }
            else if (i == 1) { if (save_track(G.sel)) name_open(); }
            else if (i == 2) session_ask();
            else if (i < FILE_ACT) {
                if (any_take() && G.del_confirm != 3) {
                    G.del_confirm = 3; G.confirm_until = now + 2500;
                    toast(1, "Press A again to open %s (it takes the place of these loops)", G.sess[i - FILE_FIX].name);
                } else { G.del_confirm = 0; session_open(G.sess[i - FILE_FIX].name); }
            }
            else load_file(i - FILE_ACT);
        }
        else if (G.page == PG_MIDI) {
            G.learn = G.sel_row[PG_MIDI];
            toast(0, "Move a knob or hit a pad for: %s", G.tg[G.learn].name);
        }
        else do_action(ACT_REC, G.sel);
        break;
    case A_B:
        if (G.page == PG_MIDI && G.learn >= 0) { G.learn = -1; toast(0, "Learning cancelled"); break; }
        pop_close();
        break;
    case A_X: do_action(ACT_DUB, G.sel); break;
    case A_Y:
        if (G.page == PG_FILES) {
            int fi = G.sel_row[PG_FILES] - FILE_ACT, si = G.sel_row[PG_FILES] - FILE_FIX;
            if (si >= 0 && si < G.nsess) {
                const char *nm = G.sess[si].name;
                if (!strcmp(nm, SESS_AUTO) && G.auto_on) toast(1, "That is this session's autosave");
                else if (G.del_confirm != 2) { G.del_confirm = 2; G.confirm_until = now + 2500; toast(1, "Press Y again to delete the session %s", nm); }
                else {
                    char p[800]; sess_dir(p, sizeof p, nm);
                    int e = sess_delete(p);
                    sync();
                    if (e) toast(1, "Delete failed: %s", strerror(e)); else toast(0, "Deleted");
                    G.del_confirm = 0; scan_files();
                }
                break;
            }
            if (fi < 0 || fi >= G.nfiles) break;
            if (G.del_confirm != 1) { G.del_confirm = 1; G.confirm_until = now + 2500; toast(1, "Press Y again to delete %s", G.files[fi]); }
            else {
                char p[800]; snprintf(p, sizeof p, "%s/%s", G.rec_dir, G.files[fi]);
                if (remove(p) == 0) { sync(); toast(0, "Deleted"); } else toast(1, "Delete failed");
                G.del_confirm = 0; scan_files();
            }
        } else if (G.page == PG_MIDI) {
            int i = G.sel_row[PG_MIDI];
            memset(&G.bind[i], 0, sizeof G.bind[i]); G.learn = -1;
            toast(0, "Unmapped %s", G.tg[i].name);
        } else do_action(ACT_REVERSE, G.sel);
        break;
    }
}

/* START tapped on its own plays / stops every track (held, it is the first of a combination) */
static void release(int a)
{
    if (a == A_B) G.b_hold = 0;
    if (a == A_START && !G.trig_used[a] && !G.held[A_SEL] && SDL_GetTicks() - G.held_since[a] < 600)
        play_all();
    /* SELECT tapped on its own: the settings pop-up up (the SEQ screen's scatter settings on that screen,
     * otherwise the one last used), or down again */
    if (a == A_SEL && !G.trig_used[a] && SDL_GetTicks() - G.held_since[a] < 600) {
        if (G.pop) pop_close();
        else pop_show(G.screen ? PG_SEQ : G.pop_last);
    }
}

static void update_input(int a);

/* brickio's audio pop-up: while it's up the buttons are its own (START still starts and stops) */
static int pop_take(int a)
{
    static const int map[A_N] = { [A_UP] = UAP_UP + 1, [A_DOWN] = UAP_DOWN + 1, [A_LEFT] = UAP_LEFT + 1,
                                  [A_RIGHT] = UAP_RIGHT + 1, [A_A] = UAP_A + 1, [A_B] = UAP_B + 1, [A_X] = UAP_X + 1,
                                  [A_Y] = UAP_Y + 1, [A_L1] = UAP_L1 + 1, [A_R1] = UAP_R1 + 1 };
    if (!uap_is_open() || a == A_START) return 0;
    if (map[a]) uap_button(map[a] - 1);
    return 1;
}
/* brickio's routing page (from the pop-up's ROUTING row): while it's up the buttons are its own; MENU still
 * opens the pop-up over it, START still starts and stops */
static int page_take(int a)
{
    static const int map[A_N] = { [A_UP] = UAP_UP + 1, [A_DOWN] = UAP_DOWN + 1, [A_LEFT] = UAP_LEFT + 1,
                                  [A_RIGHT] = UAP_RIGHT + 1, [A_A] = UAP_A + 1, [A_B] = UAP_B + 1, [A_X] = UAP_X + 1,
                                  [A_Y] = UAP_Y + 1, [A_L1] = UAP_L1 + 1, [A_R1] = UAP_R1 + 1 };
    if (!uar_page_is_open(&route_page) || a == A_START || a == A_MENU) return 0;
    if (map[a]) uar_page_button(&route_page, map[a] - 1);
    return 1;
}

/* brickio's padnav paces the d-pad's repeats, as in every app. Conduit's face buttons stay the looper's, so its
 * left / right (which change a setting) go in as padnav's X / B: they speed up the longer they're held, but not with
 * L2 (fine) held; up / down move at padnav's steady pace */
static PadNav nav;
static int nav_ready;
static int nav_button(int a)
{
    switch (a) {
    case A_UP: return PN_UP;
    case A_DOWN: return PN_DOWN;
    case A_LEFT: return PN_B;
    case A_RIGHT: return PN_X;
    case A_L2: return PN_L2;
    case A_R2: return PN_R2;
    default: return -1;
    }
}
static int nav_action(int pb) { return pb == PN_UP ? A_UP : pb == PN_DOWN ? A_DOWN : pb == PN_B ? A_LEFT : pb == PN_X ? A_RIGHT : -1; }
static void nav_feed(int a, int down)
{
    if (!nav_ready) { pn_init(&nav); nav.tap_mods = 0; nav_ready = 1; } /* Conduit's taps are its own */
    PnAction pa;
    int pb = nav_button(a);
    if (pb >= 0) pn_button(&nav, pb, down, SDL_GetTicks(), &pa);
}

static void set_held(int a, int down)
{
    if (a < 0 || a >= A_N) return;
    if (!down != !G.held[a]) nav_feed(a, down);
    if (!down != !G.held[a]) perf_input(a, ACT_KEY[a], down, G.ev_ms ? G.ev_ms : SDL_GetTicks());
    /* MENU alone: held, brickio's audio pop-up; a tap closes the app (or the update prompt), as it is let go.
     * SELECT + MENU still closes it at once */
    if (down && !G.held[a] && np_is_open()) { /* the name pop-up takes the press, and its release */
        G.held[a] = 1; G.held_since[a] = SDL_GetTicks(); G.next_rep[a] = G.held_since[a] + 320; G.upd_ate[a] = 1;
        name_button(a);
        return;
    }
    if (a == A_MENU && !G.held[A_SEL] && !G.upd_ate[a]) {
        if (!down == !G.held[a]) return;
        G.held[a] = down;
        if (down) { G.held_since[a] = SDL_GetTicks(); uap_menu_press(G.held_since[a]); }
        else if (uap_menu_release(SDL_GetTicks()) == UAP_MENU_QUIT) {
            if (G.upd_open) update_input(a);
            else press(a);
        }
        return;
    }
    if (down && !G.held[a] && G.held[A_MENU]) uap_menu_combo();
    if (down && !G.held[a] && uap_is_open() && pop_take(a)) { /* the pop-up takes the press, and its release */
        G.held[a] = 1; G.held_since[a] = SDL_GetTicks(); G.upd_ate[a] = 1;
        return;
    }
    if (down && !G.held[a] && !uap_is_open() && uar_page_is_open(&route_page) && page_take(a)) { /* the routing page's */
        G.held[a] = 1; G.held_since[a] = SDL_GetTicks(); G.upd_ate[a] = 1;
        return;
    }
    if (down && !G.held[a] && G.upd_open) { /* the prompt takes the press */
        G.held[a] = 1; G.held_since[a] = SDL_GetTicks(); G.upd_ate[a] = 1;
        update_input(a);
        return;
    }
    if (!down && G.held[a] && G.upd_ate[a]) { G.held[a] = 0; G.upd_ate[a] = 0; return; }
    if (down && !G.held[a]) {
        G.held[a] = 1;
        G.held_since[a] = SDL_GetTicks();
        G.next_rep[a] = G.held_since[a] + 320;
        press(a);
    } else if (!down && G.held[a]) { G.held[a] = 0; release(a); }
}

static void repeat_tick(void)
{
    Uint32 now = SDL_GetTicks();
    if (np_is_open()) { /* the name pop-up's keyboard: the d-pad repeats */
        for (int a = A_UP; a <= A_RIGHT; a++)
            if (G.held[a] && now >= G.next_rep[a]) { name_button(a); G.next_rep[a] = now + 110; }
        return;
    }
    if (G.upd_open || uap_is_open() || uar_page_is_open(&route_page)) return;
    /* hold B for a second: stop and erase the selected track (no new recording) */
    if (G.b_hold && now - G.held_since[A_B] >= 1000) {
        G.b_hold = 0;
        do_action(ACT_ERASE, G.sel);
    }
    if (!nav_ready) return;
    PnAction r[8];
    int n = pn_tick(&nav, now, r, 8);
    for (int i = 0; i < n; i++) {
        int a = nav_action(r[i].button);
        if (a >= 0 && G.held[a] && !G.held[A_SEL] && !G.held[A_START] && G.pop) press(a);
    }
}

static int gc_action(int b)
{
    switch (b) {
    case SDL_CONTROLLER_BUTTON_A: return G.swap_ab ? A_B : A_A;
    case SDL_CONTROLLER_BUTTON_B: return G.swap_ab ? A_A : A_B;
    case SDL_CONTROLLER_BUTTON_X: return G.swap_ab ? A_Y : A_X;
    case SDL_CONTROLLER_BUTTON_Y: return G.swap_ab ? A_X : A_Y;
    case SDL_CONTROLLER_BUTTON_BACK: return A_SEL;
    case SDL_CONTROLLER_BUTTON_GUIDE: return A_MENU;
    case SDL_CONTROLLER_BUTTON_START: return A_START;
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return A_L1;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return A_R1;
    case SDL_CONTROLLER_BUTTON_DPAD_UP: return A_UP;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return A_DOWN;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return A_LEFT;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return A_RIGHT;
    }
    return -1;
}

static int key_action(int k)
{
    switch (k) {
    case SDLK_UP: return A_UP; case SDLK_DOWN: return A_DOWN;
    case SDLK_LEFT: return A_LEFT; case SDLK_RIGHT: return A_RIGHT;
    case 'x': return A_A; case 'z': return A_B; case 's': return A_X; case 'a': return A_Y;
    case 'q': return A_L1; case 'w': return A_R1; case '1': return A_L2; case '2': return A_R2;
    case SDLK_RSHIFT: case SDLK_BACKSPACE: return A_SEL;
    case SDLK_RETURN: return A_START; case SDLK_ESCAPE: return A_MENU;
    }
    return -1;
}

static void open_pads(void)
{
    /* On NextUI the stock firmware's SDL maps the Brick's pad by position (A, the right-hand button, as
     * SDL's B): there the raw buttons are read, numbered as NextUI numbers them (load_cfg) */
    int raw_only = G.joy_trig_axes;
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        if (!raw_only && SDL_IsGameController(i)) { if (SDL_GameControllerOpen(i)) G.have_gc = 1; }
        else SDL_JoystickOpen(i);
        perf_log("PAD", "SDL pad %d: %s (%s)", i, SDL_JoystickNameForIndex(i),
                 !raw_only && SDL_IsGameController(i) ? "controller" : "raw joystick");
    }
}

static void handle_event(SDL_Event *e)
{
    G.ev_ms = e->common.timestamp;
    switch (e->type) {
    case SDL_QUIT: G.running = 0; G.quit_why = "closed by the system (SDL_QUIT)"; break;
    case SDL_KEYDOWN: if (!e->key.repeat) set_held(key_action(e->key.keysym.sym), 1); break;
    case SDL_KEYUP: set_held(key_action(e->key.keysym.sym), 0); break;
    case SDL_CONTROLLERBUTTONDOWN: set_held(gc_action(e->cbutton.button), 1); break;
    case SDL_CONTROLLERBUTTONUP: set_held(gc_action(e->cbutton.button), 0); break;
    case SDL_CONTROLLERAXISMOTION: {
        float v = e->caxis.value / 32767.f;
        switch (e->caxis.axis) {
        case SDL_CONTROLLER_AXIS_TRIGGERLEFT: set_held(A_L2, e->caxis.value > 16000); break;
        case SDL_CONTROLLER_AXIS_TRIGGERRIGHT: set_held(A_R2, e->caxis.value > 16000); break;
        case SDL_CONTROLLER_AXIS_LEFTX: G.ax[0] = v; break;
        case SDL_CONTROLLER_AXIS_LEFTY: G.ax[1] = v; break;
        case SDL_CONTROLLER_AXIS_RIGHTX: G.ax[2] = v; break;
        case SDL_CONTROLLER_AXIS_RIGHTY: G.ax[3] = v; break;
        }
        break;
    }
    case SDL_CONTROLLERDEVICEADDED: case SDL_JOYDEVICEADDED: break;
    case SDL_CONTROLLERDEVICEREMOVED: case SDL_JOYDEVICEREMOVED:
        perf_log("PAD", "SDL: a controller went (instance %d)", (int)e->cdevice.which);
        break;
    case SDL_JOYBUTTONDOWN: case SDL_JOYBUTTONUP:
        G.last_raw_btn = e->jbutton.button;
        if (G.have_gc) break;
        for (int a = 0; a < A_N; a++)
            if (G.joy_map[a] == e->jbutton.button) set_held(a, e->type == SDL_JOYBUTTONDOWN);
        break;
    case SDL_JOYHATMOTION:
        if (G.have_gc) break;
        set_held(A_UP, e->jhat.value & SDL_HAT_UP); set_held(A_DOWN, e->jhat.value & SDL_HAT_DOWN);
        set_held(A_LEFT, e->jhat.value & SDL_HAT_LEFT); set_held(A_RIGHT, e->jhat.value & SDL_HAT_RIGHT);
        break;
    case SDL_JOYAXISMOTION:
        if (G.have_gc) break;
        if (e->jaxis.axis == 0) { set_held(A_LEFT, e->jaxis.value < -16000); set_held(A_RIGHT, e->jaxis.value > 16000); }
        if (e->jaxis.axis == 1) { set_held(A_UP, e->jaxis.value < -16000); set_held(A_DOWN, e->jaxis.value > 16000); }
        if (G.joy_trig_axes && e->jaxis.axis == 2) set_held(A_L2, e->jaxis.value > 16000);
        if (G.joy_trig_axes && e->jaxis.axis == 5) set_held(A_R2, e->jaxis.value > 16000);
        break;
    case SDL_AUDIODEVICEADDED:
        if (G.bio) { ua_event(e); break; }
        perf_log("AUDIO", "%s device came: %s", e->adevice.iscapture ? "a capture" : "an output",
                 SDL_GetAudioDeviceName((int)e->adevice.which, e->adevice.iscapture) ?: "?");
        if (e->adevice.iscapture && !G.in_name[0]) {
            const char *nm = SDL_GetAudioDeviceName((int)e->adevice.which, 1);
            if ((ci_contains(nm, "usb") && !ci_contains(G.in_open, "usb")) || !G.in_dev) open_input(1);
        }
        if (!e->adevice.iscapture && !G.out_name[0]) {
            /* an interface plugged in: the mix moves to it, off the speakers */
            const char *nm = SDL_GetAudioDeviceName((int)e->adevice.which, 0);
            if ((ci_contains(nm, "usb") && !ci_contains(G.out_open, "usb")) || !G.out_dev) {
                if (!open_output()) toast(0, "Output: %s", G.out_open);
            }
        }
        break;
    case SDL_AUDIODEVICEREMOVED:
        if (G.bio) { ua_event(e); break; }
        perf_log("AUDIO", "%s device went (%s)", e->adevice.iscapture ? "a capture" : "an output",
                 (e->adevice.iscapture ? e->adevice.which == G.in_dev : e->adevice.which == G.out_dev) ? "the one in use" : "not in use");
        if (G.in_dev && e->adevice.which == G.in_dev) {
            SDL_CloseAudioDevice(G.in_dev); G.in_dev = 0; perf_audio_closed(1);
            toast(1, "Input disconnected");
            open_input(0);
        }
        if (G.out_dev && e->adevice.which == G.out_dev) {
            /* unplugged: back to the next USB device or the speakers (a chosen one is kept, for
             * when it comes back) */
            SDL_CloseAudioDevice(G.out_dev); G.out_dev = 0; perf_audio_closed(0);
            toast(1, "Output disconnected");
            if (!open_output()) toast(0, "Output: %s", G.out_open);
        }
        break;
    }
}

/* -------------------------------------------------------------- the log */

/* What the app adds to log.txt (applog.h has the rest): ENGINE with each
 * STAT line, and as they happen TRACK (a track's state), SET (a setting,
 * once it has stayed put for a second), PAGE (the tab and track shown).
 * Polled from the main thread: nothing on the audio thread. */

/* a setting's value, short, from a number (the old value isn't in the engine any more) */
static void log_value(int id, float v, char *o, size_t sz)
{
    const ParamDesc *d = &PD[id];
    if (d->kind == K_ENUM && d->labels) { int i = (int)(v + 0.5f); snprintf(o, sz, "%s", i >= 0 && i <= (int)d->max ? d->labels[i] : "?"); return; }
    switch (d->kind) {
    case K_PCT: case K_SEND: case K_LOOPPOS: case K_DECAY: snprintf(o, sz, "%.0f%%", v * 100); break;
    case K_PAN: snprintf(o, sz, "%+.0f", v * 100); break;
    case K_DB: case K_GAIN: snprintf(o, sz, "%+.1f dB", v); break;
    case K_MS: snprintf(o, sz, "%.0f ms", v); break;
    case K_HZ: snprintf(o, sz, "%.0f Hz", v); break;
    case K_SEC: snprintf(o, sz, "%.1f s", v); break;
    case K_ST: snprintf(o, sz, "%+.0f st", v); break;
    case K_CENTS: snprintf(o, sz, "%+.0f ct", v); break;
    case K_BPM: snprintf(o, sz, "%.1f BPM", v); break;
    case K_TFILT: snprintf(o, sz, "%+.0f%%", v * 100); break;
    default: snprintf(o, sz, "%g", v); break;
    }
}

static struct {
    int ready;
    float shown[P_COUNT], seen[P_COUNT];                  /* globals: logged, last looked at */
    float tshown[CD_TRACKS][P_TRACK_N], tseen[CD_TRACKS][P_TRACK_N];
    Uint32 changed[P_COUNT], tchanged[CD_TRACKS][P_TRACK_N];
    int trk_state[CD_TRACKS], page, sel;
    Uint32 window_at; int window_n, window_over;          /* at most 30 SET lines in 10 s */
    uint32_t under, over;                                 /* the engine's counts at the last ENGINE line */
    double ratio_said;
} LG;

static void log_set(const char *who, int id, float from, float to)
{
    Uint32 now = SDL_GetTicks();
    if (now - LG.window_at > 10000) {
        if (LG.window_over) perf_log("SET", "... and %d more changes", LG.window_over);
        LG.window_at = now; LG.window_n = LG.window_over = 0;
    }
    if (++LG.window_n > 30) { LG.window_over++; return; }
    char a[64], b[64];
    log_value(id, from, a, sizeof a); log_value(id, to, b, sizeof b);
    perf_log("SET", "%s%s: %s -> %s", who, PD[id].name, a, b);
}

/* 0 empty, 1 armed, 2 recording, 3 stopped, 4 playing, 5 overdubbing */
static int log_trk_state(int k)
{
    Track *t = trk(k);
    if (t->rec_state == ST_ARMED) return 1;
    if (t->rec_state == ST_REC) return 2;
    if (t->len < 2) return 0;
    if (!t->playing) return 3;
    return t->overdub ? 5 : 4;
}

static void log_watch(void)
{
    static const char *const names[] = { "empty", "armed (waits for the bar or the threshold)", "recording", "stopped",
                                         "playing", "overdubbing" };
    Uint32 now = SDL_GetTicks();
    if (!LG.ready) {
        memcpy(LG.shown, G.eng.p, sizeof LG.shown); memcpy(LG.seen, G.eng.p, sizeof LG.seen);
        for (int k = 0; k < CD_TRACKS; k++) {
            memcpy(LG.tshown[k], trk(k)->p, sizeof LG.tshown[k]); memcpy(LG.tseen[k], trk(k)->p, sizeof LG.tseen[k]);
            LG.trk_state[k] = log_trk_state(k);
        }
        LG.page = -100; LG.window_at = now; LG.ready = 1;
    }
    /* settings: logged once they've stayed put for a second (a knob turned is one line) */
    for (int id = P_TRACK_N; id < P_COUNT; id++) {
        float v = G.eng.p[id];
        if (v != LG.seen[id]) { LG.seen[id] = v; LG.changed[id] = now; }
        else if (v != LG.shown[id] && now - LG.changed[id] >= 1000) { log_set("", id, LG.shown[id], v); LG.shown[id] = v; }
    }
    for (int k = 0; k < CD_TRACKS; k++)
        for (int id = 0; id < P_TRACK_N; id++) {
            float v = trk(k)->p[id];
            if (v != LG.tseen[k][id]) { LG.tseen[k][id] = v; LG.tchanged[k][id] = now; }
            else if (v != LG.tshown[k][id] && now - LG.tchanged[k][id] >= 1000) {
                char who[16]; snprintf(who, sizeof who, "track %d ", k + 1);
                log_set(who, id, LG.tshown[k][id], v); LG.tshown[k][id] = v;
            }
        }
    /* the tracks */
    for (int k = 0; k < CD_TRACKS; k++) {
        int st = log_trk_state(k);
        if (st == LG.trk_state[k]) continue;
        Track *t = trk(k);
        if (LG.trk_state[k] == 2 && st >= 3) {
            /* a take: how long, and how loud (silence is the usual trouble) */
            float pk = 0;
            for (int i = 0; i < t->len * 2; i++) if (fabsf(t->buf[i]) > pk) pk = fabsf(t->buf[i]);
            char len[48]; describe_len(len, sizeof len, t->len, t->synced ? t->cyc_rec : 0);
            perf_log("TRACK", "track %d recorded %s (%.3f s), peak %.1f dB, %s", k + 1, len, t->len / (double)CD_SR,
                     pk > 0 ? 20 * log10f(pk) : -120.f, names[st]);
            if (pk < 0.003f)
                perf_log("HINT", "track %d's take is (nearly) silent: check IO: the input device, Channels and Input gain, "
                                 "and the interface's own gain", k + 1);
        } else
            perf_log("TRACK", "track %d %s", k + 1, names[st]);
        LG.trk_state[k] = st;
    }
    int pg = (G.pop ? G.page : -1) * 2 + G.screen;
    if (pg != LG.page || G.sel != LG.sel) {
        perf_log("PAGE", "%s screen%s%s, track %d", G.screen ? "SEQ" : "loop", G.pop ? ", pop-up " : "",
                 G.pop ? PAGE_NAME[G.page] : "", G.sel + 1);
        LG.page = pg; LG.sel = G.sel;
    }
}

/* units heard over Wi-Fi are led */
static int wifi_leads(void) { SyncStatus w = ws_status(); return w.leading && w.peers > 0; }

/* with each STAT line: the engine's side */
static void log_engine(void)
{
    Engine *e = &G.eng;
    uint32_t under = e->underruns, over = e->overruns;
    char midi[160]; cm_devices(midi, sizeof midi);
    int nfol, lstate; cm_link_status(&nfol, &lstate);
    char trks[120] = "";
    static const char *const sh[] = { "-", "armed", "rec", "stop", "play", "dub" };
    for (int k = 0; k < CD_TRACKS; k++)
        snprintf(trks + strlen(trks), sizeof trks - strlen(trks), "%s%d %s%s", k ? ", " : "", k + 1, sh[log_trk_state(k)],
                 trk(k)->p[P_MUTE] > 0.5f ? " (muted)" : "");
    char tr[96];
    if (e->tr.cyc > 0)
        snprintf(tr, sizeof tr, "bar %.3f s (%.1f BPM)%s%s", e->tr.cyc / CD_SR, 60.0 * CD_SR * e->p[P_BEATS] / e->tr.cyc,
                 e->tr.wifi ? ", following over Wi-Fi" : e->tr.linked ? ", following a Brick" : e->tr.following ? ", following MIDI clock" : "",
                 e->tr.running ? "" : ", stopped");
    else snprintf(tr, sizeof tr, "no bar yet");
    SyncStatus ws = ws_status();
    char wifi[80] = "off";
    if (e->p[P_WIFI] > 0.5f)
        snprintf(wifi, sizeof wifi, "%d heard, %s, %.1f ms off, %.1f ms away", ws.peers, ws.following ? "following" : ws.leading ? "leading" : "no leader",
                 ws.offset_ms, ws.delay_ms);
    perf_log("ENGINE", "input '%s'%s, peak %.1f dB | output peak %.1f dB | input FIFO: underruns %u (+%u), overflows %u "
                       "(+%u), margin %d, clock x%.5f | %s | MIDI: %s | link: %d following, %s | Wi-Fi sync: %s | tracks: %s",
             G.in_open, G.in_failed ? " (failed)" : "", e->in_peak > 0 ? 20 * log10f(e->in_peak) : -120.f,
             e->out_peak > 0 ? 20 * log10f(e->out_peak) : -120.f, under, under - LG.under, over, over - LG.over, e->margin,
             e->in_ratio, tr, midi[0] ? midi : "none", nfol, lstate == 2 ? "a leader sending" : lstate == 1 ? "waiting for a leader" : "off",
             wifi, trks);
    if (under > LG.under && LG.under + 3 <= under)
        perf_log("HINT", "the input ran dry %u times: the interface delivers unevenly (a bus-powered one on a weak "
                         "port, or a busy hub); try a powered hub, or set CONDUIT_BUFFER=1024 in launch.sh", under - LG.under);
    if (fabs(e->in_ratio - 1.0) > 0.01 && fabs(e->in_ratio - LG.ratio_said) > 0.001) {
        LG.ratio_said = e->in_ratio;
        perf_log("HINT", "the input runs %.2f%% %s than it says: followed (takes keep their pitch), but check the "
                         "interface's sample rate setting", fabs(e->in_ratio - 1.0) * 100, e->in_ratio > 1 ? "faster" : "slower");
    }
    if (e->out_peak > 0.98f)
        perf_log("NOTE", "the output reached %.1f dB: the soft clipper is rounding it off (turn Master or the tracks down "
                         "for a clean sound)", 20 * log10f(e->out_peak));
    LG.under = under; LG.over = over;
}

/* ----------------------------------------------------------- drawing */

/* the look (TrimFX's): raw sandblasted aluminium plates on a dark board, black
 * lettering, dark recessed windows for the waveforms and readouts on Dymo tape, and light
 * only where something is going on: jewel lamps and the tracks' rings */
#define C_BG 0x0b0c0f        /* slots, the inside of a window */
#define C_PANEL 0x16181d     /* a window */
#define C_PANEL2 0x21242b    /* the selected one */
#define C_TEXT 0xeceae4
#define C_DIM 0x8b8e94
#define C_ACCENT 0xff9a1f    /* what is selected (TrimFX's orange) */
#define C_WAVE 0xe4e6e3      /* a playing track's audio: lit */
#define C_WAVE_OFF 0x6a6e75  /* a stopped one's */
#define C_REC 0xff3b30
#define C_PLAY 0x47e07a
#define C_DUB 0xffd23a
#define BOARD 0x15171d
#define ALU 0xc4c6c7
#define INK 0x08090a         /* the lettering */
#define INK_LIGHT 0xe9eaeb   /* the lit lower edge of what is let into the metal */
#define INK_OFF 0x44474b     /* the lettering of a control that does nothing now */
#define PLATE_H_Y 4          /* the header's plate */
#define PLATE_H_B 46
#define PLATE_A_Y 50         /* the tracks' plate */
#define PLATE_A_B 720

static void col(Uint32 c, Uint8 a) { SDL_SetRenderDrawColor(G.ren, c >> 16, (c >> 8) & 255, c & 255, a); }
static void fill(int x, int y, int w, int h, Uint32 c, Uint8 a) { SDL_Rect r = { x, y, w, h }; col(c, a); SDL_RenderFillRect(G.ren, &r); }

static uint32_t hash32(uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352d; x ^= x >> 15; x *= 0x846ca68b; x ^= x >> 16;
    return x;
}

static int text(int x, int y, Uint32 c, float scale, const char *s);

/* lettering on the metal: capitals, in solid black, dead straight, so it can be read at arm's length */
static int stamp_cw(float sc, int sp) { return (int)(FONT_CW * sc) + sp; }
static int stamp_w(const char *s, float sc, int sp) { return (int)strlen(s) * stamp_cw(sc, sp) - sp; }
static int stamp_ink(int x, int y, Uint32 ink, float sc, int sp, const char *s)
{
    char ch[2] = { 0, 0 };
    int cw = stamp_cw(sc, sp);
    for (int i = 0; s[i]; i++) { ch[0] = (char)toupper((unsigned char)s[i]); text(x + i * cw, y, ink, sc, ch); }
    return stamp_w(s, sc, sp);
}
static int stamp(int x, int y, float sc, int sp, const char *s) { return stamp_ink(x, y, INK, sc, sp, s); }

/* a window let into the metal: dark, its upper edge in shadow, its lower edge lit */
static void fill(int x, int y, int w, int h, Uint32 c, Uint8 a);
static void well(int x, int y, int w, int h, Uint32 c)
{
    fill(x - 1, y - 1, w + 2, h + 2, 0x050607, 255);
    fill(x, y, w, h, c, 255);
    fill(x - 1, y + h + 1, w + 2, 1, INK_LIGHT, 140);
    fill(x + w + 1, y, 1, h + 1, INK_LIGHT, 70);
}

/* the lamps: a jewel lens with Fresnel rings, dull copper when off; lit, it glows in its colour */
static SDL_Texture *tex_glow, *tex_disc, *tex_lens, *tex_knob;
/* a Fairfield-style knob: a glossy black dome with one bright curved reflection, on a finely
 * knurled skirt (the pointer, a teardrop nub, is drawn with it) */
static void make_knob(void)
{
    enum { N = 128 };
    Uint32 *px = malloc(N * N * 4);
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            float dx = (x + 0.5f - N / 2.f) / (N / 2.f), dy = (y + 0.5f - N / 2.f) / (N / 2.f), d = sqrtf(dx * dx + dy * dy);
            float aa = d > 1 ? 0 : d > 0.975f ? (1 - d) / 0.025f : 1;
            float v;
            if (d > 0.84f) {
                /* the skirt: fine ridges, lit from above */
                float ang = atan2f(dy, dx), ridge = 0.5f + 0.5f * cosf(ang * 64.f);
                v = 0x14 + 0x16 * ridge - 12.f * dy;
            } else if (d > 0.79f) v = 0x08;                     /* the step up to the dome */
            else {
                /* the dome: darker to its edge, a curved band of light across its top, and a
                 * faint one from below */
                float u = d / 0.79f;
                v = 0x16 + 0x0a * (1 - u * u);
                float band = dy + 0.42f + 0.55f * dx * dx;          /* a curve, bowed down at the sides */
                float hl = expf(-band * band * 70.f) * (1.f - fabsf(dx) * 1.1f);
                if (hl < 0) hl = 0;
                v += 175.f * hl;
                float lo = dy - 0.55f + 0.5f * dx * dx;
                v += 22.f * expf(-lo * lo * 60.f) * (1.f - fabsf(dx));
            }
            int iv = v < 0 ? 0 : v > 255 ? 255 : (int)v;
            px[y * N + x] = (Uint32)(aa * 255) << 24 | (Uint32)(iv << 16 | iv << 8 | (iv + 3 > 255 ? 255 : iv + 3));
        }
    tex_knob = SDL_CreateTexture(G.ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, N, N);
    if (tex_knob) { SDL_UpdateTexture(tex_knob, NULL, px, N * 4); SDL_SetTextureBlendMode(tex_knob, SDL_BLENDMODE_BLEND); }
    free(px);
}
static void make_lamps(void)
{
    enum { N = 64 };
    Uint32 *px = malloc(N * N * 4);
    for (int k = 0; k < 3; k++) {
        for (int y = 0; y < N; y++)
            for (int x = 0; x < N; x++) {
                float dx = (x + 0.5f - N / 2.f) / (N / 2.f), dy = (y + 0.5f - N / 2.f) / (N / 2.f), d = sqrtf(dx * dx + dy * dy);
                float a;
                int v = 255;
                if (k == 0) { a = d >= 1 ? 0 : (1 - d) * (1 - d); }
                else {
                    a = d > 1 ? 0 : d > 1 - 2.f / N * 1.5f ? (1 - d) / (2.f / N * 1.5f) : 1;
                    if (k == 2) {
                        /* the rings, and a highlight up and to the left */
                        float ring = 0.78f + 0.22f * cosf(d * 26.f);
                        float hl = expf(-((dx + 0.35f) * (dx + 0.35f) + (dy + 0.4f) * (dy + 0.4f)) * 18.f);
                        float vv = ring * (0.75f + 0.25f * (1 - d)) + hl * 0.6f;
                        v = (int)(255 * (vv > 1 ? 1 : vv));
                    }
                }
                px[y * N + x] = (Uint32)(a * 255) << 24 | (Uint32)v << 16 | (Uint32)v << 8 | (Uint32)v;
            }
        SDL_Texture *t = SDL_CreateTexture(G.ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, N, N);
        SDL_UpdateTexture(t, NULL, px, N * 4);
        SDL_SetTextureBlendMode(t, k == 0 ? SDL_BLENDMODE_ADD : SDL_BLENDMODE_BLEND);
        if (k == 0) tex_glow = t; else if (k == 1) tex_disc = t; else tex_lens = t;
    }
    free(px);
}
static void disc(int cx, int cy, float r, SDL_Texture *t, Uint32 c, Uint8 a)
{
    if (!t) return;
    SDL_Rect d = { (int)(cx - r), (int)(cy - r), (int)(2 * r + 0.5f), (int)(2 * r + 0.5f) };
    SDL_SetTextureColorMod(t, c >> 16, (c >> 8) & 255, c & 255);
    SDL_SetTextureAlphaMod(t, a);
    SDL_RenderCopy(G.ren, t, NULL, &d);
}
static Uint32 mixc(Uint32 a, Uint32 b, float t)
{
    int r = (int)(((a >> 16) & 255) * (1 - t) + ((b >> 16) & 255) * t), g = (int)(((a >> 8) & 255) * (1 - t) + ((b >> 8) & 255) * t),
        bl = (int)((a & 255) * (1 - t) + (b & 255) * t);
    return (Uint32)(r << 16 | g << 8 | bl);
}
static void lamp(int cx, int cy, int r, Uint32 c, int lit)
{
    disc(cx, cy + 1, r + 2.5f, tex_disc, INK_LIGHT, 160);   /* the bezel's lit lower edge */
    disc(cx, cy, r + 2.f, tex_disc, 0x0c0d0f, 255);
    if (lit) {
        disc(cx, cy, r * 4.f, tex_glow, c, 90);
        disc(cx, cy, r, tex_lens, mixc(c, 0xffffff, 0.25f), 255);
        disc(cx, cy, r * 1.8f, tex_glow, c, 160);
    } else disc(cx, cy, r, tex_lens, 0x6a4a34, 255);           /* unlit: dull copper */
}
/* a ring of small LEDs round a lamp: lit up to how far through it is */
static void lamp_ring(int cx, int cy, float rr, int n, float frac, Uint32 c, int lit)
{
    int upto = (int)(frac * n + 0.5f);
    for (int i = 0; i < n; i++) {
        float a = -1.5707963f + 6.2831853f * i / n;
        int x = cx + (int)lroundf(rr * cosf(a)), y = cy + (int)lroundf(rr * sinf(a));
        if (lit && i < upto) { disc(x, y, 7.f, tex_glow, c, 120); disc(x, y, 2.6f, tex_disc, mixc(c, 0xffffff, 0.3f), 255); }
        else disc(x, y, 2.4f, tex_disc, 0x34302c, 255);
    }
}

/* the board and the two plates, made once: grainy board, speckled metal, rounded corners */
static SDL_Texture *tex_bg, *tex_pop;
static void make_tex(SDL_Texture **t, const Uint32 *px, int w, int h)
{
    *t = SDL_CreateTexture(G.ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (*t) { SDL_UpdateTexture(*t, NULL, px, w * 4); SDL_SetTextureBlendMode(*t, SDL_BLENDMODE_BLEND); }
}
static void make_bg(void)
{
    Uint32 *px = malloc((size_t)SW * SH * 4);
    if (!px) return;
    for (int y = 0; y < SH; y++)
        for (int x = 0; x < SW; x++) {
            uint32_t h = hash32((uint32_t)(y * SW + x) * 2654435761u);
            int v = 0x15 + (int)(h & 3);
            px[y * SW + x] = 0xff000000u | (Uint32)(v << 16 | (v + 1) << 8 | (v + 6));
        }
    static const int pl[2][2] = { { PLATE_H_Y, PLATE_H_B }, { PLATE_A_Y, PLATE_A_B } };
    for (int k = 0; k < 3; k++) {
        /* the header's plate, the lanes', and (drawn into its own picture) the pop-up's */
        if (k == 2) {
            make_tex(&tex_bg, px, SW, SH);
            free(px); px = malloc((size_t)POP_W * POP_H * 4);
            if (!px) return;
        }
        int pop = k == 2, stride = pop ? POP_W : SW, rows = pop ? POP_H : SH;
        int x0 = pop ? 0 : 8, w = pop ? POP_W : SW - 16, y0 = pop ? 0 : pl[k][0], hh = pop ? POP_H : pl[k][1] - pl[k][0], rr = 10;
        if (pop) for (int i = 0; i < POP_W * POP_H; i++) px[i] = 0;
        for (int y = y0; y < y0 + hh; y++)
            for (int x = x0; x < x0 + w; x++) {
                int dx = x < x0 + rr ? x0 + rr - x : x >= x0 + w - rr ? x - (x0 + w - rr - 1) : 0;
                int dy = y < y0 + rr ? y0 + rr - y : y >= y0 + hh - rr ? y - (y0 + hh - rr - 1) : 0;
                if (dx * dx + dy * dy > rr * rr) continue;
                uint32_t hsh = hash32((uint32_t)(y * 7919 + x * 104729 + k));
                int v = 0xb6 + (int)(hsh % 22) - 11;            /* the blast's speckle */
                if ((hsh >> 8) % 97 == 0) v -= 38;              /* a pit here and there */
                /* a little cloudy, as blasted metal is */
                v += (int)(5.f * sinf(x * 0.013f + y * 0.007f) * cosf(y * 0.011f - x * 0.004f));
                v += (int)(8.f * (1.f - (float)(y - y0) / hh));
                v += x - x0 < 2 || y - y0 < 2 ? 22 : (x0 + w - x <= 3 || y0 + hh - y <= 3) ? -45 : 0;
                v = v < 0 ? 0 : v > 255 ? 255 : v;
                px[y * stride + x] = 0xff000000u | (Uint32)(v << 16 | v << 8 | (v + 2 > 255 ? 255 : v + 2));
            }
        for (int y = y0 + hh; y < y0 + hh + 3 && y < SH; y++)
            for (int x = x0 + 4; x < x0 + w + 2 && x < stride; x++) if (y < rows) px[y * stride + x] = 0xff0a0b0e;
    }
    make_tex(&tex_pop, px, POP_W, POP_H);
    free(px);
}

/* the font at one size, scaled down from the big atlas once, each dot the average of what it covers (scaled as it is
 * drawn, whole rows and columns of a letter are left out and its thin strokes go) */
static SDL_Texture *font_at(int cw, int ch)
{
    static struct { int cw, ch; SDL_Texture *t; } have[24];
    int n = 0;
    for (; n < 24 && have[n].t; n++) if (have[n].cw == cw && have[n].ch == ch) return have[n].t;
    if (n == 24) return have[0].t;
    Uint32 *px = malloc((size_t)cw * FONT_COUNT * (size_t)ch * 4);
    if (!px) return have[0].t;
    const int sw = FONT_CW * FONT_X, sh = FONT_CH * FONT_X;
    float kx = (float)sw / cw, ky = (float)sh / ch;
    for (int g = 0; g < FONT_COUNT; g++)
        for (int y = 0; y < ch; y++)
            for (int x = 0; x < cw; x++) {
                float x0 = x * kx, x1 = x0 + kx, y0 = y * ky, y1 = y0 + ky, sum = 0;
                for (int j = (int)y0; j < sh && j < y1; j++)
                    for (int i = (int)x0; i < sw && i < x1; i++)
                        sum += (fminf(x1, i + 1) - fmaxf(x0, i)) * (fminf(y1, j + 1) - fmaxf(y0, j)) * font_atlas[j * FONT_ATLAS_W + g * sw + i];
                float a = sum / (kx * ky) * 1.3f;   /* (a little heavier: a thin stroke is still solid) */
                px[y * cw * FONT_COUNT + g * cw + x] = (Uint32)(a > 255 ? 255 : a) << 24 | 0xFFFFFF;
            }
    SDL_Texture *t = SDL_CreateTexture(G.ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, cw * FONT_COUNT, ch);
    if (t) { SDL_UpdateTexture(t, NULL, px, cw * FONT_COUNT * 4); SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND); }
    free(px);
    have[n].cw = cw; have[n].ch = ch; have[n].t = t;
    return t;
}

static int text(int x, int y, Uint32 c, float scale, const char *s)
{
    int cw = (int)(FONT_CW * scale), ch = (int)(FONT_CH * scale), x0 = x;
    SDL_Texture *t = font_at(cw, ch);
    SDL_SetTextureColorMod(t, c >> 16, (c >> 8) & 255, c & 255);
    for (; *s; s++) {
        int g = (unsigned char)*s - FONT_FIRST;
        if (g < 0 || g >= FONT_COUNT) g = '?' - FONT_FIRST;
        if (g) {
            SDL_Rect src = { g * cw, 0, cw, ch }, dst = { x, y, cw, ch };
            SDL_RenderCopy(G.ren, t, &src, &dst);
        }
        x += cw;
    }
    return x - x0;
}

static void textf(int x, int y, Uint32 c, float sc, const char *fmt, ...) __attribute__((format(printf, 5, 6)));
static void textf(int x, int y, Uint32 c, float sc, const char *fmt, ...)
{
    char b[256]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    text(x, y, c, sc, b);
}

static void text_right(int xr, int y, Uint32 c, float sc, const char *s)
{
    text(xr - (int)(strlen(s) * FONT_CW * sc), y, c, sc, s);
}

static void fit(char *out, size_t sz, const char *s, int maxch)
{
    int n = (int)strlen(s);
    if (n <= maxch) snprintf(out, sz, "%s", s);
    else snprintf(out, sz, "%.*s...", maxch - 3, s);
}

static void update_peaks(int k)
{
    Track *t = trk(k);
    Uint32 now = SDL_GetTicks();
    if (t->version == G.pk_version[k] && t->len == G.pk_len[k]) return;
    if (now - G.pk_time[k] < 70 && t->len == G.pk_len[k]) return;
    G.pk_version[k] = t->version; G.pk_len[k] = t->len; G.pk_time[k] = now;
    int len = t->len;
    for (int c = 0; c < LANE_W; c++) {
        long a = (long)c * len / LANE_W, b = (long)(c + 1) * len / LANE_W;
        if (b <= a) b = a + 1;
        long step = (b - a) / 48; if (step < 1) step = 1;
        float m = 0;
        for (long i = a; i < b && i < len; i += step) {
            float l = fabsf(t->buf[2 * i]), r = fabsf(t->buf[2 * i + 1]);
            if (l > m) m = l;
            if (r > m) m = r;
        }
        G.peak[k][c] = m;
    }
}

static void fmt_time(char *o, size_t sz, double s) { snprintf(o, sz, "%d:%04.1f", (int)(s / 60), fmod(s, 60)); }


/* a scatter setting's track (or the master's) settings, as a track's, and
 * which of them it is (-1: not a scatter setting) */
static int sc_view(int id, float *tp)
{
    if (id >= P_SC_MODE && id <= P_SC_ATTACK) { memcpy(tp, trk(G.sel)->p, sizeof(float) * P_TRACK_N); return id; }
    if (id >= P_MSC_MODE && id <= P_MSC_ATTACK) { msc_params(G.eng.p, tp); return P_SC_MODE + (id - P_MSC_MODE); }
    return -1;
}

static void value_str(int id, char *o, size_t sz)
{
    float stp[P_TRACK_N]; int sid = sc_view(id, stp);
    const ParamDesc *d = &PD[id]; float v = *pp(id);
    switch (d->kind) {
    case K_ENUM:
        /* following the input, a rate is how long it takes to let go */
        if ((id == P_MV1_RATE || id == P_MV2_RATE || id == P_FMV_RATE) && (int)*pp(id - 1) == MV_FOLLOW) {
            float s = mv_release((int)v);
            if (s < 1) snprintf(o, sz, "%.0f ms", s * 1000); else snprintf(o, sz, "%.1f s", s);
        } else snprintf(o, sz, "%s", d->labels[(int)v]);
        break;
    case K_PCT:
        if ((id == P_VERB_SIZE || id == P_VERB_DAMP || id == P_VERB_DIFF) && G.eng.p[P_VERB_TYPE] < 1.5f)
            snprintf(o, sz, "(fixed on the exact Bloom)");
        else if (id == P_DLY_TONE) snprintf(o, sz, "%.0f%%  (%.1f kHz)", v * 100, powf(16.f, v));
        else if (sid == P_SC_AMOUNT && stp[P_SC_TRIG] >= 0.5f) snprintf(o, sz, "%.0f%%  (Random only)", v * 100);
        else if (sid == P_SC_EVOLVE && v < 0.005f) snprintf(o, sz, "Off  (the pattern repeats)");
        else if (sid == P_SC_EVOLVE) snprintf(o, sz, "%.0f%%  of the steps change each time round", v * 100);
        else if (id == P_MSC_FB && v < 0.005f) snprintf(o, sz, "Off  (cuts up the mix as it is)");
        else if (id == P_MSC_FB) snprintf(o, sz, "%.0f%%  (cuts up its own output too)", v * 100);
        else if (id == P_GLUE && v < 0.005f) snprintf(o, sz, "Off");
        else if (id == P_GLUE) snprintf(o, sz, "%.0f%%  (holding %.1f dB now)", v * 100, G.eng.glue.gr);
        else if (id == P_VOLUME && v > 1.001f) snprintf(o, sz, "%.0f%%  (warm soft clip if it would distort)", v * 100);
        else snprintf(o, sz, d->min < 0 ? "%+.0f%%" : "%.0f%%", v * 100);
        break;
    case K_SEND:
        if (v < 0.005f) snprintf(o, sz, "Off  (dry, past the FX)");
        else if (v > 0.995f) snprintf(o, sz, "100%%  (all through the FX)");
        else snprintf(o, sz, "%.0f%%  (the rest dry)", v * 100);
        break;
    case K_SEC:
        if (G.eng.p[P_VERB_TYPE] < 1.5f) snprintf(o, sz, "%s (fixed on the exact Bloom)", G.eng.p[P_VERB_TYPE] < 0.5f ? "8 s" : "7 s");
        else snprintf(o, sz, "%.1f s", v);
        break;
    case K_HZ:
        if ((id == P_DLY_LOWCUT || id == P_VERB_LOWCUT) && v < 20.5f) snprintf(o, sz, "Off");
        else if (id == P_VERB_HICUT && v > 15999.f) snprintf(o, sz, "Off");
        else if (v >= 1000.f) snprintf(o, sz, "%.1f kHz", v / 1000.f);
        else if (v < 10.f) snprintf(o, sz, "%.2f Hz", v);
        else snprintf(o, sz, "%.0f Hz", v);
        break;
    case K_PAN:
        if (fabsf(v) < 0.005f) snprintf(o, sz, "Center");
        else snprintf(o, sz, "%s %.0f", v < 0 ? "Left" : "Right", fabsf(v) * 100);
        break;
    case K_DECAY:
        if (v < 0.0001f) snprintf(o, sz, "Off  (layers add up)");
        else if (trk(G.sel)->p[P_DECAY_MODE] > 1.5f) snprintf(o, sz, "%.*f%% per pass  (wear)", v < 0.01f ? 2 : 1, v * 100);
        else snprintf(o, sz, "%.*f%% per pass  (%.2f dB)", v < 0.01f ? 2 : 1, v * 100, 20 * log10f(1 - v));
        break;
    case K_LOOPPOS: { char t[32]; fmt_time(t, sizeof t, v * trk(G.sel)->len / CD_SR); snprintf(o, sz, "%s  (%.1f%%)", t, v * 100); } break;
    case K_ST: snprintf(o, sz, "%+.0f st  x%.3f", v, eng_rate(trk(G.sel)->p, 0)); break;
    case K_CENTS: snprintf(o, sz, "%+.0f ct", v); break;
    case K_BPM: snprintf(o, sz, "%.1f BPM  (START+L2 taps it)", v); break;
    case K_TFILT: {
        char f[16]; float hz = eng_tfilt_hz(v);
        if (hz >= 1000.f) snprintf(f, sizeof f, "%.1f kHz", hz / 1000); else snprintf(f, sizeof f, "%.0f Hz", hz);
        if (fabsf(v) < 0.005f) snprintf(o, sz, "Off  (left: low-pass, right: high-pass)");
        else snprintf(o, sz, "%s %s", v < 0 ? "LP" : "HP", f);
        break;
    }
    case K_DB: snprintf(o, sz, "%.0f dB", v); break;
    case K_GAIN: snprintf(o, sz, "%+.0f dB", v); break;
    case K_MS:
        if (id == P_DUB_ALIGN) snprintf(o, sz, "%+.0f ms%s", v, v == 0 ? "  (auto)" : v > 0 ? "  (earlier)" : "  (later)");
        else if (id == P_VERB_PRE) snprintf(o, sz, v < 0.5f ? "Off" : "%.0f ms", v);
        else if (id == P_CLOCK_OFS) snprintf(o, sz, "%+.0f ms%s", v, v == 0 ? "" : v > 0 ? "  (loops earlier)" : "  (loops later)");
        else if (sid == P_SC_ATTACK)
            snprintf(o, sz, "%.0f ms%s", v, v <= 4 ? "  (takes the click off the cuts)" : v <= 20 ? "  (soft cuts)" : "  (each cut swells in)");
        else if (id == P_DLY_TIME && G.eng.p[P_DLY_SYNC] > 0.5f) snprintf(o, sz, "(synced)");
        else snprintf(o, sz, "%.0f ms", v);
        break;
    case K_INT:
        if (id == P_BITS && v >= 16) snprintf(o, sz, "16 (off)");
        else if (sid == P_SC_VAR) snprintf(o, sz, "%.0f  (SELECT+R1: the next)", v);
        else if ((sid == P_SC_HITS || sid == P_SC_STEPS || sid == P_SC_ROT) && stp[P_SC_TRIG] < 0.5f)
            snprintf(o, sz, "%.0f  (Euclidean only)", v);
        else if (sid == P_SC_STEPS && v < 0.5f) snprintf(o, sz, "a bar (%d)", sc_bar_steps(stp, (int)G.eng.p[P_BEATS]));
        else if (sid == P_SC_HITS) snprintf(o, sz, "%d of %d", (int)fminf(v, (float)sc_cycle(stp, (int)G.eng.p[P_BEATS])),
                                            sc_cycle(stp, (int)G.eng.p[P_BEATS]));
        else if (id == P_DOWNS && v <= 1) snprintf(o, sz, "1 (off)");
        else snprintf(o, sz, "%.0f", v);
        break;
    }
}

static const char *track_state(int k, Uint32 *c)
{
    Track *t = trk(k);
    Uint32 now = SDL_GetTicks();
    if (t->rec_state == ST_REC) { *c = C_REC; return t->stop_cyc > 0 ? "REC>|" : "REC"; }
    if (t->rec_state == ST_ARMED) { *c = (now / 300) & 1 ? C_REC : C_DIM; return "ARMED"; }
    if (t->later.on >> LT_PLAY & 1) { *c = (now / 300) & 1 ? C_PLAY : C_DIM; return t->playing ? ">STOP" : ">PLAY"; }
    if (t->overdub) { *c = C_DUB; return "DUB"; }
    if (t->playing && eng_track_synced(&G.eng, k) && !G.eng.tr.running) { *c = C_ACCENT; return "WAIT"; }
    if (t->playing) { *c = C_PLAY; return t->p[P_MUTE] > 0.5f ? "MUTE" : "PLAY"; }
    if (t->len > 0) { *c = C_DIM; return "STOP"; }
    *c = C_DIM; return "EMPTY";
}

/* the loudest of a few frames from src on, wrapping round the loop */
static float seq_peak(const Track *t, int ls, int L, double src, double span)
{
    float m = 0;
    int nn = span > 24 ? 24 : span < 1 ? 1 : (int)span;
    for (int i = 0; i < nn; i++) {
        long q = (long)(src - ls + span * i / nn) % L; if (q < 0) q += L;
        q += ls; if (q >= t->len) continue;
        float l = fabsf(t->buf[2 * q]), r = fabsf(t->buf[2 * q + 1]);
        if (l > m) m = l;
        if (r > m) m = r;
    }
    return m;
}

/* the SEQ tab: track k's steps in the bar it's playing, what the pattern
 * does at each and where it is */
static void draw_seq_lane(int k, int y)
{
    Track *t = trk(k);
    int on = k == G.sel, beats = (int)G.eng.p[P_BEATS]; if (beats < 1) beats = 1;
    well(LANE_X, y, LANE_W, LANE_H, on ? C_PANEL2 : C_PANEL);
    int spb = sc_bar_steps(t->p, beats), n = spb, ls = 0, L = 0;
    if (t->len > 1 && t->rec_state != ST_REC) {
        int le; eng_play_range(&G.eng, k, &ls, &le);
        double bar = t->synced && t->cyc_rec > 0 ? t->cyc_rec : 0;
        L = le - ls;
        if (L > 0) n = sc_steps(t->p, L, bar, beats);
    }
    double SL = L > 0 ? (double)L / n : 0;
    int live = t->playing && t->sc_pos_i >= 0;
    int st = live ? t->sc_step_i : -1;
    long g0 = live ? t->sc_pass_i * n : 0;
    /* a bar's steps (at least 4, or the loop's, when they're long), up to 64 */
    int grp = spb >= 4 ? spb : n < 4 ? n : 4;
    if (grp > 64) grp = 64;
    int b0 = st >= 0 ? st / grp * grp : 0, cnt = n - b0 < grp ? n - b0 : grp;
    double step_beats = beats / sc_bar_stepsf(t->p, beats);
    int mode = (int)t->p[P_SC_MODE], cw = LANE_W / (cnt > 0 ? cnt : 1);
    float sc = cw >= 40 ? 0.6f : 0.5f;
    for (int j = 0; j < cnt; j++) {
        int idx = b0 + j, hit, slice, rev, rep, mute; double where;
        sc_decide(t->p, k, g0 + idx, idx, n, beats, &hit, &slice, &where, &rev, &rep, &mute);
        int x = LANE_X + j * cw, cy = y + 20, ch = LANE_H - 26;
        double sb = idx * step_beats;   /* the steps that start on a beat (a bar line brighter) */
        if (fabs(sb - floor(sb + 0.5)) < 1e-6) {
            int bar_line = ((long)floor(sb + 0.5)) % beats == 0;
            fill(x, y + 4, 2, 8, bar_line ? C_TEXT : C_DIM, 200);
        }
        /* the step first: a hit filled and topped in the accent, the others a thin
         * line; the audio only faintly under it */
        Uint32 c = hit ? C_ACCENT : C_WAVE;
        int a = mode == SC_OFF ? 0 : mute ? 0 : hit ? 70 : 16;
        fill(x + 2, cy, cw - 4, ch, C_BG, 255);
        if (a) fill(x + 2, cy, cw - 4, ch, c, (Uint8)a);
        if (mode != SC_OFF && !mute) fill(x + 2, cy, cw - 4, hit ? 4 : 2, c, hit ? 255 : 110);
        if (L > 1 && !mute) {
            /* the audio it plays there: its own, or the slice the pattern puts
             * there (repeated, reversed, cut short by the gate) */
            int ww = cw - 4, mid = cy + ch / 2;
            double piece = SL / (rep > 0 ? rep : 1);
            float gate = mode == SC_OFF ? 1.f : t->p[P_SC_GATE];
            col(mode == SC_OFF || !hit ? C_WAVE : C_TEXT, mode == SC_OFF ? 90 : hit ? 70 : 55);
            for (int px = 0; px < ww; px++) {
                double f = (px + 0.5) * SL / ww, f2 = mode == SC_OFF ? f : fmod(f, piece);
                if (mode != SC_OFF && gate < 0.999f && f2 / piece >= gate) continue;
                double off = mode != SC_OFF && rev ? piece - f2 : f2;
                double src = mode == SC_OFF ? ls + idx * SL + f
                           : where >= 0 ? ls + fmod(where * L + off, (double)L) : ls + slice * SL + off;
                float pk = seq_peak(t, ls, L, src, SL / ww);
                int hh = (int)(sqrtf(pk) * (ch / 2 - 1));
                SDL_RenderDrawLine(G.ren, x + 2 + px, mid - hh, x + 2 + px, mid + hh);
            }
        }
        if (idx == st) { fill(x + 2, cy - 6, cw - 4, 4, C_TEXT, 255); fill(x + 2, cy + ch + 2, cw - 4, 2, C_TEXT, 255); }
        /* what it does there */
        char gl[12] = "";
        if (mode != SC_OFF && !mute) {
            if (where >= 0) snprintf(gl, sizeof gl, "~");
            else if (slice != idx) snprintf(gl, sizeof gl, "%d", slice + 1);
            if (rep > 1) { size_t l = strlen(gl); snprintf(gl + l, sizeof gl - l, "x%d", rep); }
            if (rev) { size_t l = strlen(gl); snprintf(gl + l, sizeof gl - l, "<"); }
        }
        if (gl[0] && (int)(strlen(gl) * FONT_CW * sc) <= cw - 6) {
            int gw = (int)(strlen(gl) * FONT_CW * sc) + 4, gh = (int)(FONT_CH * sc);
            fill(x + 3, cy + 1, gw, gh, hit ? C_ACCENT : C_PANEL2, 230);
            text(x + 5, cy + 1, hit ? C_BG : C_TEXT, sc, gl);
        }
    }
    /* the playhead, where it is in the step */
    if (live && L > 0 && t->pos_i >= ls) {
        double sp = (t->pos_i - ls) / SL - b0;
        if (sp >= 0 && sp < cnt) fill(LANE_X + (int)(sp * cw), y + 14, 2, LANE_H - 16, C_TEXT, 200);
    }
    /* how it's set */
    char info[96];
    static const char *const sn[SC_N] = { "off", "shuffle", "stutter", "reverse", "chop", "scatter", "grain" };
    char pick[40];
    if (t->p[P_SC_TRIG] >= 0.5f) {
        int e = sc_cycle(t->p, beats), h = (int)t->p[P_SC_HITS] < e ? (int)t->p[P_SC_HITS] : e;
        snprintf(pick, sizeof pick, "euclid %d/%d", h, e);
        if ((int)t->p[P_SC_ROT] % e) { size_t l = strlen(pick); snprintf(pick + l, sizeof pick - l, " +%d", (int)t->p[P_SC_ROT] % e); }
    } else snprintf(pick, sizeof pick, "random %.0f%%", t->p[P_SC_AMOUNT] * 100);
    snprintf(info, sizeof info, "%s  %s  %s  var %d%s", sn[mode], pick, L_SCDIV_SHORT[(int)t->p[P_SC_DIV]],
             (int)t->p[P_SC_VAR], n > spb ? (live ? "  (this bar)" : "") : "");
    int iw = (int)(strlen(info) * FONT_CW * 0.65f);
    fill(LANE_X + LANE_W - 10 - iw, y, iw + 10, (int)(FONT_CH * 0.65f) + 2, on ? C_PANEL2 : C_PANEL, 255);
    text_right(LANE_X + LANE_W - 5, y + 1, mode == SC_OFF ? C_DIM : C_TEXT, 0.65f, info);
    if (mode == SC_OFF && on) text(LANE_X + 8, y + 1, C_DIM, 0.65f, "Scatter off: SELECT+L1, or tap SELECT for its settings");
}

/* the SEQ screen: the master scatter's steps in the bar, under the lanes */
static void draw_master_seq(int y)
{
    Engine *e = &G.eng;
    float tp[P_TRACK_N]; msc_params(e->p, tp);
    int beats = (int)e->p[P_BEATS]; if (beats < 1) beats = 1;
    int h = MSEQ_H, mode = (int)tp[P_SC_MODE], nb = sc_bar_steps(tp, beats);
    int live = e->msc.pos_ago >= 0 && e->tr.running;
    well(16, y, 76, h, C_PANEL);
    int frz = e->p[P_MSC_FREEZE] >= 0.5f;
    Uint32 stc = mode ? (live ? (frz ? C_DUB : C_PLAY) : C_DIM) : C_DIM;
    const char *sts = mode ? (live ? (frz ? "FROZEN" : "SCATTER") : "WAITS") : "off";
    text(24, y + 2, mode ? C_ACCENT : C_TEXT, 0.75f, "MIX");
    text(24, y + 20, stc, 0.6f, sts);
    well(LANE_X, y, LANE_W, h, C_PANEL);
    int cnt = nb > 64 ? 64 : nb, cw = LANE_W / cnt;
    long g = live ? e->msc.g : -1, g0 = g >= 0 ? g / nb * nb : 0;
    double step_beats = beats / sc_bar_stepsf(tp, beats);
    float sc = cw >= 40 ? 0.6f : 0.5f;
    for (int j = 0; j < cnt; j++) {
        int hit, slice, rev, rep, mute; double where;
        sc_decide(tp, MSC_TRACK, g0 + j, j, nb, beats, &hit, &slice, &where, &rev, &rep, &mute);
        int x = LANE_X + j * cw, cy = y + 8, ch = h - 12;
        double sb = j * step_beats;
        if (fabs(sb - floor(sb + 0.5)) < 1e-6)
            fill(x, y + 1, 2, 5, ((long)floor(sb + 0.5)) % beats == 0 ? C_TEXT : C_DIM, 200);
        int a = mode == SC_OFF ? 40 : mute ? 0 : hit ? 230 : 70;
        fill(x + 2, cy, cw - 4, ch, C_BG, 255);
        if (a) fill(x + 2, cy, cw - 4, ch, hit ? C_ACCENT : C_WAVE, (Uint8)a);
        if (g0 + j == g) fill(x + 2, cy + ch - 3, cw - 4, 3, C_TEXT, 255);
        char gl[12] = "";
        if (mode != SC_OFF && !mute) {
            if (where >= 0) snprintf(gl, sizeof gl, "~");
            else if (slice != j) snprintf(gl, sizeof gl, "%d", slice + 1);
            if (rep > 1) { size_t l = strlen(gl); snprintf(gl + l, sizeof gl - l, "x%d", rep); }
            if (rev) { size_t l = strlen(gl); snprintf(gl + l, sizeof gl - l, "<"); }
        }
        if (gl[0] && (int)(strlen(gl) * FONT_CW * sc) <= cw - 4)
            text(x + (cw - (int)(strlen(gl) * FONT_CW * sc)) / 2, cy + (ch - (int)(FONT_CH * sc)) / 2, hit ? C_BG : C_TEXT, sc, gl);
    }
}

static void draw_lane(int k)
{
    Track *t = trk(k);
    int y = LANE_Y + k * LANE_STEP, on = k == G.sel;
    Uint32 sc; const char *st = track_state(k, &sc);
    /* number box */
    /* stamped in the metal: the number, what it's doing, and its lamp in a ring of
     * LEDs that go round as the loop does (dark when nothing's going on) */
    if (on) {
        disc(54, y + LANE_H / 2, 50, tex_glow, C_ACCENT, 24);
        fill(14, y - 2, 80, 2, C_ACCENT, 255); fill(14, y + LANE_H, 80, 2, C_ACCENT, 255); fill(14, y, 2, LANE_H, C_ACCENT, 255);
        fill(LANE_X - 2, y - 2, LANE_W + 4, 2, C_ACCENT, 255); fill(LANE_X - 2, y + LANE_H, LANE_W + 4, 2, C_ACCENT, 255);
        fill(LANE_X + LANE_W, y, 2, LANE_H, C_ACCENT, 255);
    }
    char nb[4]; snprintf(nb, sizeof nb, "%d", k + 1);
    stamp(22, y + 4, 1.5f, 0, nb);
    stamp(22, y + LANE_H - 23, 0.8f, 1, st);
    int lit = sc != C_DIM;
    int ls, le; float frac = 0;
    if (t->rec_state == ST_REC) frac = 1;
    else if (t->len > 1) { eng_play_range(&G.eng, k, &ls, &le); if (le > ls && t->playing) frac = (float)(t->pos_i - ls) / (le - ls); }
    frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
    /* the lanes fill the screen: the ring under the number, bigger */
    int rcx = 54, rcy = y + LANE_H / 2 + 6, rr = 24, lr = 9;
    lamp_ring(rcx, rcy, rr, 20, frac, sc, lit && (t->playing || t->rec_state == ST_REC));
    lamp(rcx, rcy, lr, sc, lit);
    if ((t->p[P_MUTE] > 0.5f) != ((t->later.on >> LT_MUTE & 1) && (SDL_GetTicks() / 300 & 1))) stamp_ink(72, y + 4, 0xc0140c, 0.9f, 0, "M");
    if (G.xy_on) {
        /* the X/Y mix's gain for this track */
        int bh = LANE_H - 8, gh = (int)(bh * t->xy + 0.5f);
        fill(84, y + 4, 4, bh, C_BG, 255);
        fill(84, y + 4 + bh - gh, 4, gh, C_ACCENT, 255);
    }
    if (G.screen) { draw_seq_lane(k, y); return; }
    /* waveform */
    well(LANE_X, y, LANE_W, LANE_H, on ? C_PANEL2 : C_PANEL);
    int mid = y + LANE_H / 2;
    int tl = t->len;   /* once: the audio thread may finish an erase meanwhile */
    if (tl > 1) {
        update_peaks(k);
        int ls, le; eng_play_range(&G.eng, k, &ls, &le);
        int xs = LANE_X + (int)((long)ls * LANE_W / tl), xe = LANE_X + (int)((long)le * LANE_W / tl);
        Uint32 wc = t->rec_state == ST_REC ? C_REC : t->overdub ? C_DUB : t->p[P_MUTE] > 0.5f ? C_DIM : t->playing ? C_WAVE : C_WAVE_OFF;
        for (int c = 0; c < LANE_W; c++) {
            int x = LANE_X + c, h = (int)(sqrtf(fminf(G.peak[k][c], 1.f)) * (LANE_H / 2 - 3));   /* (a take turned up by Input gain can go past full scale) */
            int inside = t->rec_state == ST_REC || (x >= xs && x < xe);
            col(inside ? wc : C_DIM, inside ? 255 : 70);
            SDL_RenderDrawLine(G.ren, x, mid - h, x, mid + h);
        }
        if (t->rec_state != ST_REC) {
            /* bar lines of a synced take */
            if (eng_track_synced(&G.eng, k) && t->cycles >= 1 && t->cycles <= 32)
                for (int b = 1; b < (int)t->cycles; b++) fill(LANE_X + (int)(LANE_W * b / t->cycles), y, 1, LANE_H, C_DIM, 120);
            if (xs > LANE_X || xe < LANE_X + LANE_W - 2) {
                fill(xs - 1, y, 2, LANE_H, C_ACCENT, 255);
                fill(xe - 1, y, 2, LANE_H, C_ACCENT, 255);
            }
            if (t->p[P_SC_MODE] >= 0.5f && le - ls > CD_XFADE) {
                /* scatter: its slices, and where it reads */
                int L = le - ls - CD_XFADE;
                double bar = t->synced && t->cyc_rec > 0 ? t->cyc_rec : 0;
                int ns = sc_steps(t->p, L, bar, (int)G.eng.p[P_BEATS]);
                if (ns <= 128)
                    for (int j = 0; j <= ns; j++) fill(LANE_X + (int)((ls + (double)L * j / ns) * LANE_W / tl), y + LANE_H - 6, 1, 6, C_ACCENT, 200);
                if (t->playing && t->sc_pos_i >= 0) {
                    int sx = LANE_X + (int)((long)t->sc_pos_i * LANE_W / tl);
                    fill(sx - 1, y, 3, LANE_H, C_ACCENT, 230);
                }
            }
            if (t->playing) {
                int px = LANE_X + (int)((long)t->pos_i * LANE_W / tl);
                fill(px - 1, y, 2, LANE_H, C_TEXT, 230);
            }
        }
        char info[160], len[32];
        if (t->rec_state == ST_REC) {
            char tm[32]; fmt_time(tm, sizeof tm, t->rec_pos / (double)CD_SR);
            snprintf(info, sizeof info, "%s%s", tm, t->stop_cyc > 0 ? "  ends on the bar" : "");
        } else {
            describe_len(len, sizeof len, le - ls, eng_track_synced(&G.eng, k) ? t->cyc_rec : 0);
            float pan = t->p[P_PAN];
            char pn[16];
            if (fabsf(pan) < 0.005f) snprintf(pn, sizeof pn, "C");
            else snprintf(pn, sizeof pn, "%c%.0f", pan < 0 ? 'L' : 'R', fabsf(pan) * 100);
            char fx[128] = "";
            if (t->p[P_FX_SEND] < 0.005f) snprintf(fx, sizeof fx, "dry  ");
            else if (t->p[P_FX_SEND] < 0.995f) snprintf(fx, sizeof fx, "fx %.0f%%  ", t->p[P_FX_SEND] * 100);
            if (t->p[P_VERB_SEND] > 0.005f) { size_t fl = strlen(fx); snprintf(fx + fl, sizeof fx - fl, "rev %.0f%%  ", t->p[P_VERB_SEND] * 100); }
            if (t->p[P_EQ_LOW] != 0 || t->p[P_EQ_MID] != 0 || t->p[P_EQ_HIGH] != 0 || t->p[P_TFILT] != 0) { size_t fl = strlen(fx); snprintf(fx + fl, sizeof fx - fl, "eq  "); }
            if (mv_on(t->p)) { size_t fl = strlen(fx); snprintf(fx + fl, sizeof fx - fl, "moves  "); }
            if (G.xy_on) { size_t fl = strlen(fx); snprintf(fx + fl, sizeof fx - fl, "xy %.0f%%  ", t->xy * 100); }
            if (t->p[P_SC_MODE] >= 0.5f) {
                static const char *const sn[SC_N] = { "", "shuffle", "stutter", "reverse", "euclid", "scatter", "grain" };
                size_t fl = strlen(fx);
                snprintf(fx + fl, sizeof fx - fl, "%s %s  ", sn[(int)t->p[P_SC_MODE]], L_SCDIV_SHORT[(int)t->p[P_SC_DIV]]);
            }
            /* what waits for the bar (the mute's M and PLAY blink) */
            static const struct { int what; const char *s; } lt[] = { { LT_REVERSE, "rev" }, { LT_FX, "fx" }, { LT_VERB, "reverb" }, { LT_SCATTER, "scatter" } };
            for (int i = 0; i < 4; i++)
                if (t->later.on >> lt[i].what & 1) { size_t fl = strlen(fx); snprintf(fx + fl, sizeof fx - fl, ">%s %s  ", lt[i].s, t->later.v[lt[i].what] > 0.f ? "on" : "off"); }
            snprintf(info, sizeof info, "%s%s  %s%s%svol %.0f%%  %s", len, eng_track_synced(&G.eng, k) ? "" : " free",
                     t->p[P_REVERSE] > 0.5f ? "rev " : "", t->bend != 0.f ? "bend " : "", fx, t->p[P_VOLUME] * 100, pn);
        }
        int iw = (int)(strlen(info) * FONT_CW * 0.75f);
        fill(LANE_X + LANE_W - 10 - iw, y + 1, iw + 10, (int)(FONT_CH * 0.75f) + 2, C_BG, 200);
        text_right(LANE_X + LANE_W - 5, y + 2, C_TEXT, 0.75f, info);
    } else {
        const char *m = "";
        if (t->rec_state == ST_ARMED) {
            if (!t->arm_sync) m = "Waiting for signal above threshold...";
            else if (G.eng.tr.following && !G.eng.tr.running) m = "Waiting for MIDI clock (Start)...";
            else m = t->counting ? "Counting in..." : "Starts on the next bar...";
        } else if (on) m = "A records here";
        text(LANE_X + 16, mid - 10, C_DIM, 0.9f, m);
    }
}

/* the rows that aren't settings: their names, and what they show */
static const char *row_label(int id)
{
    static const char *const sn[CD_SCENES] = { "Scene 1", "Scene 2", "Scene 3", "Scene 4" };
    return id >= 0 ? PD[id].name : id == ROW_IN_DEV ? "Input device" : id == ROW_OUT_DEV ? "Output device"
         : id == ROW_BUFFER ? "Buffer" : id == ROW_LATENCY ? "Latency test" : id == ROW_ROUTING ? "Routing"
         : id == ROW_FOLDER ? "Save folder" : id == ROW_TEMPO ? "Tempo" : id == ROW_MIDI_DEV ? "MIDI in"
         : row_scene(id) >= 0 ? sn[row_scene(id)] : "Diagnostics";
}

static void row_info(int id, char *v, size_t sz, int maxch)
{
    Engine *e = &G.eng;
    char md[200];
    if (G.bio && (id == ROW_IN_DEV || id == ROW_OUT_DEV)) {
        UaStatus a; ua_status(&a);
        int in = id == ROW_IN_DEV, au = in ? a.in_auto : a.out_auto;
        const char *nm = in ? a.in_name : a.out_name;
        char t[200]; snprintf(t, sizeof t, "%s%s", au ? "Auto: " : "", nm[0] ? nm : "none");
        fit(v, sz, t, maxch);
    } else if (id == ROW_IN_DEV) fit(v, sz, G.in_name[0] ? G.in_name : "Auto (USB first, else default)", maxch);
    else if (id == ROW_OUT_DEV) fit(v, sz, G.out_name[0] ? G.out_name : "Auto (USB first, else default)", maxch);
    else if (id == ROW_BUFFER || id == ROW_LATENCY) {
        if (!G.bio) { fit(v, sz, "SDL path: n/a", maxch); return; }
        UaStatus a; ua_status(&a);
        char t[64]; float ms = 0.f; int lt = ua_latency_result(&ms);
        if (id == ROW_BUFFER) snprintf(t, sizeof t, "%s%d (~%.0f ms)", a.buffer_auto ? "Auto " : "", a.buffer, a.latency_ms);
        else if (lt == 2) snprintf(t, sizeof t, "%.1f ms", ms);
        else snprintf(t, sizeof t, "%s", lt == 1 ? "listening..." : lt == -1 ? "no return" : "< > runs it");
        fit(v, sz, t, maxch);
    }
    else if (id == ROW_ROUTING) {   /* the preset; the page itself from the audio pop-up (A is the looper's here) */
        if (!G.bio) { fit(v, sz, "SDL path: n/a", maxch); return; }
        Route r; UarChannels c; route_channels(&c, NULL);
        route_build(&r, &route_r, c.in_ch, c.out_ch, c.in_pair, c.out_pair);
        char t[160];
        snprintf(t, sizeof t, "%s%s  (the page: hold MENU, ROUTING, A)", uar_page_preset_name(&route_page),
                 r.need_trk && r.mix_base < 0 ? ", no mix" : "");
        fit(v, sz, t, maxch);
    }
    else if (row_scene(id) >= 0) {
        int i = row_scene(id);
        if (e->glide.on && e->scene_cur == i && e->scene_req != i) snprintf(v, sz, "coming in: %.0f%%", e->glide.at * 100);
        else snprintf(v, sz, "%s", !e->scene[i].used ? "empty: X keeps the mix" : e->scene_req == i ? "on the next bar..."
                 : e->scene_cur == i ? "last one in  (X, Y)" : "A brings it in");
    }
    else if (id == ROW_FOLDER) fit(v, sz, G.rec_dir, maxch);
    else if (id == ROW_TEMPO) {
        int nfol, lstate; cm_link_status(&nfol, &lstate);
        if (e->tr.linked) snprintf(v, sz, "%s %.2f BPM, %s", e->tr.wifi ? "a leader over Wi-Fi" : "a leading Brick (USB link)", e->tr.bpm, e->tr.running ? "playing" : "stopped");
        else if (e->tr.bpm > 0) snprintf(v, sz, "MIDI clock %.1f BPM, %s%s", e->tr.bpm, e->tr.ext_run ? "playing" : "stopped",
                                         e->tr.following ? "" : "  (not followed)");
        else if (e->tr.cyc > 0) snprintf(v, sz, "bar %.3f s (%s)%s", e->tr.cyc / CD_SR, eng_tempo_bar(e->p) > 0 ? "set tempo" : "first loop",
                                         nfol ? (nfol == 1 ? ", leading a Brick" : ", leading Bricks") : wifi_leads() ? ", leading over Wi-Fi" : "");
        else snprintf(v, sz, "no bar yet: the first synced loop sets it");
    } else if (id == ROW_MIDI_DEV) {
        cm_devices(md, sizeof md);
        fit(v, sz, md[0] ? md : "none (plug in a USB MIDI device)", maxch);
    }
    else snprintf(v, sz, "%s | in %.1f kHz | %d in devs | xrun %u/%u | btn %d | %s",
                  SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "?",
                  e->in_ratio * CD_SR / 1000.0, SDL_GetNumAudioDevices(1), (unsigned)e->overruns, (unsigned)e->underruns, G.last_raw_btn,
                  G.midi_last[0] ? G.midi_last : "no MIDI yet");
}

/* ------------------------------------------- the settings pop-ups */

/* a control's name under its column's title: "Delay time" is "Time" under DELAY */
static void grid_name(int id, char *o, size_t sz)
{
    const char *n = PD[id].name;
    static const char *const pre[] = { "Master ", "Delay ", "Reverb " };
    for (int i = G.page == PG_FX ? 1 : 0; i < (G.page == PG_FX ? 3 : 1); i++) {
        size_t l = strlen(pre[i]);
        if (!strncmp(n, pre[i], l) && n[l]) { n += l; break; }
    }
    if (!strcmp(n, "Reverb")) n = "Type";
    /* shorter where the column's title says the rest */
    static const struct { int id; const char *n; } ab[] = {
        { P_LOOP_START, "Start" }, { P_LOOP_END, "End" }, { P_FINE, "Fine" }, { P_DECAY, "Decay" }, { P_DECAY_MODE, "Mode" }, { P_REVERSE, "Rev" }, { P_VOLUME, "Vol" },
        { P_PINGPONG, "Ping" }, { P_DLY_MIX, "Mix" }, { P_SC_AMOUNT, "Amt" }, { P_MSC_AMOUNT, "Amt" },
        { P_SC_EVOLVE, "Evolve" }, { P_SC_ATTACK, "Attack" }, { P_MSC_ATTACK, "Attack" }, { P_IN_GAIN, "Gain" }, { P_MONITOR, "Monitor" }, { P_TRIGGER, "Trigger" }, { P_THRESH, "Thresh" },
        { P_AUTOPLAY, "Auto loop" }, { P_IN_FX_SEND, "FX" }, { P_IN_VERB_SEND, "Reverb" }, { P_IN_PRINT, "Record" },
        { P_MASTER, "Master" }, { P_SAVE_FMT, "Save as" }, { P_IN_CHAN, "Channels" }, { P_OUT_MONO, "Output" }, { P_BEATS, "Beats" }, { P_CLOCK_OFS, "Offset" },
        { P_CLOCK_START, "Start in" }, { P_CLOCK_OUT, "Clock out" }, { P_START_OUT, "Start out" },
        { P_IN_DIV, "Ratio" }, { P_OUT_DIV, "Ratio" }, { P_REC_WAIT, "Rec waits" }, { P_WAIT, "Buttons" }, { P_WIFI, "Wi-Fi" }, { P_SC_ROT, "Rotate" }, { P_SYNC, "Length" },
        { P_FX_SEND, "FX" }, { P_VERB_SEND, "Reverb" },
        { P_SC_MODE, "Mode" }, { P_MSC_MODE, "Mode" }, { P_SC_DIV, "Slice" }, { P_MSC_DIV, "Slice" },
        { P_SC_TRIG, "Picks" }, { P_MSC_TRIG, "Picks" }, { P_SC_BARS, "Length" }, { P_MSC_BARS, "Length" },
        { P_SC_VAR, "Var" }, { P_MSC_VAR, "Var" }, { P_MSC_FB, "Fdbk" },
        { P_EQ_LOW, "Low" }, { P_EQ_MID, "Mid" }, { P_EQ_HIGH, "High" }, { P_TFILT, "Filter" }, { P_TRES, "Reso" },
        { P_GLUE_ATT, "Attack" }, { P_GLUE_REL, "Release" }, { P_TEMPO_ON, "Bar" }, { P_TEMPO, "BPM" }, { P_CLICK, "Click" }, { P_CLICK_LVL, "Level" },
        { P_SCENE_WHEN, "Scenes" }, { P_SCENE_GLIDE, "Glide" },
        { P_MV1_TO, "Moves" }, { P_MV1_SHAPE, "Shape" }, { P_MV1_RATE, "Rate" }, { P_MV1_DEPTH, "Depth" },
        { P_MV2_TO, "Moves" }, { P_MV2_SHAPE, "Shape" }, { P_MV2_RATE, "Rate" }, { P_MV2_DEPTH, "Depth" },
        { P_FMV_TO, "Moves" }, { P_FMV_SHAPE, "Shape" }, { P_FMV_RATE, "Rate" }, { P_FMV_DEPTH, "Depth" }, { P_CAP_BARS, "Capture bars" },
        { P_BITS, "Bits" }, { P_DOWNS, "Down" }, { P_RESO, "Reso" }, { P_DLY_DRIVE, "Sat" }, { P_DLY_WOW_RATE, "Rate" },
        { P_VERB_PRE, "Pre" }, { P_VERB_DAMP, "Damp" }, { P_VERB_DIFF, "Diff" }, { P_VERB_LOWCUT, "Lo cut" },
        { P_VERB_HICUT, "Hi cut" }, { P_DLY_LOWCUT, "Lo cut" }, { P_DLY_FB, "Fdbk" },
    };
    for (size_t i = 0; i < sizeof ab / sizeof ab[0]; i++) if (ab[i].id == id) n = ab[i].n;
    snprintf(o, sz, "%s", n);
    if (o[0] >= 'a' && o[0] <= 'z') o[0] -= 32;
}

/* settings that do nothing as things are set: greyed out */
static int grid_off(int id)
{
    float tp[P_TRACK_N]; int sid = sc_view(id, tp);
    if ((id == P_VERB_SIZE || id == P_VERB_DAMP || id == P_VERB_DIFF || id == P_VERB_TIME) && G.eng.p[P_VERB_TYPE] < 1.5f) return 1;
    if (id == P_DLY_TIME && G.eng.p[P_DLY_SYNC] > 0.5f) return 1;
    if (id == P_CUTOFF || id == P_RESO) return G.eng.p[P_FILT_MODE] < 0.5f;
    if (sid == P_SC_AMOUNT) return tp[P_SC_TRIG] >= 0.5f;
    if (sid == P_SC_HITS || sid == P_SC_STEPS || sid == P_SC_ROT) return tp[P_SC_TRIG] < 0.5f;
    if (sid >= 0 && sid != P_SC_MODE) return tp[P_SC_MODE] < 0.5f;
    if (id == P_MSC_FB || id == P_MSC_FREEZE) return G.eng.p[P_MSC_MODE] < 0.5f;
    if (id == P_TEMPO) return G.eng.p[P_TEMPO_ON] < 0.5f;
    if ((id > P_MV1_TO && id <= P_MV1_DEPTH) || (id > P_MV2_TO && id <= P_MV2_DEPTH) || (id > P_FMV_TO && id <= P_FMV_DEPTH))
        return *pp(id <= P_MV1_DEPTH ? P_MV1_TO : id <= P_MV2_DEPTH ? P_MV2_TO : P_FMV_TO) < 0.5f;
    if (id == P_TRES) return G.eng.trk[G.sel].p[P_TFILT] == 0;
    if (id == P_GLUE_ATT || id == P_GLUE_REL) return G.eng.p[P_GLUE] < 0.005f;
    if (id == P_CLOCK_START && (int)G.eng.p[P_WIFI] % 2) return 0;                 /* a leader over Wi-Fi may be */
    if (id == P_CLOCK_START || id == P_IN_DIV) return G.eng.p[P_CLOCK] < 0.5f;     /* no clock followed */
    if (id == P_START_OUT || id == P_OUT_DIV) return G.eng.p[P_CLOCK_OUT] < 0.5f;  /* none sent */
    return 0;
}

/* a few choices, short enough to show side by side */
static const char *const *grid_segs(int id, int *n)
{
    static const char *const filt[] = { "Off", "LP", "HP", "BP" }, *const dec[] = { "Dub", "Fade", "Wear" },
                             *const len[] = { "Sync", "Free" }, *const trig[] = { "Random", "Euclid" },
                             *const bars[] = { "1", "2", "4", "8" };
    switch (id) {
    case P_FILT_MODE: *n = 4; return filt;
    case P_CLOCK: { static const char *const c[] = { "Internal", "MIDI", "Auto" }; *n = 3; return c; }
    case P_CLOCK_START: { static const char *const c[] = { "Follow", "Ignore" }; *n = 2; return c; }
    case P_TRIGGER: { static const char *const c[] = { "Instant", "Level" }; *n = 2; return c; }
    case P_IN_PRINT: { static const char *const c[] = { "Dry", "Wet" }; *n = 2; return c; }
    case P_SAVE_FMT: { static const char *const c[] = { "16-bit", "32 float" }; *n = 2; return c; }
    case P_IN_CHAN: { static const char *const c[] = { "Stereo", "Mono", "Left", "Right" }; *n = 4; return c; }
    case P_OUT_MONO: { static const char *const c[] = { "Stereo", "Mono" }; *n = 2; return c; }
    case P_STRETCH: { static const char *const c[] = { "Tape", "Stretch" }; *n = 2; return c; }
    case P_TEMPO_ON: { static const char *const c[] = { "Loop", "Set" }; *n = 2; return c; }
    case P_CLICK: { static const char *const c[] = { "Off", "Rec", "On" }; *n = 3; return c; }
    case P_COUNT_IN: { static const char *const c[] = { "Off", "1 bar", "2 bars" }; *n = 3; return c; }
    case P_WIFI: { static const char *const c[] = { "Off", "Auto", "Lead", "Follow" }; *n = 4; return c; }
    case P_WAIT: { static const char *const c[] = { "Now", "Beat", "Bar", "2 bars", "4 bars" }; *n = 5; return c; }
    case P_SCENE_WHEN: { static const char *const c[] = { "Bar", "Now" }; *n = 2; return c; }
    case P_CAP_BARS: *n = 4; return bars;
    case P_AUTOSAVE: { static const char *const c[] = { "Off", "On", "Reopen" }; *n = 3; return c; }
    case P_DECAY_MODE: *n = 3; return dec;
    case P_SYNC: *n = 2; return len;
    case P_SC_TRIG: case P_MSC_TRIG: *n = 2; return trig;
    case P_SC_BARS: case P_MSC_BARS: *n = 4; return bars;
    }
    return NULL;
}

/* the value, short: what's in brackets is left for the footer */
static void grid_value(int id, char *o, size_t sz)
{
    static const char *const verb[] = { "Bloom 1 exact", "Bloom 2 exact", "Bloom 1 adj", "Bloom 2 adj" };
    if (id == P_TEMPO) { snprintf(o, sz, "%.1f", G.eng.p[P_TEMPO]); return; }
    if (id == P_VERB_TYPE) { snprintf(o, sz, "%s", verb[(int)G.eng.p[P_VERB_TYPE] & 3]); return; }
    if (id == P_DLY_TIME && G.eng.p[P_DLY_SYNC] > 0.5f) { snprintf(o, sz, "sync"); return; }
    if (id == P_SCENE_GLIDE) { static const char *const c[] = { "Off", "1/2 bar", "1 bar", "2 bars", "4 bars", "8 bars", "16 bars" }; snprintf(o, sz, "%s", c[(int)*pp(id)]); return; }
    if ((id == P_MV1_SHAPE || id == P_MV2_SHAPE || id == P_FMV_SHAPE) && (int)*pp(id) == MV_FOLLOW) { snprintf(o, sz, "Follow"); return; }
    if (id == P_DLY_WOW_RATE) { snprintf(o, sz, "%.1fHz", *pp(id)); return; }
    if (id == P_SC_DIV || id == P_MSC_DIV) { snprintf(o, sz, "%s", L_SCDIV_SHORT[(int)*pp(id)]); return; }
    if (id == P_DLY_SYNC) { snprintf(o, sz, "%s", (int)*pp(id) ? L_DSYNC[(int)*pp(id)] : "Free"); char *b = strstr(o, " bar"); if (b) *b = 0; return; }
    char v[300]; value_str(id, v, sizeof v);
    if (v[0] == '(') { snprintf(o, sz, "-"); return; }
    char *c = strstr(v, "  "); if (c) *c = 0;
    c = strstr(v, " ("); if (c) *c = 0;
    if (PD[id].kind == K_DECAY) { c = strstr(v, " per pass"); if (c) *c = 0; }
    if (PD[id].kind == K_PAN) {
        float pn = *pp(id);
        if (fabsf(pn) < 0.005f) snprintf(v, sizeof v, "C"); else snprintf(v, sizeof v, "%c%.0f", pn < 0 ? 'L' : 'R', fabsf(pn) * 100);
    }
    if (!strncmp(v, "a bar", 5)) snprintf(v, sizeof v, "bar");
    c = strstr(v, " Hz"); if (c) memmove(c, c + 1, strlen(c));
    c = strstr(v, " kHz"); if (c) memmove(c, c + 1, strlen(c));
    c = strstr(v, " of "); if (c) memmove(c + 1, c + 4, strlen(c + 4) + 1), *c = '/';
    snprintf(o, sz, "%.*s", (int)sz - 1, v);
}

/* a readout on black Dymo tape, from x (smaller when it's tight, left out when it won't fit: the footer has it) */
static void tape_l(int x, int y, Uint32 c, float ts, const char *v, int room)
{
    if ((int)(strlen(v) * FONT_CW * ts) + 8 > room) ts = 0.55f;
    int tw = (int)(strlen(v) * FONT_CW * ts), th = (int)(FONT_CH * ts);
    if (tw + 8 > room) return;
    fill(x, y - 1, tw + 8, th + 2, 0x101114, 255);
    fill(x, y + th + 1, tw + 8, 1, INK_LIGHT, 120);
    text(x + 4, y, c, ts, v);
}

/* a knob, pointing its teardrop nub at v (0..1, from 7:30 round to 4:30); the big and the middle
 * ones have a white line too, as the pedals' main knob does. Punched dots for the positions of a selector
 * (and the middle of one that goes either way). It reaches 1.3 r with its nub. */
#define KNOB_A0 (0.75f * 3.14159265f)
#define KNOB_SPAN (1.5f * 3.14159265f)
static void knob(int cx, int cy, int r, float v, int bip, int n, int off, int line)
{
    float a = KNOB_A0 + KNOB_SPAN * v, ca = cosf(a), sa = sinf(a);
    int nd = n > 1 ? n : bip ? 1 : 0;
    for (int i = 0; i < nd; i++) {
        float t = n > 1 ? (float)i / (n - 1) : 0.5f, b = KNOB_A0 + KNOB_SPAN * t;
        float rr = r * 1.42f + 3;
        int dx = cx + (int)lroundf(rr * cosf(b)), dy = cy + (int)lroundf(rr * sinf(b));
        disc(dx, dy + 1, 1.9f, tex_disc, INK_LIGHT, 200);
        disc(dx, dy, 1.7f, tex_disc, INK, 255);
    }
    /* its shadow on the metal, the nub's too */
    disc(cx + 2, cy + 3, r + 2.f, tex_disc, 0x4d4f53, 140);
    for (int i = 0; i <= 10; i++) {
        float f = 0.7f + 0.6f * i / 10, nr = r * (0.33f - 0.27f * i / 10);
        disc(cx + 2 + (int)lroundf(ca * r * f), cy + 3 + (int)lroundf(sa * r * f), nr + 1, tex_disc, 0x4d4f53, 110);
    }
    /* the nub: a teardrop growing out of the skirt */
    for (int i = 0; i <= 14; i++) {
        float f = 0.68f + 0.62f * i / 14, nr = r * (0.34f - 0.29f * i / 14);
        disc(cx + (int)lroundf(ca * r * f), cy + (int)lroundf(sa * r * f), nr, tex_disc, 0x17181b, 255);
    }
    for (int i = 0; i <= 8; i++) {   /* its ridge catching the light */
        float f = 0.95f + 0.3f * i / 8;
        disc(cx + (int)lroundf(ca * r * f - sa * r * 0.05f), cy + (int)lroundf(sa * r * f + ca * r * 0.05f) - 1,
             r * 0.045f + 0.4f, tex_disc, 0x55585e, 200);
    }
    if (tex_knob) {
        SDL_Rect d = { cx - r, cy - r, 2 * r, 2 * r };
        SDL_SetTextureAlphaMod(tex_knob, 255);
        SDL_SetTextureColorMod(tex_knob, 255, 255, 255);
        SDL_RenderCopy(G.ren, tex_knob, NULL, &d);
    }
    if (line) {
        Uint32 lc = off ? 0x7d8085 : 0xf4f4f2;
        for (int i = 0; i <= 10; i++) {
            float f = 0.25f + 0.62f * i / 10;
            disc(cx + (int)lroundf(ca * r * f), cy + (int)lroundf(sa * r * f), r * 0.06f + 0.6f, tex_disc, lc, 255);
        }
    }
    if (off) disc(cx, cy, r + 1.f, tex_disc, ALU, 90);   /* doing nothing now: dulled */
}

/* a mini toggle on its nut: lever up (-1), down (1) or in the middle (0) */
static void toggle(int cx, int cy, int dir, float k)
{
    disc(cx + 1, cy + 2, 10 * k, tex_disc, 0x55575b, 140);
    disc(cx, cy, 9.5f * k, tex_disc, 0x5e6166, 255);
    disc(cx, cy, 8 * k, tex_disc, 0xd3d5d7, 255);
    disc(cx, cy, 4 * k, tex_disc, 0x2a2b2e, 255);
    if (!dir) { disc(cx, cy, 4.6f * k, tex_disc, 0x4a4c50, 255); disc(cx, cy, 3.8f * k, tex_disc, 0xf2f2f0, 255); disc(cx - 1, cy - 1, 1.4f * k, tex_disc, 0xffffff, 255); return; }
    int n = (int)(12 * k), tip = cy + dir * (int)(14 * k);
    for (int i = 0; i <= n; i++) disc(cx, cy + dir * i, (2.9f - 0.6f * i / n) * k, tex_disc, 0x4a4c50, 255);
    for (int i = 0; i <= n; i++) disc(cx, cy + dir * i, (2.2f - 0.6f * i / n) * k, tex_disc, 0xe2e3e4, 255);
    disc(cx, tip, 4.0f * k, tex_disc, 0x4a4c50, 255);
    disc(cx, tip, 3.3f * k, tex_disc, 0xf4f4f2, 255);
    disc(cx - 1, tip - 1, 1.2f * k, tex_disc, 0xffffff, 255);
}

/* 2: a column's main knob, big; 0: a trim, small; else 1 */
static int knob_size(int id)
{
    switch (id) {
    case P_VOLUME: case P_PITCH: case P_DRIVE: case P_CUTOFF: case P_DLY_MIX: case P_VERB_LEVEL:
    case P_IN_GAIN: case P_MASTER: case P_SC_AMOUNT: case P_MSC_AMOUNT: case P_FX_SEND: case P_BEATS: case P_TFILT: case P_GLUE: case P_TEMPO:
        return 2;
    case P_FINE: case P_CLOCK_OFS: case P_DUB_ALIGN: case P_SC_ROT: case P_MSC_ROT: case P_DLY_WOW_RATE:
    case P_THRESH: case P_IN_DIV: case P_OUT_DIV: case P_SC_VAR: case P_MSC_VAR: case P_DOWNS: case P_RESO:
        return 0;
    }
    return 1;
}

/* a control on the plate: its name stamped, a knob or a toggle to work it, and what it's
 * set to on tape; the selected one ringed in orange */
#define CELL_T 0.95f                       /* its text */
#define CELL_LH ((int)(FONT_CH * CELL_T))  /* ... a line of it */

/* the size a text fits the room at, from ts down */
static float fit_ts(const char *s, float ts, int room, int sp)
{
    while (ts > 0.6f && stamp_w(s, ts, sp) > room) ts -= 0.05f;
    return ts;
}

/* a value on tape, in the middle of a cell */
static void tape_c(int x, int w, int y, Uint32 c, const char *v)
{
    float ts = fit_ts(v, CELL_T, w - 12, 0);
    tape_l(x + (w - (int)(strlen(v) * FONT_CW * ts) - 8) / 2, y, c, ts, v, w - 2);
}

static void grid_cell(int x, int y, int w, int h, int id, int on)
{
    if (on) {
        disc(x + w / 2, y + h / 2, w * 0.5f, tex_glow, C_ACCENT, 26);
        fill(x - 3, y - 3, w + 6, 3, C_ACCENT, 255); fill(x - 3, y + h, w + 6, 3, C_ACCENT, 255);
        fill(x - 3, y, 3, h, C_ACCENT, 255); fill(x + w, y, 3, h, C_ACCENT, 255);
    }
    if (id < 0) {
        /* a scene, device, folder or what's going on: words, not a control */
        int sel = id == ROW_IN_DEV || id == ROW_OUT_DEV || (G.bio && (id == ROW_BUFFER || id == ROW_LATENCY || id == ROW_ROUTING)), sc = row_scene(id);
        char v[300]; int maxch = (int)((w - 24) / (FONT_CW * 0.9f));
        row_info(id, v, sizeof v, maxch);
        if ((int)strlen(v) > maxch) { char t[300]; fit(t, sizeof t, v, maxch); snprintf(v, sizeof v, "%s", t); }
        stamp(x + 10, y + 8, fit_ts(row_label(id), CELL_T, w - (sel ? 60 : 20), 1), 1, row_label(id));
        if (sel) stamp(x + w - 10 - stamp_w("< >", 0.9f, 0), y + 8, 0.9f, 0, "< >");
        if (sc >= 0) lamp(x + w - 22, y + 20, 8, G.eng.scene_cur == sc ? C_ACCENT : C_PLAY, G.eng.scene[sc].used);
        int ty = y + 14 + CELL_LH;
        fill(x + 8, ty, (int)(strlen(v) * FONT_CW * 0.9f) + 8, (int)(FONT_CH * 0.9f) + 4, 0x101114, 255);
        text(x + 12, ty + 2, on && (sel || sc >= 0) ? C_ACCENT : C_TEXT, 0.9f, v);
        return;
    }
    /* the value on tape, the control as big as the room allows, its name stamped under it, as on the pedals */
    const ParamDesc *d = &PD[id];
    int off = grid_off(id);
    char nm[48], v[64]; grid_name(id, nm, sizeof nm);
    Uint32 ink = off ? INK_OFF : INK, vc = off ? C_DIM : on ? C_ACCENT : C_TEXT;
    float val = *pp(id), ts = fit_ts(nm, CELL_T, w - 6, 1);
    int nseg = 0; const char *const *seg = d->kind == K_ENUM ? grid_segs(id, &nseg) : NULL;
    int vy = y + 4, cx = x + w / 2, cy = y + 4 + CELL_LH + (h - 8 - 2 * CELL_LH) / 2, room = h - 12 - 2 * CELL_LH;
    stamp_ink(x + (w - stamp_w(nm, ts, 1)) / 2, y + h - CELL_LH - 2, ink, ts, 1, nm);
    int onoff = d->kind == K_ENUM && d->labels == L_ONOFF;
    if (onoff || (seg && nseg <= 3)) {
        /* a toggle: up for on (or the first choice), down for off (or the last), the middle
         * for the one between; its positions stamped beside it */
        int n = onoff ? 2 : nseg, idx = onoff ? (val > 0.5f ? 0 : 1) : (int)(val + 0.5f);
        float k = room / 40.f; if (k > 2.2f) k = 2.2f;
        toggle(cx, cy, n == 3 && idx == 1 ? 0 : idx == 0 ? -1 : 1, k);
        for (int i = 0; i < n; i++) {
            char m[4];
            if (onoff) snprintf(m, sizeof m, "%s", i ? "0" : "1");
            else snprintf(m, sizeof m, "%.1s", seg[i]);
            int my = cy + (n == 3 ? i - 1 : i ? 1 : -1) * (int)(14 * k) - (int)(FONT_CH * 0.4f);
            stamp_ink(cx + (int)(14 * k), my, ink, 0.8f, 0, m);
        }
        const char *sv = onoff ? (val > 0.5f ? "ON" : "OFF") : seg[idx < 0 ? 0 : idx >= nseg ? nseg - 1 : idx];
        if (onoff) {
            /* and its lamp */
            int lx = x + (w - 24 - stamp_w(sv, CELL_T, 1)) / 2;
            lamp(lx + 8, vy + 11, 7, on ? C_ACCENT : C_PLAY, val > 0.5f && !off);
            stamp_ink(lx + 24, vy, ink, CELL_T, 1, sv);
        } else tape_c(x, w, vy, vc, sv);
        return;
    }
    /* a knob: a selector for a list of choices, else a pot (from the middle when it goes either way).
     * In three sizes, as on the pedals: the big one for what a column is mostly for, the small ones for trims */
    int size = knob_size(id), n = 0, big = (int)(room / 2 / 1.27f), wr = (int)((w / 2 - 6) / 1.3f);
    if (big > wr) big = wr;
    if (big > 54) big = 54;
    int kr = size == 2 ? big : size == 1 ? big * 9 / 10 : big * 3 / 4;
    float t = (val - d->min) / (d->max - d->min); t = t < 0 ? 0 : t > 1 ? 1 : t;
    if (d->kind == K_ENUM) { n = (int)(d->max - d->min) + 1; if (n > 12) n = 0; }   /* (too many for dots) */
    knob(cx, cy, kr, t, d->min < 0 && d->max > 0, n, off, size > 0);
    const MoveState *mv = id == P_MV1_DEPTH ? &trk(G.sel)->mv[0] : id == P_MV2_DEPTH ? &trk(G.sel)->mv[1] : id == P_FMV_DEPTH ? &G.eng.fmv : NULL;
    if (mv && !off) {
        /* where the move is now: a light going round outside the knob, from the middle */
        float m = 0.5f + 0.5f * mv->out * val, a = KNOB_A0 + KNOB_SPAN * m, rr = kr * 1.42f + 3;
        disc(cx + (int)lroundf(rr * cosf(a)), cy + (int)lroundf(rr * sinf(a)), 4.f, tex_disc, C_ACCENT, 255);
    }
    if (seg) snprintf(v, sizeof v, "%s", seg[(int)(val + 0.5f) < nseg ? (int)(val + 0.5f) : 0]);
    else grid_value(id, v, sizeof v);
    tape_c(x, w, vy, vc, v);
}

/* a one-screen page: its columns, on one screen or two (GBREAK), the one with the selected control showing */
static void draw_grid(int x0, int w, int y0, int y1)
{
    int pg = G.page, cur = PAGE_ROWS[pg][G.sel_row[pg]];
    const int *g = GRID[pg];
    int brk = -1, end = 0, first = 0, last;
    for (; g[end] != ROW_END; end++) if (g[end] == GBREAK) brk = end;
    last = end;
    if (brk >= 0) {
        int two = 0;
        for (int i = brk; i < end; i++) two |= g[i] == cur;
        if (two) first = brk + 1; else last = brk;
        /* what the other screen has, along the bottom */
        char m[120]; snprintf(m, sizeof m, "%s", two ? "UP:" : "DOWN:");
        for (int i = two ? 0 : brk; i < (two ? brk : end); i++)
            if (g[i] <= GCOL(0)) { char t[48]; snprintf(t, sizeof t, GRID_TITLE[GCOL(0) - g[i]], G.sel + 1); size_t l = strlen(m); snprintf(m + l, sizeof m - l, "  %s", t); }
        float ts = fit_ts(m, 0.8f, w - 60, 1);
        y1 -= 28;
        stamp(x0 + 2, y1 + 5, ts, 1, m);
        lamp(x0 + w - 34, y1 + 14, 6, C_ACCENT, !two); lamp(x0 + w - 12, y1 + 14, 6, C_ACCENT, two);
    }
    int ncol = 0;
    for (int i = first; i < last; i++) ncol += g[i] <= GCOL(0);
    int gap = 12, cw = (w - (ncol - 1) * gap) / (ncol ? ncol : 1), th = 34, c = -1, r = 0, rh = 0;
    for (int i = first; i < last; i++) {
        int id = g[i], x = x0 + c * (cw + gap), y = y0 + th + r * rh;
        if (id <= GCOL(0)) {
            c++; r = 0; x += cw + gap;
            int rows = 0;
            for (int j = i + 1; j < last && g[j] > GCOL(0); j++) { rows++; if (g[j] == GPAIR) j += 2; }
            rh = (y1 - y0 - th) / (rows < 3 ? 3 : rows);
            char t[48]; snprintf(t, sizeof t, GRID_TITLE[GCOL(0) - id], G.sel + 1);
            stamp(x + 2, y0 + 1, fit_ts(t, CELL_T, cw - 4, 2), 2, t);
            fill(x, y0 + th - 9, cw, 1, INK, 110);
            fill(x, y0 + th - 8, cw, 1, INK_LIGHT, 150);
            continue;
        }
        if (id == GPAIR) {
            int a = g[++i], b = g[++i], hw = (cw - 6) / 2;
            grid_cell(x + 2, y, hw - 2, rh - 8, a, a == cur);
            grid_cell(x + cw - hw, y, hw - 2, rh - 8, b, b == cur);
        } else grid_cell(x + 2, y, cw - 4, rh - 8, id, id == cur);
        r++;
    }
}

/* ------------------------------------------------------- self-update */

/* a few seconds after starting (so Wi-Fi is up), then every minute until GitHub has answered, five tries */
static void update_watch(Uint32 now)
{
    const UpdateStatus *u = update_status();
    static int logged;
    if ((u->state == UP_CURRENT || u->state == UP_AVAILABLE) && !logged) {
        logged = 1;
        fprintf(stderr, "[conduit] update: the latest release is v%s, this is v" CONDUIT_VERSION "\n", u->latest);
    }
    if (G.upd_auto && (u->state == UP_IDLE || u->state == UP_CHECK_FAILED) && G.upd_tries < 5 &&
        (Sint32)(now - G.upd_next) >= 0) {
        if (u->state == UP_CHECK_FAILED) fprintf(stderr, "[conduit] %s\n", u->err);
        G.upd_tries++;
        G.upd_next = now + 60000;
        update_check_start();
    }
    if (u->state == UP_AVAILABLE && !G.upd_asked) G.upd_asked = G.upd_open = 1;
    /* the check has answered (or won't be made, or gave up), and no prompt is up: brickio's audio mode
     * turns Wi-Fi off from here, for steadier audio (CONDUIT_WIFI=1 keeps it on). The prompt is only
     * offered at the start, while Wi-Fi is still on */
    static int wifi_handed, wifi_off;
    if (!wifi_handed && (!G.upd_auto || u->state == UP_CURRENT || (u->state == UP_CHECK_FAILED && G.upd_tries >= 5) ||
                         (u->state == UP_AVAILABLE && !G.upd_open))) {
        wifi_handed = 1;
    }
    /* (and Wi-Fi sync needs it, on again if it was off) */
    ws_mode((int)G.eng.p[P_WIFI]);
    if (wifi_off != (wifi_handed && G.eng.p[P_WIFI] < 0.5f)) ua_wifi(!(wifi_off = !wifi_off));
    if (u->state == UP_INSTALLED && !G.relaunch_at) {
        fprintf(stderr, "[conduit] update: v%s installed, relaunching\n", u->latest);
        G.relaunch_at = now + 1200; /* long enough to read "restarting" */
        if (!G.relaunch_at) G.relaunch_at = 1;
    }
    if (G.relaunch_at && (Sint32)(now - G.relaunch_at) >= 0) { G.running = 0; G.quit_why = "closing to start the updated version"; }
}

/* A updates (or tries again), B or MENU closes the prompt */
static void update_input(int a)
{
    const UpdateStatus *u = update_status();
    if (u->state == UP_INSTALLING || u->state == UP_INSTALLED) return;
    if (a == A_A && (u->state == UP_AVAILABLE || u->state == UP_FAILED)) { update_install_start("."); return; }
    if (a == A_B || a == A_MENU) {
        G.upd_open = 0;
        if (u->state == UP_AVAILABLE) toast(0, "v%s will be offered again next time", u->latest);
    }
}

static void text_c(int y, Uint32 c, float sc, const char *s)
{
    text((SW - (int)(strlen(s) * FONT_CW * sc)) / 2, y, c, sc, s);
}

static void pop_fill(int x, int y, int w, int h, unsigned rgb, void *ud) { (void)ud; fill(x, y, w, h, rgb, 255); }
static void pop_text(int x, int y, const char *t, unsigned rgb, void *ud) { (void)ud; text(x, y, rgb, 1.f, t); }

static void draw_update(void)
{
    if (!G.upd_open) return;
    const UpdateStatus *u = update_status();
    int st = u->state, w = 720, h = 330, x = (SW - w) / 2, y = 190;
    char b[200];
    fill(0, 0, SW, SH, 0x000000, 150);
    fill(x, y, w, h, C_PANEL, 255);
    fill(x, y, w, 4, C_ACCENT, 255);
    snprintf(b, sizeof b, "Conduit v%s is out", u->latest);
    text_c(y + 30, C_ACCENT, 1.5f, b);
    text_c(y + 84, C_DIM, 0.9f, "this is v" CONDUIT_VERSION);
    if (st == UP_INSTALLING || st == UP_INSTALLED) {
        int bw = 520, bx = (SW - bw) / 2, p = st == UP_INSTALLED ? 100 : u->progress;
        p = p < 0 ? 0 : p > 100 ? 100 : p;
        fill(bx, y + 150, bw, 24, C_BG, 255);
        fill(bx + 3, y + 153, (bw - 6) * p / 100, 18, C_ACCENT, 255);
        if (st == UP_INSTALLED) snprintf(b, sizeof b, "updated - restarting...");
        else snprintf(b, sizeof b, "downloading... %d%%", p);
        text_c(y + 196, C_TEXT, 1.f, b);
        return;
    }
    if (st == UP_FAILED) {
        char e[70]; fit(e, sizeof e, u->err, 60);
        text_c(y + 146, C_REC, 1.f, e);
        text_c(y + 186, C_DIM, 0.9f, "nothing was changed");
        text_c(y + h - 60, C_TEXT, 1.f, "A try again    B close");
        return;
    }
    text_c(y + 146, C_TEXT, 1.f, "Download it and restart?");
    text_c(y + 186, C_DIM, 0.9f, "your recordings and settings stay as they are");
    text_c(y + h - 60, C_TEXT, 1.f, "A update and restart    B not now");
}

/* the list pages: every MIDI target and what it's mapped to; saving, the sessions and the recordings */
static void draw_list(int lx, int lw)
{
    int n = row_count(G.page), rh = LIST_RH, vis = LIST_ROWS;
    /* titled like the other pages' columns, in cells */
    int hy = PAGE_Y + 2;
    if (G.page == PG_MIDI) { stamp(lx + 2, hy, 0.95f, 2, "CONTROL"); stamp(lx + 586, hy, 0.95f, 2, "MIDI"); }
    else {
        char t[600], tf[90]; snprintf(t, sizeof t, "SAVE  /  RECORDINGS  in %s", G.rec_dir); fit(tf, sizeof tf, t, 66);
        stamp(lx + 2, hy, 0.95f, 1, tf); stamp(lx + lw - 2 - stamp_w("SIZE", 0.95f, 2), hy, 0.95f, 2, "SIZE");
    }
    if (G.sel_row[G.page] >= G.scroll[G.page] + vis) G.scroll[G.page] = G.sel_row[G.page] - vis + 1;
    int sc0 = G.scroll[G.page];
    if (G.page == PG_FILES && !G.nfiles && sc0 + vis > FILE_ACT)
        textf(lx + 16, LIST_Y + (FILE_ACT - sc0) * rh + 6, INK, 1.f, "No recordings yet in %s", G.rec_dir);
    for (int k = 0; k < vis && sc0 + k < n; k++) {
        int i = sc0 + k, y = LIST_Y + k * rh, ty = y + 6, on = i == G.sel_row[G.page];
        well(lx, y, lw - 6, rh - 6, on ? C_PANEL2 : C_PANEL); if (on) fill(lx, y, 4, rh - 6, C_ACCENT, 255);
        char v[300], nm[120];
        if (G.page == PG_MIDI) {
            text(lx + 16, ty, on ? C_TEXT : C_DIM, 1.f, G.tg[i].name);
            if (G.learn == i) snprintf(v, sizeof v, "%s", (SDL_GetTicks() / 400) & 1 ? "move a control..." : "");
            else bind_str(&G.bind[i], v, sizeof v);
            text(lx + 584, ty, G.learn == i ? C_ACCENT : G.bind[i].type ? (on ? C_ACCENT : C_TEXT) : C_DIM, 1.f, v);
            continue;
        }
        Uint32 c = C_TEXT;
        if (i < FILE_FIX) {
            /* saving, from here as with SELECT + START / SELECT + A */
            if (i == 0) snprintf(nm, sizeof nm, "Save the mix + every track");
            else if (i == 1) snprintf(nm, sizeof nm, "Save track %d (its window)", G.sel + 1);
            else snprintf(nm, sizeof nm, "Save the session (loops, mix, scenes)");
            snprintf(v, sizeof v, "%s", i == 0 ? "A  (or SELECT+START)" : i == 1 ? "A  (or SELECT+A)" : "A");
        } else if (i < FILE_ACT) {
            const SessInfo *si = &G.sess[i - FILE_FIX];
            char when[32]; struct tm tmv; localtime_r(&si->mtime, &tmv); strftime(when, sizeof when, "%d %b %H:%M", &tmv);
            snprintf(nm, sizeof nm, "Session %s%s", si->name, !strcmp(si->name, SESS_AUTO) ? "  (kept as you play)" : !strcmp(si->name, SESS_LAST) ? "  (the time before)" : "");
            snprintf(v, sizeof v, "%d track%s  %s", si->tracks, si->tracks == 1 ? "" : "s", when);
            c = C_PLAY;
        } else {
            fit(nm, sizeof nm, G.files[i - FILE_ACT], 60);
            snprintf(v, sizeof v, "%.1f MB", G.fsize[i - FILE_ACT] / 1048576.0);
            c = C_DIM;
        }
        text(lx + 16, ty, !on ? c : i < FILE_ACT ? C_ACCENT : C_TEXT, 1.f, nm);
        text_right(lx + lw - 24, ty, C_DIM, 1.f, v);
    }
    if (n > vis) {
        int th = vis * rh * vis / n;
        fill(lx + lw - 4, LIST_Y + sc0 * (vis * rh - th) / (n - vis), 4, th, C_DIM, 200);
    }
}

/* the settings pop-up: the lanes dimmed under it, a plate of its own, its pages' tabs across the top */
static void draw_pop(void)
{
    int lx = POP_X + 8, lw = POP_W - 16;   /* where the page goes */
    fill(0, PLATE_H_B + 2, SW, SH - PLATE_H_B - 2, 0x000000, 150);
    fill(POP_X + 6, POP_Y + 6, POP_W, POP_H, 0x000000, 160);   /* its shadow */
    if (tex_pop) { SDL_Rect r = { POP_X, POP_Y, POP_W, POP_H }; SDL_RenderCopy(G.ren, tex_pop, NULL, &r); }
    else fill(POP_X, POP_Y, POP_W, POP_H, ALU, 255);
    for (int i = 0; i < PG_N; i++) {
        /* stamped, a lamp beside each: lit on the page you're on */
        char nm[24];
        if (i == PG_TRACK || i == PG_SEQ) snprintf(nm, sizeof nm, "%s %d", PAGE_NAME[i], G.sel + 1);
        else snprintf(nm, sizeof nm, "%s", PAGE_NAME[i]);
        float ts = 0.95f;
        int w = lw / PG_N, tx = lx + i * w + (w - stamp_w(nm, ts, 1) - 18) / 2 + 18;
        lamp(tx - 13, TAB_Y + TAB_H / 2, 4, C_ACCENT, i == G.page);
        stamp(tx, TAB_Y + (TAB_H - (int)(FONT_CH * ts)) / 2, ts, 1, nm);
    }
    fill(lx, TAB_Y + TAB_H + 1, lw, 1, INK, 110); fill(lx, TAB_Y + TAB_H + 2, lw, 1, INK_LIGHT, 150);
    if (grid_page(G.page)) draw_grid(lx, lw, PAGE_Y, POP_Y + POP_H - 6);
    else draw_list(lx, lw);
}

static void draw(void)
{
    Engine *e = &G.eng;
    Uint32 now = SDL_GetTicks();
    uint64_t draw_t0 = perf_now_us();
    col(C_BG, 255); SDL_RenderClear(G.ren);
    SDL_SetRenderDrawBlendMode(G.ren, SDL_BLENDMODE_BLEND);
    if (tex_bg) SDL_RenderCopy(G.ren, tex_bg, NULL, NULL);

    /* header: on its own plate, CONDUIT and the selected track stamped, its state a lamp */
    Uint32 sc; const char *st = track_state(G.sel, &sc);
    stamp(22, 11, 1.25f, 3, "CONDUIT");
    lamp(184, 25, 7, sc, sc != C_DIM);
    char sb[24]; snprintf(sb, sizeof sb, "%d %s", G.sel + 1, st);
    stamp(200, 15, 0.85f, 2, sb);
    {
        /* transport: the beat, and where the bar comes from */
        int beats = (int)e->p[P_BEATS]; if (beats < 1) beats = 1;
        int shown = beats > 8 ? 8 : beats;
        double ph = e->tr.phase;
        int lit = e->tr.running ? (int)((ph - floor(ph)) * beats) : -1;
        for (int b = 0; b < shown; b++)
            lamp(316 + b * 17, 25, 5, b == 0 ? C_ACCENT : C_PLAY, b == lit);
        char tb[64];
        int nfol, lstate; cm_link_status(&nfol, &lstate);
        if (e->tr.following) {
            if (e->tr.bpm > 0) snprintf(tb, sizeof tb, "%s %.1f BPM%s", e->tr.wifi ? "WI-FI" : e->tr.linked ? "LINK" : "MIDI", e->tr.bpm, e->tr.running ? "" : " (stopped)");
            else snprintf(tb, sizeof tb, "MIDI: no clock");
        } else if (e->tr.cyc > 0) snprintf(tb, sizeof tb, "bar %.2f s (first loop)%s", e->tr.cyc / CD_SR,
                                           nfol || wifi_leads() ? "  LEADING" : "");
        else snprintf(tb, sizeof tb, "first loop sets the bar");
        if (!e->tr.following && eng_tempo_bar(e->p) > 0) snprintf(tb, sizeof tb, "%.1f BPM%s", e->p[P_TEMPO], nfol || wifi_leads() ? "  LEADING" : "");
        if (e->scene_req >= 0 || e->scene_cur >= 0) {
            size_t tl = strlen(tb);
            snprintf(tb + tl, sizeof tb - tl, "  SCENE %d%s", (e->scene_req >= 0 ? e->scene_req : e->scene_cur) + 1, e->scene_req >= 0 ? "..." : "");
        }
        tape_l(316 + shown * 17 + 4, 15, e->tr.running ? C_TEXT : C_DIM, 0.75f, tb, 716 - (316 + shown * 17 + 4));
    }
    int grid = G.pop && grid_page(G.page);
    {
        /* the meters, thin */
        static const char *const ml[2] = { "IN", "OUT" };
        float pk[2] = { e->in_peak, e->out_peak };
        well(724, 10, 230, 31, C_BG);   /* a window for them */
        for (int m = 0; m < 2; m++) {
            float db = pk[m] > 1e-6f ? 20.f * log10f(pk[m]) : -90.f;
            float t = (db + 60.f) / 60.f; t = t < 0 ? 0 : t > 1 ? 1 : t;
            int my = 14 + m * 15, mx = 756;
            text(mx - 30, my - 3, C_DIM, 0.55f, ml[m]);
            /* a ladder of LEDs: green, amber near the top, red at it */
            for (int i = 0; i < 24; i++) {
                float sv = (i + 0.5f) / 24, sdb = sv * 60.f - 60.f;
                Uint32 c = sdb > -1.5f ? C_REC : sdb > -9.f ? C_ACCENT : C_PLAY;
                int sx = mx + i * 8;
                if (sv <= t) { fill(sx, my, 6, 8, c, 255); disc(sx + 3, my + 4, 7, tex_glow, c, 60); }
                else fill(sx, my, 6, 8, mixc(c, BOARD, 0.8f), 255);
            }
        }
    }
    if (G.xy_on) {
        /* the X/Y pad: tracks 1 2 / 3 4 in the corners, the point, and where the left stick left it */
        int px = 962, py = 9, pw = 44, ph = 33;
        well(px, py, pw, ph, C_PANEL2);
        static const char *const cn[CD_TRACKS] = { "1", "2", "3", "4" };
        for (int k = 0; k < CD_TRACKS; k++)
            text(px + (k & 1 ? pw - 9 : 2), py + (k & 2 ? ph - 15 : 0), k == G.sel ? C_ACCENT : C_DIM, 0.55f, cn[k]);
        int bx = px + (int)((G.xy_x + 1) * 0.5f * (pw - 6)), by = py + (int)((G.xy_y + 1) * 0.5f * (ph - 6));
        int dx = px + (int)((G.xy_px + 1) * 0.5f * (pw - 6)), dy = py + (int)((G.xy_py + 1) * 0.5f * (ph - 6));
        fill(bx + 1, by + 1, 4, 4, C_DIM, 255);
        fill(dx, dy, 6, 6, C_ACCENT, 255);
    }

    /* the four lanes fill the screen (looping, or their scatter steps on the SEQ screen, with the
     * mix's under them); the settings come up in a pop-up over them */
    for (int k = 0; k < CD_TRACKS; k++) draw_lane(k);
    if (G.screen) draw_master_seq(LANE_Y + CD_TRACKS * LANE_STEP);

    if (G.pop) draw_pop();

    /* footer */
    const char *hint =
        G.pop && G.page == PG_FILES ? "A save / load into the track   Y delete   L1/R1 pop-up   B close"
        : G.pop && G.page == PG_MIDI ? "A learn (move a knob / hit a pad)   Y unmap   B cancel / close   L1/R1 pop-up"
        : G.held[A_SEL] ? "SEL+ START save  A trk  B undo  X erase  Y resamp  L2 mute  R2 all  UP fx  DN rev  RT xy  L1 scatter  R1 next"
        : G.held[A_START] ? "START+ A capture  B redo  X double  Y copy  L/R swap  L1/R1 scene  R2 keep scene  L2 tap  UP/DN track"
        : G.screen ? "A rec  B play  X dub  Y rev  UP/DN track  L1/R1 loops  tap SELECT: scatter settings"
                   : "A rec  B play (hold: erase)  X dub  Y rev  UP/DN track  L1/R1 SEQ  tap SELECT: settings";
    if (grid && !G.held[A_SEL] && !G.held[A_START]) {
        /* the selected control in full, and how to work the page */
        int id = PAGE_ROWS[G.page][G.sel_row[G.page]];
        char v[300];
        if (id >= 0) value_str(id, v, sizeof v); else row_info(id, v, sizeof v, 80);
        int nw = text(16, 734, C_TEXT, 1.f, row_label(id));
        char vf[100]; fit(vf, sizeof vf, v, (1000 - 16 - nw - 16) / FONT_CW);
        nw += 32 + text(16 + nw + 16, 734, C_ACCENT, 1.f, vf);
        /* how to work the page, where the value leaves room for it */
        const char *how = row_scene(id) >= 0 ? "A bring in  X keep the mix here  Y empty  B close" : "UP/DN move  L/R set  L1/R1 pop-up  B close";
        for (int k = 0; k < 2; k++, how = "B close")
            if (nw + 24 + (int)(strlen(how) * FONT_CW * 0.8f) < 1008) { text_right(1008, 737, C_DIM, 0.8f, how); break; }
    } else {
        int small = (G.held[A_SEL] || G.held[A_START]) && (G.page < PG_MIDI || !G.pop);
        text(16, 736 + (small ? 3 : 0), C_DIM, small ? 0.75f : !G.pop ? 0.8f : 0.9f, hint);
    }

    if (uar_page_is_open(&route_page)) {
        static const UapDraw rd = { pop_fill, pop_text, FONT_CW, FONT_CH + 6, 0, C_PANEL, C_PANEL2, C_ACCENT, C_TEXT, C_DIM,
                                    C_PANEL2, C_PLAY, C_REC, NULL };
        fill(0, 0, SW, SH, 0x000000, 150);
        uar_page_draw(&route_page, &rd, 40, 40, SW - 80, SH - 80);
    }
    if (uap_is_open()) {
        static const UapDraw pd = { pop_fill, pop_text, FONT_CW, FONT_CH + 6, 0, C_PANEL, C_PANEL2, C_ACCENT, C_TEXT, C_DIM,
                                    C_PANEL2, C_PLAY, C_REC, NULL };
        fill(0, 0, SW, SH, 0x000000, 150);
        uap_draw(&pd, 112, 40, SW - 224, SH - 80);
    }
    if (np_is_open()) {
        static const UapDraw nd = { pop_fill, pop_text, FONT_CW, FONT_CH + 6, 0, C_PANEL, C_PANEL2, C_ACCENT, C_TEXT, C_DIM,
                                    C_PANEL2, C_PLAY, C_REC, NULL };
        fill(0, 0, SW, SH, 0x000000, 150);
        np_draw(&nd, 40, 40, SW - 80, SH - 80);
    }
    draw_update();

    /* toast */
    if (now < G.toast_until) {
        int w = (int)strlen(G.toast) * FONT_CW + 40; if (w > 980) w = 980;
        int x = (SW - w) / 2;
        int y = G.pop ? POP_Y + POP_H - 50 : 150;   /* (off the controls) */
        fill(x, y, w, 44, C_BG, 235);
        fill(x, y, 4, 44, G.toast_bad ? C_REC : C_ACCENT, 255);
        char t[90]; fit(t, sizeof t, G.toast, 78);
        text(x + 20, y + 10, C_TEXT, 1.f, t);
    }
    SDL_RenderPresent(G.ren);
    perf_frame(perf_now_us() - draw_t0, SDL_GetTicks());
}

/* -------------------------------------------------------- self test */

static int screenshot(const char *path)
{
    Uint32 *px = malloc(SW * SH * 4);
    if (SDL_RenderReadPixels(G.ren, NULL, SDL_PIXELFORMAT_ARGB8888, px, SW * 4)) { free(px); return -1; }
    FILE *f = fopen(path, "wb");
    if (!f) { free(px); return -1; }
    fprintf(f, "P6\n%d %d\n255\n", SW, SH);
    for (int i = 0; i < SW * SH; i++) { unsigned char c[3] = { px[i] >> 16, px[i] >> 8, px[i] }; fwrite(c, 1, 3, f); }
    fclose(f); free(px);
    return 0;
}

static void tick_ui(void)
{
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) { handle_event(&ev); G.ev_ms = 0; }   /* presses made in code (the self-test) are "now" */
    repeat_tick();
    if (uap_menu_tick(SDL_GetTicks()) == UAP_MENU_OPEN && !G.bio) { uap_open(0); toast(1, "The audio pop-up needs brickio"); }
    midi_tick();
    sticks_tick();
    capture_tick();
    eng_ui_tick(&G.eng);
    auto_tick();
    if (G.bio) bio_tick();
    log_watch();
    perf_tick();
    if (perf_quit_requested() && G.running) { G.running = 0; G.quit_why = "asked to close by a signal"; }
}

/* Scripted run used by `make test-e2e` with SDL's disk audio driver:
 * two tracks in sync -> FX -> overdub -> undo -> save mix + tracks ->
 * resample -> reload -> erase -> MIDI clock and mapping (when fed) */
static int selftest(const char *shot_dir)
{
#define WAITMS(ms) do { Uint32 _t = SDL_GetTicks() + (ms); while (SDL_GetTicks() < _t) { tick_ui(); if (G.ren) draw(); SDL_Delay(10); } } while (0)
#define CHECK(c, msg) do { if (!(c)) { fprintf(stderr, "SELFTEST FAIL: %s\n", msg); return 1; } else fprintf(stderr, "ok   %s\n", msg); } while (0)
#define SHOT(name) do { if (shot_dir) { snprintf(p, sizeof p, "%s/%s.ppm", shot_dir, name); screenshot(p); } } while (0)
    char p[700];
    Engine *e = &G.eng;
    Track *t1 = trk(0), *t2 = trk(1);
    if (G.bio) { WAITMS(500); UaStatus a; ua_status(&a); CHECK(a.have_input, "capture device opened (brickio)"); }
    else CHECK(G.in_dev != 0, "capture device opened");

    /* track 1: the first loop sets the bar */
    G.sel = 0;
    do_action(ACT_REC, 0); WAITMS(150);
    CHECK(t1->rec_state == ST_REC, "track 1 recording");
    WAITMS(1000);
    SHOT("shot_rec");
    do_action(ACT_REC, 0); WAITMS(150);
    CHECK(t1->rec_state == ST_IDLE && t1->len > CD_SR / 2 && t1->playing, "track 1 take captured and looping");
    CHECK(e->tr.cyc > 0 && fabs(e->tr.cyc - (t1->len - CD_XFADE)) < 2 && e->tr.running, "first loop set the bar");
    float mx = 0; for (int i = 0; i < t1->len * 2; i++) if (fabsf(t1->buf[i]) > mx) mx = fabsf(t1->buf[i]);
    fprintf(stderr, "     bar %.3fs, peak %.3f\n", e->tr.cyc / CD_SR, mx);
    CHECK(mx > 0.05f, "take contains input signal");

    /* track 2: waits for the bar, stops on the bar (about 1.5 bars played -> 2 bars) */
    {
        G.held[A_R2] = 1; G.held_since[A_R2] = SDL_GetTicks(); G.trig_used[A_R2] = 0; set_held(A_R2, 0);
        CHECK(G.sel == 0, "an R2 tap leaves the track (the arrows pick it)");
        set_held(A_DOWN, 1); set_held(A_DOWN, 0);
        CHECK(G.sel == 1, "DOWN selects track 2");
    }
    do_action(ACT_REC, 1); WAITMS(60);
    CHECK(t2->rec_state == ST_ARMED || t2->rec_state == ST_REC, "track 2 armed for the next bar");
    { Uint32 t0 = SDL_GetTicks(); while (t2->rec_state != ST_REC && SDL_GetTicks() - t0 < 3000) WAITMS(5); }
    CHECK(t2->rec_state == ST_REC && fabs(t2->phase0 - floor(t2->phase0)) < 1e-9, "track 2 started on a bar line");
    WAITMS((Uint32)(1.5 * e->tr.cyc * 1000 / CD_SR));
    do_action(ACT_REC, 1);
    { Uint32 t0 = SDL_GetTicks(); while (t2->rec_state == ST_REC && SDL_GetTicks() - t0 < 4000) WAITMS(10); }
    int ls, le; eng_loop_range(e, 1, &ls, &le);
    fprintf(stderr, "     track 2: %d frames = %.3f bars\n", le - ls, (le - ls) / e->tr.cyc);
    CHECK(t2->rec_state == ST_IDLE && eng_track_synced(e, 1) && t2->cycles == 2 && fabs((le - ls) - 2 * e->tr.cyc) < 2,
          "track 2 is exactly 2 bars and in sync");
    WAITMS(200);
    CHECK(t2->playing, "track 2 loops");

    t2->p[P_PAN] = -0.6f;
    e->p[P_FILT_MODE] = 1; e->p[P_CUTOFF] = 0.6f; e->p[P_RESO] = 0.5f;
    e->p[P_DLY_SYNC] = 3; e->p[P_DLY_MIX] = 0.5f; e->p[P_BITS] = 8; e->p[P_DRIVE] = 0.3f;
    /* the lanes alone; L1 / R1 switch the screen, a SELECT tap brings up the
     * settings in a pop-up (L1 / R1 there: the next), B puts it away */
    {
        WAITMS(100); SHOT("shot_main");
        G.sel = 1;
        set_held(A_UP, 1); set_held(A_UP, 0);
        CHECK(G.sel == 0 && !G.pop, "the lanes alone: UP picks the track above");
        set_held(A_L1, 1); set_held(A_L1, 0);
        CHECK(G.screen == 1 && !G.pop, "L1: the SEQ screen");
        WAITMS(100); SHOT("shot_seq_screen");
        set_held(A_SEL, 1); set_held(A_SEL, 0);
        CHECK(G.pop && G.page == PG_SEQ, "a SELECT tap on the SEQ screen: the scatter settings' pop-up");
        set_held(A_R1, 1); set_held(A_R1, 0);
        CHECK(G.pop && G.page == PG_FX && G.screen == 1, "R1 in the pop-up: the next one");
        set_held(A_B, 1); set_held(A_B, 0);
        CHECK(!G.pop && t1->playing, "B closes the pop-up (the track plays on)");
        set_held(A_R1, 1); set_held(A_R1, 0);
        set_held(A_SEL, 1); set_held(A_SEL, 0);
        CHECK(G.screen == 0 && G.pop && G.page == PG_FX, "the loop screen again; a SELECT tap: the pop-up last used");
    }
    G.page = PG_FX; G.pop = 1;
    WAITMS(500);
    CHECK(e->out_peak > 0.01f, "processed mix is audible");
    SHOT("shot_fx");
    G.page = PG_TRACK; G.sel = 1; G.sel_row[PG_TRACK] = 5; WAITMS(100);
    SHOT("shot_track");
    G.page = PG_SYNC; G.sel_row[PG_SYNC] = 0; WAITMS(100);
    SHOT("shot_sync");
    G.page = PG_IO; G.sel_row[PG_IO] = 0; WAITMS(100);
    SHOT("shot_io");
    for (int pg = PG_TRACK; pg <= PG_IO; pg++) {   /* the second screens: reached by going on down */
            static const char *const sn[] = { "shot_track2", "shot_seq2", "shot_fx2", NULL, "shot_sync2", "shot_io2" };
            if (!sn[pg]) continue;
            G.page = pg; G.sel_row[pg] = page_count(pg) - 1; WAITMS(60); SHOT(sn[pg]);
            move_sel(1); CHECK(G.sel_row[pg] == 0, "DOWN past the last control: the page's first again");
            if (pg == PG_SEQ) { WAITMS(60); SHOT("shot_seq1"); }
        }
    G.sel = 0; G.page = PG_FX;

    /* X/Y mix: SELECT + right, the point in track 1's corner, then off again */
    set_held(A_SEL, 1); set_held(A_RIGHT, 1); set_held(A_RIGHT, 0); set_held(A_SEL, 0);
    CHECK(G.xy_on, "SELECT + right turns the X/Y mix on");
    G.xy_x = -1; G.xy_y = -0.4f; WAITMS(200);
    fprintf(stderr, "     X/Y gains %.2f %.2f %.2f %.2f\n", t1->xy, t2->xy, trk(2)->xy, trk(3)->xy);
    CHECK(t1->xy > 0.99f && t2->xy < 0.01f && trk(2)->xy > 0.6f && trk(2)->xy < 0.7f, "X/Y mix: track 1 up, track 2 out, track 3 between");
    SHOT("shot_xy");
    set_held(A_SEL, 1); set_held(A_LEFT, 1); set_held(A_LEFT, 0); set_held(A_RIGHT, 1); set_held(A_RIGHT, 0); set_held(A_SEL, 0);
    WAITMS(50);
    CHECK(!G.xy_on && G.xy_x == 0 && t1->xy == 1.f && t2->xy == 1.f, "X/Y mix centred and off: every track at its volume");

    /* scatter on track 2: SELECT + L1 switches it on, SELECT + R1 the next pattern */
    G.sel = 1;
    set_held(A_SEL, 1); set_held(A_L1, 1); set_held(A_L1, 0); set_held(A_R1, 1); set_held(A_R1, 0); set_held(A_SEL, 0);
    CHECK(t2->p[P_SC_MODE] == SC_SCATTER && t2->p[P_SC_VAR] == 1 && G.running, "SELECT + L1 / R1: scatter on, the next variation");
    t2->p[P_SC_AMOUNT] = 1.f; t2->p[P_SC_DIV] = SC_SZ_8T;
    G.page = PG_SEQ; G.sel_row[PG_SEQ] = 1; G.screen = 1; G.pop = 0;
    WAITMS(600);
    CHECK(t2->sc_pos_i >= 0 && e->out_peak > 0.01f, "scatter plays track 2's slices");
    SHOT("shot_scatter");
    G.pop = 1;
    set_held(A_SEL, 1); set_held(A_L1, 1); set_held(A_L1, 0); set_held(A_SEL, 0);
    WAITMS(100);
    CHECK(t2->p[P_SC_MODE] == SC_OFF && t2->sc_pos_i == -1, "SELECT + L1 again: scatter off");
    /* the master scatter: SELECT + L1 on its rows */
    int mrow = 0; while (PAGE_ROWS[PG_SEQ][mrow] != P_MSC_MODE && PAGE_ROWS[PG_SEQ][mrow] != ROW_END) mrow++;
    G.page = PG_SEQ; G.sel_row[PG_SEQ] = mrow; G.scroll[PG_SEQ] = mrow - 1;
    CHECK(PAGE_ROWS[PG_SEQ][mrow] == P_MSC_MODE, "the master scatter's rows on the SEQ tab");
    set_held(A_SEL, 1); set_held(A_L1, 1); set_held(A_L1, 0); set_held(A_SEL, 0);
    CHECK(e->p[P_MSC_MODE] == SC_SCATTER && t2->p[P_SC_MODE] == SC_OFF, "SELECT + L1 on the master rows: the master scatter on");
    e->p[P_MSC_TRIG] = SC_TRIG_EUCLID; e->p[P_MSC_HITS] = 6; e->p[P_MSC_DIV] = SC_SZ_8;
    t2->p[P_SC_MODE] = SC_SHUFFLE;
    WAITMS(800);
    CHECK(e->msc.pos_ago >= 0 && e->out_peak > 0.01f, "the master scatter plays the mix in slices");
    SHOT("shot_master_scatter");
    set_held(A_SEL, 1); set_held(A_L1, 1); set_held(A_L1, 0); set_held(A_SEL, 0);
    t2->p[P_SC_MODE] = SC_OFF;
    WAITMS(100);
    CHECK(e->p[P_MSC_MODE] == SC_OFF && e->msc.pos_ago == -1, "SELECT + L1 again: the master scatter off");
    G.page = PG_FX; G.screen = 0;

    float before = t1->buf[2 * (t1->len / 3)];
    G.sel = 0;
    do_action(ACT_DUB, 0); WAITMS(700); do_action(ACT_DUB, 0); WAITMS(100);
    CHECK(eng_undo_count(e, 0) == 1, "overdub on track 1 recorded");
    SHOT("shot_dub");
    do_undo(0);
    CHECK(t1->buf[2 * (t1->len / 3)] == before, "undo restored track 1");

    /* save: the mix and both tracks, 2 bars each */
    int n0 = G.nfiles;
    save_all(); scan_files();
    CHECK(G.nfiles == n0 + 3, "saved the mix + 2 tracks");
    int found = 0;
    for (int i = 0; i < G.nfiles; i++)
        if (strstr(G.files[i], "_mix.wav")) {
            snprintf(p, sizeof p, "%s/%s", G.rec_dir, G.files[i]);
            int n; float *b = wav_read(p, CD_SR, 1 << 30, &n);
            fprintf(stderr, "     mix: %d frames = %.3f bars\n", n, n / e->tr.cyc);
            found = b && abs(n - (int)lround(2 * e->tr.cyc)) <= 1;
            free(b);
            break;
        }
    CHECK(found, "the mix is 2 bars long (what both tracks repeat in)");

    /* resample the mix into track 3 */
    G.sel = 2;
    resample(2);
    WAITMS(200);
    CHECK(trk(2)->len > 0 && trk(2)->playing && t1->p[P_MUTE] > 0.5f && t2->p[P_MUTE] > 0.5f && eng_track_synced(e, 2),
          "mix resampled into track 3, tracks 1-2 muted");
    t1->p[P_MUTE] = 0; t2->p[P_MUTE] = 0;

    /* load the newest file into track 4 */
    G.sel = 3; G.page = PG_FILES; scan_files();
    load_file(0); WAITMS(300);
    eng_loop_range(e, 3, &ls, &le);
    CHECK(trk(3)->len > 0 && trk(3)->playing && eng_track_synced(e, 3) && fabs((le - ls) - 2 * e->tr.cyc) < 2,
          "a saved 2-bar track loads into track 4 at exactly 2 bars, in sync");
    SHOT("shot_files");

    int kept = trk(3)->len;
    do_action(ACT_ERASE, 3); WAITMS(200);
    CHECK(trk(3)->len == 0 && !trk(3)->playing && trk(3)->rec_state == ST_IDLE, "erase empties track 4 without recording");
    do_undo(3);
    CHECK(trk(3)->len == kept, "undo brings it back");

    /* START held: redo, twice as long, copy, swap, capture, scenes; the sessions; a set tempo */
#define COMBO(b) do { set_held(A_START, 1); set_held(b, 1); set_held(b, 0); set_held(A_START, 0); WAITMS(60); } while (0)
    {
        G.sel = 3; G.pop = 0;
        /* swapped while a capture waits: it still goes into the track it was for */
        G.cap_on = 1; G.cap.trk = 0; G.cap.end = UINT64_MAX; G.cap_to = 0; do_swap(0, 1);
        CHECK(G.cap_to == 1 && G.cap.trk == 0, "swapped with a capture waiting: it goes with the track, from the input it was played on");
        do_swap(1, -1); CHECK(G.cap_to == 0, "... and back"); G.cap_on = 0; G.sel = 3;
        /* a set tempo from a MIDI pad: the loops' own; not while a first loop sets the bar */
        {
            int ti = -1; float bpm0 = e->p[P_TEMPO];
            for (int i = 0; i < G.ntg; i++) if (G.tg[i].kind == MT_PARAM && G.tg[i].id == P_TEMPO_ON) ti = i;
            MidiMsg pad, up; memset(&pad, 0, sizeof pad); pad.type = MM_NOTE; pad.val = 100; up = pad; up.type = MM_NOTE_OFF;
#define PAD() do { midi_apply(ti, &pad); midi_apply(ti, &up); } while (0)
            CHECK(ti >= 0, "the set tempo has a MIDI target");
            if (ti >= 0) {
                aud_lock();
                int rs = trk(3)->rec_state, rf = trk(3)->rec_first;
                trk(3)->rec_state = ST_REC; trk(3)->rec_first = 1;
                PAD(); int refused = e->p[P_TEMPO_ON] < 0.5f;
                trk(3)->rec_state = rs; trk(3)->rec_first = rf;
                e->p[P_TEMPO] = 120; PAD();
                float want = 60.f * CD_SR * (int)e->p[P_BEATS] / (float)e->tr.cyc, got = e->p[P_TEMPO]; int on = e->p[P_TEMPO_ON] > 0.5f;
                PAD(); int off = e->p[P_TEMPO_ON] < 0.5f;
                e->p[P_TEMPO] = bpm0;
                aud_unlock();
                CHECK(refused, "a set tempo is refused while a first loop records");
                CHECK(on && fabsf(got - want) < 0.1f && off, "a set tempo from a MIDI pad starts at the loops' own, and goes off again");
#undef PAD
            }
        }
        COMBO(A_X); do_undo(3);   /* (a doubling to redo, not the erase) */
        set_held(A_START, 1); set_held(A_B, 1); G.held_since[A_B] -= 1500; WAITMS(60); set_held(A_START, 0); WAITMS(60);
        CHECK(trk(3)->len > kept, "START + B held on, START let go first: it doesn't erase"); set_held(A_B, 0);
        G.pop = 1; set_held(A_B, 1); G.held_since[A_B] -= 1500; WAITMS(60);
        CHECK(!G.pop && trk(3)->len > kept, "B that closed the pop-up, held on: it doesn't erase"); set_held(A_B, 0);
        do_action(ACT_ERASE, 3); WAITMS(200); do_undo(3); COMBO(A_B); WAITMS(200);
        CHECK(trk(3)->len == 0, "START + B: redo erases it again");
        G.sel = 0;
        int ls0, le0; eng_loop_range(e, 0, &ls0, &le0); eng_loop_range(e, 0, &ls, &le);
        double c0 = t1->cycles;
        COMBO(A_X); eng_loop_range(e, 0, &ls, &le);
        CHECK(abs((le - ls) - 2 * (le0 - ls0)) < 2 && t1->cycles == 2 * c0 && t1->playing, "START + X: track 1 twice as long, playing on");
        do_undo(0); eng_loop_range(e, 0, &ls, &le);
        CHECK(le - ls == le0 - ls0, "... undone");
        COMBO(A_Y); set_held(A_START, 1); for (int i = 0; i < 3; i++) { set_held(A_DOWN, 1); set_held(A_DOWN, 0); } set_held(A_START, 0);
        CHECK(G.sel == 3 && G.copy_k == 1, "START + Y: track 1 picked up");
        COMBO(A_Y);
        CHECK(trk(3)->len == t1->len && !memcmp(trk(3)->buf, t1->buf, sizeof(float) * 2 * (size_t)t1->len) && trk(3)->playing, "... and a copy put on track 4");
        float *b3 = trk(2)->buf, *b4 = trk(3)->buf;
        COMBO(A_LEFT);
        CHECK(G.sel == 2 && trk(2)->buf == b4 && trk(3)->buf == b3, "START + left: tracks 4 and 3 change places");
        COMBO(A_RIGHT); CHECK(G.sel == 3 && trk(3)->buf == b4, "START + right: and back");
        /* a track picked up, then moved: still the one that is copied */
        G.sel = 0; COMBO(A_Y); COMBO(A_RIGHT); CHECK(G.sel == 1 && G.copy_k == 2, "a picked-up track swapped: the copy goes with it");
        COMBO(A_Y); COMBO(A_LEFT); CHECK(G.sel == 0 && !G.copy_k, "... put away again, and back in place");
        do_action(ACT_ERASE, 3); WAITMS(200);
        G.sel = 1; COMBO(A_A);
        { Uint32 t0 = SDL_GetTicks(); while (G.cap_on && SDL_GetTicks() - t0 < 4000) WAITMS(20); }
        CHECK(G.sel == 3 && trk(3)->len > 0 && trk(3)->playing && trk(3)->synced, "START + A: what came in last, in the empty track, in sync");
        float pk = 0; for (int i = 0; i < trk(3)->len * 2; i++) pk = fmaxf(pk, fabsf(trk(3)->buf[i]));
        CHECK(pk > 0.05f, "... with the input in it");

        t2->p[P_VOLUME] = 1.f; COMBO(A_R2); t2->p[P_VOLUME] = 0.3f; COMBO(A_R2);
        CHECK(e->scene[0].used && e->scene[1].used && !e->scene[2].used, "START + R2: the mix kept as scenes 1 and 2");
        COMBO(A_L1);
        CHECK(e->scene_req == 0 || t2->p[P_VOLUME] == 1.f, "START + L1: scene 1 is to come");
        { Uint32 t0 = SDL_GetTicks(); while (e->scene_req >= 0 && SDL_GetTicks() - t0 < 4000) WAITMS(10); }
        CHECK(t2->p[P_VOLUME] == 1.f && e->scene_cur == 0, "... and in on the bar");
        e->p[P_SCENE_GLIDE] = 1; COMBO(A_R1);
        { Uint32 t0 = SDL_GetTicks(); while ((e->scene_req >= 0 || (e->glide.on && e->glide.at < 0.2f)) && SDL_GetTicks() - t0 < 4000) WAITMS(5); }
        CHECK(e->scene_cur == 1 && t2->p[P_VOLUME] < 0.95f && t2->p[P_VOLUME] > 0.31f, "Scenes glide: scene 2 is on its way in");
        { Uint32 t0 = SDL_GetTicks(); while (e->glide.on && SDL_GetTicks() - t0 < 4000) WAITMS(5); }
        CHECK(t2->p[P_VOLUME] == 0.3f, "... and there"); e->p[P_SCENE_GLIDE] = 0; t2->p[P_VOLUME] = 1.f;
        /* Buttons wait: a stop and a mute on the bar, a second press calls it off */
        e->p[P_WAIT] = 2; G.sel = 1; t2->p[P_MUTE] = 0; { int was = t2->playing; double ph = e->tr.phase;
        while (e->tr.phase - floor(e->tr.phase) > 0.5 && e->tr.phase < ph + 2) WAITMS(5);   /* (time to press before the next one) */
        set_held(A_SEL, 1); set_held(A_L2, 1); set_held(A_L2, 0); set_held(A_SEL, 0); set_held(A_B, 1); set_held(A_B, 0);
        CHECK(t2->later.on == (1u << LT_PLAY | 1u << LT_MUTE) && t2->p[P_MUTE] == 0 && t2->playing == was, "Buttons wait: B and SELECT + L2 wait for the bar");
        WAITMS(20); SHOT("shot_wait"); set_held(A_B, 1); set_held(A_B, 0); CHECK(!(t2->later.on >> LT_PLAY & 1), "... B again calls it off");
        { Uint32 t0 = SDL_GetTicks(); while (t2->later.on && SDL_GetTicks() - t0 < 5000) WAITMS(5); }
        CHECK(t2->p[P_MUTE] == 1 && t2->playing == was, "... and only the mute comes in"); }
        e->p[P_WAIT] = 0; t2->p[P_MUTE] = 0;
        /* a move, set from the pop-up as it would be */
        G.sel = 1; G.pop = 1; G.page = PG_TRACK; G.sel_row[PG_TRACK] = 0;
        while (PAGE_ROWS[PG_TRACK][G.sel_row[PG_TRACK]] != P_MV1_TO) move_sel(1);
        press(A_RIGHT); CHECK(t2->p[P_MV1_TO] == MV_VOLUME, "TRACK: move 1 on the volume"); t2->p[P_MV1_RATE] = MV_RATES - 3; t2->p[P_MV1_DEPTH] = 1;
        { float lo = 9, hi = -9; for (int i = 0; i < 60; i++) { WAITMS(20); lo = fminf(lo, t2->gl); hi = fmaxf(hi, t2->gl); }
          CHECK(hi - lo > 0.5f && t2->p[P_VOLUME] == 1.f, "... goes up and down, the setting left as it is"); }
        t2->p[P_MV2_TO] = MV_WINDOW; t2->p[P_MV2_SHAPE] = MV_DRIFT; SHOT("shot_moves"); t2->p[P_MV1_TO] = t2->p[P_MV2_TO] = 0;
        e->p[P_GLUE] = 0.5f; trk(1)->p[P_EQ_LOW] = 6; trk(1)->p[P_TFILT] = -0.4f; trk(1)->p[P_STRETCH] = 1; trk(1)->p[P_PITCH] = 5;
        G.sel = 1; G.pop = 1; G.page = PG_MIX; G.sel_row[PG_MIX] = 1; WAITMS(300); SHOT("shot_mix");
        CHECK(e->out_peak > 0.01f, "glue, EQ, filter and time-stretch on: audible");
        G.page = PG_TRACK; G.sel_row[PG_TRACK] = 0; WAITMS(100); SHOT("shot_track_eq");

        /* a session: saved under a name, the looper changed, opened again */
        G.page = PG_FILES; G.sel_row[PG_FILES] = 2; G.scroll[PG_FILES] = 0; press(A_A);
        CHECK(np_is_open() && G.np_sess, "SAVE / FILES: the session asks for a name");
        name_button(A_START); if (np_is_open()) { name_button(A_DOWN); name_button(A_A); }
        CHECK(!np_is_open() && *G.sess_name && G.nsess >= 1, "the session saved, and listed");
        int l0 = t1->len; float *cmp = malloc(sizeof(float) * 2 * (size_t)l0); memcpy(cmp, t1->buf, sizeof(float) * 2 * (size_t)l0);
        double bar0 = e->tr.cyc;
        eng_erase(e, 0); eng_erase(e, 1); t2->p[P_VOLUME] = 0.7f; e->p[P_GLUE] = 0; WAITMS(200);
        int si = 0; while (si < G.nsess && strcmp(G.sess[si].name, G.sess_name)) si++;
        G.sel_row[PG_FILES] = FILE_FIX + si; WAITMS(50); SHOT("shot_sessions");
        press(A_A); CHECK(t1->len == 0, "opening it asks first"); press(A_A); WAITMS(100);
        CHECK(t1->len == l0 && !memcmp(cmp, t1->buf, sizeof(float) * 2 * (size_t)l0) && t2->p[P_VOLUME] == 1.f && e->p[P_GLUE] == 0.5f
              && fabs(e->tr.cyc - bar0) < 1e-3 && e->scene[1].used, "the session opened: loops, mix, glue, bar, scenes");
        free(cmp);
        G.pop = 0; play_all(); WAITMS(300); CHECK(t1->playing && t2->playing && e->out_peak > 0.01f, "... and it plays");
        /* the bar from a set tempo: the loop's own to start with */
        G.sel_row[PG_SYNC] = 0; G.page = PG_SYNC; adjust(P_TEMPO_ON, 1); WAITMS(100);
        CHECK(e->p[P_TEMPO_ON] > 0.5f && fabs(e->tr.cyc - bar0) < bar0 * 1e-5, "Set tempo takes over the loop's bar");
        e->p[P_CLICK] = CLICK_ON; G.pop = 1; WAITMS(200); SHOT("shot_tempo"); e->p[P_CLICK] = CLICK_OFF; e->p[P_TEMPO_ON] = 0; G.pop = 1;
        trk(1)->p[P_STRETCH] = 0; trk(1)->p[P_PITCH] = 0; trk(1)->p[P_EQ_LOW] = 0; trk(1)->p[P_TFILT] = 0; e->p[P_GLUE] = 0;
        G.sel = 3;
    }

    /* MIDI: the e2e script feeds 120 BPM clock and CC 7 */
    if (getenv("CONDUIT_MIDI_DEV")) {
        { Uint32 t0 = SDL_GetTicks(); while (e->tr.bpm <= 0 && SDL_GetTicks() - t0 < 6000) WAITMS(20); }
        fprintf(stderr, "     MIDI clock: %.2f BPM\n", e->tr.bpm);
        CHECK(fabs(e->tr.bpm - 120) < 1.0, "MIDI clock tempo measured (120 BPM)");
        e->p[P_CLOCK] = CLOCK_MIDI;
        WAITMS(500);
        /* the bar follows the clock it measures (beats x 60 s / BPM), and that clock is 120 BPM within the
         * tempo check's +-1 BPM: a fixed +-10 ms on the bar was tighter than that, and a script-paced clock on a
         * busy CI runner (120.7 BPM: a 1.988 s bar) failed it while passing the tempo check */
        aud_lock();
        double bar_s = e->tr.cyc / CD_SR, bpm_now = e->tr.bpm, want_s = bpm_now > 0 ? 60.0 * e->p[P_BEATS] / bpm_now : 0;
        int run_now = e->tr.running;
        aud_unlock();
        fprintf(stderr, "     bar %.4f s at %.2f BPM (expected %.4f s)\n", bar_s, bpm_now, want_s);
        CHECK(run_now && fabs(bpm_now - 120) < 1.0 && fabs(bar_s - want_s) < 0.002, "transport follows the clock (1 bar = 4 beats at the clock's tempo, ~2 s)");
        G.page = PG_MIDI;
        int ti = -1;
        for (int i = 0; i < G.ntg; i++) if (!strcmp(G.tg[i].key, "t1_volume")) ti = i;
        G.sel_row[PG_MIDI] = ti; press(A_A);
        { Uint32 t0 = SDL_GetTicks(); while (G.learn >= 0 && SDL_GetTicks() - t0 < 4000) WAITMS(20); }
        CHECK(ti >= 0 && G.bind[ti].type == MM_CC && G.bind[ti].num == 7, "learned CC 7 for track 1 volume");
        float v0 = t1->p[P_VOLUME];
        WAITMS(800);
        fprintf(stderr, "     track 1 volume %.2f -> %.2f\n", v0, t1->p[P_VOLUME]);
        CHECK(t1->p[P_VOLUME] != v0, "CC 7 moves track 1 volume");
        SHOT("shot_midi");
        e->p[P_CLOCK] = CLOCK_INTERNAL;
    }
    /* a mosaic: the master scatter feeding back, frozen, resampled as heard into track 3 */
    for (int k = 0; k < CD_TRACKS; k++) trk(k)->p[P_MUTE] = 0;
    e->p[P_MSC_MODE] = SC_SHUFFLE; e->p[P_MSC_TRIG] = SC_TRIG_RANDOM; e->p[P_MSC_AMOUNT] = 0.5f; e->p[P_MSC_FB] = 0.6f;
    e->p[P_MSC_EVOLVE] = 0.5f; e->p[P_MSC_BARS] = 0;
    WAITMS((Uint32)(3 * e->tr.cyc * 1000 / CD_SR));
    do_action(ACT_MSC_FREEZE, 0);
    WAITMS((Uint32)(1.2 * e->tr.cyc * 1000 / CD_SR));
    CHECK(e->msc.pos_ago >= 0 && e->out_peak > 0.01f, "a frozen mosaic plays");
    G.sel = 2;
    set_held(A_SEL, 1); set_held(A_Y, 1); set_held(A_Y, 0); set_held(A_SEL, 0);
    WAITMS(300);
    CHECK(trk(2)->playing && eng_track_synced(e, 2) && trk(2)->cycles == 1 && e->p[P_MSC_MODE] == SC_OFF && t1->p[P_MUTE] > 0.5f,
          "SELECT + Y: the mosaic resampled into track 3 as heard, a bar in sync, the others muted");
    /* SELECT + A saves the track, then the name pop-up: typed, into a new folder; then once more, cancelled */
    {
        G.sel = 0; G.page = PG_TRACK;
        set_held(A_SEL, 1); set_held(A_A, 1); set_held(A_A, 0); set_held(A_SEL, 0);
        CHECK(np_is_open() && saved.n == 1, "SELECT + A: the track saved, the name pop-up up");
        char was[700]; snprintf(was, sizeof was, "%s_%s.wav", saved.base, saved.sfx[0]);
        WAITMS(150); SHOT("shot_name");
        set_held(A_A, 1); set_held(A_A, 0);                       /* NAME: the keyboard */
        for (int i = 0; i < NP_NAME_MAX; i++) { set_held(A_Y, 1); set_held(A_Y, 0); }   /* emptied */
        set_held(A_A, 1); set_held(A_A, 0); set_held(A_RIGHT, 1); set_held(A_RIGHT, 0); set_held(A_A, 1); set_held(A_A, 0);
        set_held(A_START, 1); set_held(A_START, 0);               /* "AB", done typing */
        CHECK(np_is_open(), "the keyboard's START ends the typing, the pop-up stays");
        set_held(A_DOWN, 1); set_held(A_DOWN, 0); set_held(A_LEFT, 1); set_held(A_LEFT, 0);   /* FOLDER: + NEW */
        set_held(A_START, 1); set_held(A_START, 0);
        struct stat st; int in_new = 0;
        for (int i = 0; i < G.nfiles; i++) if (!strncmp(G.files[i], "SAMPLES", 7) && strstr(G.files[i], "/AB_t1.wav")) in_new = 1;
        CHECK(!np_is_open() && in_new && stat(was, &st) != 0, "saved as SAMPLES<n>/AB_t1.wav, moved from recordings/");
        set_held(A_SEL, 1); set_held(A_A, 1); set_held(A_A, 0); set_held(A_SEL, 0);
        snprintf(was, sizeof was, "%s_%s.wav", saved.base, saved.sfx[0]);
        set_held(A_B, 1); set_held(A_B, 0);
        CHECK(!np_is_open() && stat(was, &st) == 0 && trk(0)->len > 0, "B cancels: the file stays as saved, nothing else changes");
    }
    /* the front panel: START + up / down pick the track, a tap of START stops / plays every track */
    {
        Track *t3 = trk(2);
        G.sel = 1;
        int row0 = G.sel_row[G.page];
        set_held(A_START, 1); set_held(A_UP, 1); set_held(A_UP, 0);
        CHECK(G.sel == 0 && G.sel_row[G.page] == row0, "START + UP selects the track above (the setting stays)");
        set_held(A_DOWN, 1); set_held(A_DOWN, 0); set_held(A_DOWN, 1); set_held(A_DOWN, 0); set_held(A_START, 0); WAITMS(150);
        CHECK(G.sel == 2 && G.sel_row[G.page] == row0 && t1->playing && t2->playing && t3->playing,
              "START + DOWN twice selects track 3; letting START go stops nothing");
        set_held(A_START, 1); set_held(A_START, 0); WAITMS(150);
        CHECK(!t1->playing && !t2->playing && !t3->playing, "a tap of START stops every track");
        set_held(A_START, 1); set_held(A_START, 0); WAITMS(150);
        CHECK(t1->playing && t2->playing && t3->playing, "another tap plays them all again");
    }
    /* the update prompt, as if v9.9.9 were out: it takes the buttons (the tracks stay as they are), B closes it */
    {
        UpdateStatus *u = update_status();
        snprintf(u->latest, sizeof u->latest, "9.9.9");
        u->state = UP_AVAILABLE;
        update_watch(SDL_GetTicks());
        CHECK(G.upd_open, "a newer release brings up the update prompt");
        WAITMS(100);
        SHOT("shot_update");
        int sel = G.sel, playing = trk(G.sel)->playing, page = G.page;
        set_held(A_X, 1); set_held(A_X, 0); set_held(A_R1, 1); set_held(A_R1, 0); set_held(A_L2, 1); set_held(A_L2, 0);
        WAITMS(100);
        CHECK(G.upd_open && G.sel == sel && G.page == page && trk(G.sel)->playing == playing,
              "the prompt takes the buttons: the tracks and the page stay as they are");
        set_held(A_B, 1); set_held(A_B, 0);
        CHECK(!G.upd_open && u->state == UP_AVAILABLE, "B closes it (offered again next time)");
        set_held(A_R1, 1); set_held(A_R1, 0);
        CHECK(G.page != page, "the buttons work again");
        u->state = UP_CURRENT;
    }
    if (G.bio) { /* hold MENU: brickio's audio pop-up over the page; its release doesn't close the app; B closes it */
        int page = G.page;
        set_held(A_MENU, 1); WAITMS(UAP_HOLD_MS + 150);
        CHECK(uap_is_open(), "hold MENU opens the audio pop-up");
        SHOT("shot_audio");
        set_held(A_MENU, 0); WAITMS(50);
        set_held(A_R1, 1); set_held(A_R1, 0);
        CHECK(G.running && uap_is_open() && G.page == page, "letting MENU go keeps the app; the pop-up takes the buttons");
        set_held(A_B, 1); set_held(A_B, 0);
        CHECK(!uap_is_open() && G.running, "B closes the pop-up");
    }
    if (G.bio) { /* IO > ROUTING: the presets, each handed to the audio thread; the page from the pop-up's ROUTING row */
        int row = 0;
        while (PAGE_ROWS[PG_IO][row] != ROW_END && PAGE_ROWS[PG_IO][row] != ROW_ROUTING) row++;
        CHECK(PAGE_ROWS[PG_IO][row] == ROW_ROUTING, "the Routing row on the IO tab");
        G.page = PG_IO; G.sel_row[PG_IO] = row; WAITMS(50);
        press(A_RIGHT); WAITMS(400);
        int live = __atomic_load_n(&rt_live, __ATOMIC_RELAXED);
        CHECK(uar_page_which(&route_page) == ROUTE_MIX_TRACKS && (live & 0xff) == UAR_OUT_CH + 2 && (live & 0x200),
              "Routing MIX + TRACKS: the audio thread took it (track 1 on 3, the mix still on 1-2)");
        CHECK(e->out_peak > 0.01f, "the mix still sounds on a stereo device with MIX + TRACKS");
        SHOT("shot_multi");
        press(A_RIGHT); WAITMS(400);
        live = __atomic_load_n(&rt_live, __ATOMIC_RELAXED);
        CHECK(uar_page_which(&route_page) == ROUTE_STEREO_TRACKS && (live & 0xff) == UAR_OUT_PAIR && (live & 0x100) && !(live & 0x200),
              "... STEREO TRACKS: track 1 on 1-2, the mix gives way");
        press(A_LEFT); press(A_LEFT); WAITMS(400);
        live = __atomic_load_n(&rt_live, __ATOMIC_RELAXED);
        CHECK(uar_page_which(&route_page) == ROUTE_MIX_ONLY && (live & 0xff) == UAR_OUT_MAIN && (live & 0x200) && !(live & 0x100),
              "... MIX ONLY again: the mix on the output pair, as in stereo");
        FILE *rf = fopen(routing_path, "r");
        char rl[96] = "";
        if (rf) { if (!fgets(rl, sizeof rl, rf)) rl[0] = 0; fclose(rf); }
        CHECK(!strncmp(rl, "TRACK 1=in:main out:main", 24), "routing.txt saved beside conduit.cfg");
        /* the pop-up's ROUTING row: A opens the page over the app; it takes the buttons; B closes it */
        uap_open(1);
        char pv[96];
        POP_ROWS[0].value(pv, sizeof pv, POP_ROWS[0].ud);
        CHECK(!strncmp(pv, "MIX ONLY", 8), "the pop-up's ROUTING row shows the preset");
        POP_ROWS[0].press(POP_ROWS[0].ud); WAITMS(50);
        CHECK(!uap_is_open() && uar_page_is_open(&route_page), "... A there opens the routing page");
        SHOT("shot_routing");
        int was = G.eng.trk[G.sel].rec_state;
        set_held(A_B, 1); set_held(A_B, 0); WAITMS(50);
        CHECK(!uar_page_is_open(&route_page) && G.eng.trk[G.sel].rec_state == was && G.running, "B closes the page (the looper doesn't take it)");
    }
    fprintf(stderr, "SELFTEST PASS (driver %s, xruns in %u)\n", SDL_GetCurrentAudioDriver(), (unsigned)e->overruns);
    return 0;
}

#ifndef CONDUIT_TRIMUI
/* -------------------------------------------------------- the manual */

/* What tools/manual.py needs of the app (make manual): its controls, with their ranges and choices, and the MIDI
 * targets (controls.tsv, targets.txt), and a picture of each screen with music in the tracks (loop1.wav ... loop4.wav
 * in dir, whole bars at 100 BPM). 0: done */
static void man_value(int id, float v, char *o, size_t sz)
{
    float was = *pp(id), vt = G.eng.p[P_VERB_TYPE], ds = G.eng.p[P_DLY_SYNC];
    if (id != P_VERB_TYPE) G.eng.p[P_VERB_TYPE] = 2;   /* (what is fixed or synced has no range to show) */
    if (id != P_DLY_SYNC) G.eng.p[P_DLY_SYNC] = 0;
    *pp(id) = v;
    if (PD[id].kind == K_LOOPPOS) snprintf(o, sz, "%.0f%% of the take", v * 100);
    else {
        value_str(id, o, sz);
        char *c = strstr(o, PD[id].kind == K_ENUM ? "\n" : "  "); if (c) *c = 0;
        if (PD[id].kind != K_ENUM && o[0] != '(' && (c = strstr(o, " ("))) *c = 0;
    }
    *pp(id) = was; G.eng.p[P_VERB_TYPE] = vt; G.eng.p[P_DLY_SYNC] = ds;
}

static int man_lists(const char *dir)
{
    char p[700]; snprintf(p, sizeof p, "%s/controls.tsv", dir);
    FILE *f = fopen(p, "w"); if (!f) return 1;
    for (int pg = 0; pg < PG_N; pg++) {
        if (!grid_page(pg)) continue;
        G.page = pg;
        const char *title = ""; int scr = 1;
        for (const int *g = GRID[pg]; *g != ROW_END; g++) {
            if (*g == GPAIR) continue;
            if (*g == GBREAK) { scr = 2; continue; }
            if (*g <= GCOL(0)) { title = GRID_TITLE[GCOL(0) - *g]; continue; }
            char cell[48] = "", range[600] = "", def[200] = "", lo[200], hi[200];
            if (*g >= 0) {
                const ParamDesc *d = &PD[*g];
                grid_name(*g, cell, sizeof cell);
                man_value(*g, *pp(*g), def, sizeof def);
                if (d->kind == K_ENUM) for (int i = (int)d->min; i <= (int)d->max; i++) {
                    size_t l = strlen(range); snprintf(range + l, sizeof range - l, "%s%s", i ? " | " : "", d->labels[i]);
                } else if (*g == P_SC_HITS || *g == P_MSC_HITS) {   /* (shown as "5 of 16": no more than there are steps) */
                    snprintf(range, sizeof range, "%.0f to %.0f", d->min, d->max);
                } else {
                    man_value(*g, d->min, lo, sizeof lo); man_value(*g, d->max, hi, sizeof hi);
                    snprintf(range, sizeof range, "%s to %s", lo, hi);
                }
            }
            fprintf(f, "%s\t%d\t%s\t%s\t%s\t%s\t%s\n", PAGE_NAME[pg], scr, title, cell, row_label(*g), range, def);
        }
    }
    int bad = fclose(f);
    snprintf(p, sizeof p, "%s/targets.txt", dir);
    if (!(f = fopen(p, "w"))) return 1;
    for (int i = 0; i < G.ntg; i++) fprintf(f, "%s\t%s\n", G.tg[i].kind == MT_PARAM ? "setting" : G.tg[i].kind == MT_LIVE ? "live" : "action", G.tg[i].name);
    return fclose(f) || bad;
}

static int manual_shots(const char *dir)
{
    char p[700]; Engine *e = &G.eng;
    if (man_lists(dir)) { fprintf(stderr, "manual: can't write to %s\n", dir); return 1; }
#define MSHOT(name) do { G.toast_until = 0; WAITMS(120); G.toast_until = 0; draw(); snprintf(p, sizeof p, "%s/%s.ppm", dir, name); screenshot(p); } while (0)
#define HIT(b) do { set_held(b, 1); set_held(b, 0); } while (0)
    WAITMS(400);
    /* four loops at 100 BPM, whole bars, playing */
    e->p[P_TEMPO] = 100; e->p[P_BEATS] = 4; e->p[P_TEMPO_ON] = 1; e->p[P_AUTOSAVE] = 0;
    aud_lock(); eng_set_bar(e, eng_tempo_bar(e->p)); aud_unlock();
    static const float vol[] = { 0.9f, 1.f, 0.7f, 0.8f }, pan[] = { 0, 0, -0.35f, 0.4f };
    for (int k = 0; k < CD_TRACKS; k++) {
        snprintf(p, sizeof p, "%s/loop%d.wav", dir, k + 1);
        int n; float *b = wav_read(p, CD_SR, trk(k)->cap, &n);
        if (!b) { fprintf(stderr, "manual: no %s\n", p); return 1; }
        aud_lock(); eng_set_buffer(e, k, b, n); aud_unlock(); free(b);
        trk(k)->p[P_VOLUME] = vol[k]; trk(k)->p[P_PAN] = pan[k];
        if (!eng_track_synced(e, k)) { fprintf(stderr, "manual: loop%d.wav isn't whole bars\n", k + 1); return 1; }
    }
    play_all(); WAITMS(1700);
    if (e->out_peak < 0.01f) { fprintf(stderr, "manual: the loops don't sound\n"); return 1; }
    G.sel = 1; MSHOT("main");
    /* recording into track 4, the others playing */
    aud_lock(); eng_clear(e, 3); aud_unlock();
    G.sel = 3; do_action(ACT_REC, 3);
    { Uint32 t0 = SDL_GetTicks(); while (trk(3)->rec_state != ST_REC && SDL_GetTicks() - t0 < 6000) WAITMS(10); }
    WAITMS(1500); if (trk(3)->rec_state != ST_REC) { fprintf(stderr, "manual: not recording\n"); return 1; }
    MSHOT("rec");
    do_action(ACT_REC, 3);
    { Uint32 t0 = SDL_GetTicks(); while (trk(3)->rec_state == ST_REC && SDL_GetTicks() - t0 < 6000) WAITMS(10); }
    /* a mix worth a picture */
    trk(2)->p[P_VERB_SEND] = 0.4f; trk(1)->p[P_EQ_LOW] = 3; trk(1)->p[P_TFILT] = -0.35f; trk(1)->p[P_VERB_SEND] = 0.15f;
    e->p[P_DRIVE] = 0.25f; e->p[P_DLY_SYNC] = 3; e->p[P_DLY_MIX] = 0.3f; e->p[P_DLY_FB] = 0.4f; e->p[P_PINGPONG] = 1;
    e->p[P_FILT_MODE] = 1; e->p[P_CUTOFF] = 0.8f; e->p[P_VERB_TYPE] = 2; e->p[P_GLUE] = 0.4f; e->p[P_CLICK] = CLICK_REC;
    e->p[P_COUNT_IN] = 1; e->p[P_AUTOSAVE] = 1; e->p[P_IN_VERB_SEND] = 0.3f;
    trk(0)->p[P_SC_MODE] = SC_SCATTER; trk(0)->p[P_SC_VAR] = 3; e->p[P_MSC_MODE] = SC_STUTTER; e->p[P_MSC_HITS] = 3;
    aud_lock(); eng_scene_store(e, 0); eng_scene_store(e, 1); aud_unlock();
    G.sel = 0; G.screen = 1; WAITMS(900); MSHOT("seq_screen"); G.screen = 0;
    for (int pg = 0; pg < PG_N; pg++) {
        if (!grid_page(pg)) continue;
        G.pop = 1; G.page = pg; G.sel = pg == PG_SEQ ? 0 : 1; char nm[32];
        G.sel_row[pg] = 0; snprintf(nm, sizeof nm, "page_%s_1", PAGE_NAME[pg]); MSHOT(nm);
        for (const int *g = GRID[pg]; *g != ROW_END; g++) if (*g == GBREAK) {
            int row = 0; while (PAGE_ROWS[pg][row] != (g[2] == GPAIR ? g[3] : g[2])) row++;   /* its first control */
            G.sel_row[pg] = row; snprintf(nm, sizeof nm, "page_%s_2", PAGE_NAME[pg]); MSHOT(nm);
        }
    }
    e->p[P_MSC_MODE] = SC_OFF; trk(0)->p[P_SC_MODE] = SC_OFF;
    /* MIDI, with a few things mapped */
    static const struct { const char *key; Bind b; } map[] = { { "rec", { MM_NOTE, 9, 36, 0 } }, { "play", { MM_NOTE, 9, 37, 0 } },
        { "overdub", { MM_NOTE, 9, 38, 0 } }, { "undo", { MM_NOTE, 9, 39, 0 } }, { "scene_1", { MM_NOTE, 9, 40, 0 } }, { "scene_2", { MM_NOTE, 9, 41, 0 } } };
    for (int i = 0; i < G.ntg; i++) for (size_t j = 0; j < sizeof map / sizeof map[0]; j++) if (!strcmp(G.tg[i].key, map[j].key)) G.bind[i] = map[j].b;
    G.page = PG_MIDI; G.sel_row[PG_MIDI] = 2; G.scroll[PG_MIDI] = 0; MSHOT("page_MIDI_1");
    /* FILES, with a session and what a save makes */
    static SessSnap ss; mkdirs(sess_root()); sess_dir(p, sizeof p, "SUNDAY-SET");
    char sd[700]; snprintf(sd, sizeof sd, "%s", p);
    aud_lock(); sess_snap(e, &ss); aud_unlock(); if (sess_write(e, &ss, sd, NULL)) fprintf(stderr, "manual: no session\n");
    save_all(); scan_files(); G.page = PG_FILES; G.sel_row[PG_FILES] = 2; G.scroll[PG_FILES] = 0; MSHOT("page_FILES_1");
    G.pop = 0; G.sel = 0;
    set_held(A_SEL, 1); HIT(A_A); set_held(A_SEL, 0); MSHOT("name"); HIT(A_A); MSHOT("keyboard"); HIT(A_START); HIT(A_B);
    set_held(A_SEL, 1); HIT(A_RIGHT); set_held(A_SEL, 0); G.xy_x = -0.5f; G.xy_y = -0.4f; WAITMS(200); MSHOT("xy");
    set_held(A_SEL, 1); HIT(A_LEFT); HIT(A_RIGHT); set_held(A_SEL, 0);
    if (G.bio) {
        uap_open(1); MSHOT("audio"); POP_ROWS[0].press(POP_ROWS[0].ud); MSHOT("routing"); HIT(A_B);
    }
    fprintf(stderr, "manual: pictures and lists in %s\n", dir);
    return 0;
}
#endif

/* -------------------------------------------------------------- main */

int main(int argc, char **argv)
{
    int test = 0, crash_test = 0; const char *shots = NULL, *man = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--selftest")) test = 1;
        else if (!strcmp(argv[i], "--shots") && i + 1 < argc) shots = argv[++i];
        else if (!strcmp(argv[i], "--manual") && i + 1 < argc) man = argv[++i];
        else if (!strcmp(argv[i], "--version")) { puts("Conduit " CONDUIT_VERSION); return 0; }
        else if (!strcmp(argv[i], "--crash-test")) crash_test = 1;
    }
#ifdef CONDUIT_TRIMUI
    perf_init("CONDUIT", "Conduit " CONDUIT_VERSION " (TrimUI)");
#else
    perf_init("CONDUIT", "Conduit " CONDUIT_VERSION " (desktop)");
#endif
    perf_before_stat(log_engine);
    if (crash_test) {
        /* checks the CRASH lines: a write to an address no one has (not a null one, which the
         * compiler may turn into a trap of its own) */
        perf_where("the crash test (--crash-test)");
        volatile int *bad = (volatile int *)(uintptr_t)strtoul("16", NULL, 10);
        *bad = 1;
    }
    const char *rd = getenv("CONDUIT_REC_DIR"), *cf = getenv("CONDUIT_CFG");
    snprintf(G.rec_dir, sizeof G.rec_dir, "%s", rd && *rd ? rd : "recordings");
    snprintf(G.cfg_path, sizeof G.cfg_path, "%s", cf && *cf ? cf : "conduit.cfg");
    mkdirs(G.rec_dir);
    perf_watch_dir(G.rec_dir);
    page_rows_init();

    if (eng_init(&G.eng, MAX_SECONDS)) { perf_log("ERROR", "out of memory for the tracks"); perf_close("out of memory"); return 1; }
    sess_setup(PKEY, clamp_param);
    build_targets();
    for (int k = 0; k < CD_TRACKS; k++) { G.send_mem[k] = 1.f; G.verb_mem[k] = 0.5f; }
    G.sel_row[PG_FX] = 1;   /* the first setting, under its heading */
    load_cfg();
    route_load();
    /* the audio path: brickio unless conduit.cfg says audio_path=sdl (CONDUIT_AUDIO_PATH=sdl|brickio overrides) */
    { const char *ap = getenv("CONDUIT_AUDIO_PATH");
      if (ap && *ap) G.audio_sdl = !strcmp(ap, "sdl");
      G.bio = !G.audio_sdl; }
    if (G.bio) {
        /* the audio pop-up's audio mode and driver, kept in audio.txt, read before they start */
        const char *at = getenv("CONDUIT_AUDIO_TXT");
        ua_settings(at && *at ? at : "audio.txt");
        uap_set_title("Conduit");
        uap_set_rows("CONDUIT", POP_ROWS, 1);
        ua_pin("CONDUIT");
    }   /* the audio threads get cores of their own: before SDL's threads and MIDI's start */
    /* the self-updater: on by default on the TrimUI; CONDUIT_UPDATE=0 (in launch.sh) turns it off,
     * CONDUIT_UPDATE=1 turns it on in a desktop build */
#ifdef CONDUIT_TRIMUI
    G.upd_auto = !test;
#endif
    if (getenv("CONDUIT_UPDATE")) G.upd_auto = atoi(getenv("CONDUIT_UPDATE")) != 0;
    update_setup(&conduit_release);
    if (G.upd_auto) https_init("Conduit/" CONDUIT_VERSION " (TrimUI Brick)", "cacert.pem");
    fprintf(stderr, "[conduit] update check %s (%s)\n", G.upd_auto ? "on" : "off", update_asset());

    SDL_SetHint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");
    if (SDL_Init(SDL_INIT_AUDIO | SDL_INIT_VIDEO | SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS)) {
        perf_log("ERROR", "SDL_Init: %s", SDL_GetError()); perf_close("SDL couldn't start"); return 1;
    }
    G.win = SDL_CreateWindow("Conduit", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, SW, SH,
                             SDL_WINDOW_SHOWN | (getenv("CONDUIT_WINDOWED") ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP));
    if (!G.win) { perf_log("ERROR", "window: %s", SDL_GetError()); perf_close("no window"); return 1; }
    G.ren = SDL_CreateRenderer(G.win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!G.ren) G.ren = SDL_CreateRenderer(G.win, -1, SDL_RENDERER_SOFTWARE);
    if (!G.ren) { perf_log("ERROR", "renderer: %s", SDL_GetError()); perf_close("no renderer"); return 1; }
    { SDL_RendererInfo ri; SDL_version sv; SDL_GetVersion(&sv);
      if (!SDL_GetRendererInfo(G.ren, &ri))
          perf_log("SYS", "SDL %d.%d.%d, video %s, renderer %s%s, audio %s", sv.major, sv.minor, sv.patch,
                   SDL_GetCurrentVideoDriver(), ri.name, ri.flags & SDL_RENDERER_PRESENTVSYNC ? " (vsync)" : "",
                   SDL_GetCurrentAudioDriver() ?: "?"); }
    SDL_RenderSetLogicalSize(G.ren, SW, SH);
    SDL_ShowCursor(0);
    /* MustardOS: the screen can stay dark once the window is up; mux_launch.sh points this at wake_screen.sh */
    { const char *wake = getenv("CONDUIT_SCREEN_WAKE");
      if (wake && *wake) { char cmd[600]; snprintf(cmd, sizeof cmd, "'%s' >/dev/null 2>&1 &", wake); if (system(cmd)) {} } }
    make_lamps();
    make_knob();
    make_bg();
    open_pads();

    if (G.bio) {
        /* lib/brickio: a USB interface first, straight through ALSA (DIRECT, DUPLEX on one interface), the
         * system's default otherwise; it follows hot-plugging and keeps its choices in audio.txt */
        static char audio_txt[512];
        const char *at = getenv("CONDUIT_AUDIO_TXT");
        snprintf(audio_txt, sizeof audio_txt, "%s", at && *at ? at : "audio.txt");
        /* every channel to Conduit (process_mc): it routes them itself (route.c, the routing page); MIX ONLY,
         * the mix on the pop-up's output pair and the input from its input pair, as before */
        bio_route();
        UaConfig ac = { .app = "CONDUIT", .brick_name = "Conduit", .speaker_guard = 0, .process = NULL, .process_mc = bio_process_mc, .ud = &G.eng,
                        .log = perf_log, .settings = audio_txt, .opened = bio_opened, .rate = CD_SR };
        ua_start(&ac);
        bio_tick();
    } else {
        if (open_output()) { toast(1, "No audio output available"); }
        open_input(0);
    }
    perf_log("AUDIO", "path: %s", G.bio ? "brickio (lib/brickio)" : "SDL (audio_path=sdl)");
    cm_start(&G.eng);
    ws_init(&G.eng, &(WsConfig){ cm_link_leads, cm_wifi_pos });
    fprintf(stderr, "[conduit] audio driver %s, input '%s', recordings -> %s\n",
            SDL_GetCurrentAudioDriver(), G.in_open, G.rec_dir);
    for (int i = 0; i < SDL_GetNumAudioDevices(1); i++)
        fprintf(stderr, "[conduit]   capture %d: %s\n", i, SDL_GetAudioDeviceName(i, 1));
    if (G.in_failed) toast(1, "No input device - plug in USB audio or check IO page");
    else toast(0, "Input: %s", G.in_open);

    /* what was being played the last time is kept as LAST (it can take a moment to read it back) */
    int resume = G.eng.p[P_AUTOSAVE] > 1.5f;
    if (G.eng.p[P_AUTOSAVE] > 0.5f && (sess_there(SESS_AUTO) || (resume && sess_there(SESS_LAST)))) {
        G.auto_on = 1;
        if (sess_auto_begin(&G.eng, sess_root())) perf_log("NOTE", "the last session is kept as " SESS_LAST);
        /* (LAST may be from before, when the last run ended before its first autosave) */
        if (resume && sess_there(SESS_LAST) && session_open(SESS_LAST)) {
            static SessSnap s;
            aud_lock(); sess_snap(&G.eng, &s); aud_unlock();
            sess_auto_same(&s);
        }
    }
    scan_files();

    G.running = 1;
    G.upd_next = SDL_GetTicks() + 5000;
    int rc = 0;
    if (test) rc = selftest(shots);
#ifndef CONDUIT_TRIMUI
    else if (man) rc = manual_shots(man);
#else
    else if (man) rc = 1;
#endif
    else
        while (G.running) {
            perf_where("handling the buttons and MIDI");
            tick_ui();
            perf_where("checking for an update");
            update_watch(SDL_GetTicks());
            perf_where("drawing the screen");
            draw();
            perf_where("waiting for the next frame");
            SDL_Delay(4);
        }
    perf_where("closing");

    save_cfg();
    if (G.bio) ua_set_ipad(0);   /* gives the clock link its port back: before cm_stop, which ends the link */
    ws_stop();
    cm_stop();
    if (G.auto_on) { for (int k = 0; k < CD_TRACKS; k++) trk(k)->overdub = 0; SDL_Delay(30); }
    if (G.bio) ua_stop();
    if (G.in_dev) SDL_CloseAudioDevice(G.in_dev);
    if (G.out_dev) SDL_CloseAudioDevice(G.out_dev);
    auto_close();
    SDL_DestroyRenderer(G.ren); SDL_DestroyWindow(G.win);
    SDL_Quit();
    eng_free(&G.eng);
    perf_close(test ? (rc ? "the self-test failed" : "the self-test passed") : G.quit_why ? G.quit_why : "closed");
    return update_status()->state == UP_INSTALLED ? RELAUNCH_STATUS : rc; /* launch.sh starts the new version */
}
