/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * The settings: their names, ranges and choices, the pop-ups' pages (GRID) and the buttons' names.
 */
#include "app.h"

/* ------------------------------------------------------------ params */

const char *const L_ONOFF[] = { "Off", "On" };
static const char *const L_FILT[] = { "Off", "Low-pass", "High-pass", "Band-pass" };
const char *const L_DSYNC[] = { "Free (ms)", "1/16 bar", "1/8 bar", "1/4 bar", "1/3 bar", "1/2 bar", "1 bar" };
static const char *const L_TRIG[] = { "Instant", "Threshold" };
static const char *const L_FMT[] = { "16-bit PCM", "32-bit float" };
static const char *const L_DECAY[] = { "While overdubbing", "Always (loop fades)", "Always (loop wears like tape)" };
static const char *const L_LEN[] = { "Synced (whole bars)", "Free" };
static const char *const L_VERB[] = { "Bloom 1  exact MidiVerb II #45", "Bloom 2  exact MidiVerb II #49",
                                      "Bloom 1  adjustable", "Bloom 2  adjustable (+85 ms)" };
static const char *const L_CLOCK[] = { "Internal (first loop = 1 bar)", "MIDI clock (USB)", "Auto (follow a clock when one comes)" };
static const char *const L_START[] = { "Follow", "Ignore (the clock only)" };
static const char *const L_CLKDIV[] = { "1/4", "1/3", "1/2", "2/3", "x1", "3/2", "x2", "x3", "x4" };
const char *const L_SCAT[] = { "Off", "Shuffle", "Stutter", "Reverse", "Chop (only the picked steps sound)",
                                      "Scatter (all of them)", "Grain" };
static const char *const L_SCTRIG[] = { "Random (Amount)", "Euclidean (Hits, Steps, Rotate)" };
static const char *const L_SCDIV[SC_SIZES] = { "1 bar", "1/2", "1/4 (a beat)", "1/4 triplet", "1/8 dotted", "1/8",
                                               "1/8 triplet", "1/16 dotted", "1/16", "1/16 triplet", "1/32", "1/64" };
const char *const L_SCDIV_SHORT[SC_SIZES] = { "1 bar", "1/2", "1/4", "1/4T", "1/8.", "1/8", "1/8T", "1/16.", "1/16", "1/16T", "1/32", "1/64" };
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
const char *const L_GLIDE[] = { "Off (all at once)", "Over 1/2 bar", "Over 1 bar", "Over 2 bars", "Over 4 bars", "Over 8 bars", "Over 16 bars" };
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

const ParamDesc PD[P_COUNT] = {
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
const char *const PKEY[P_COUNT] = {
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

int row_scene(int id) { return id <= ROW_SCENE1 && id >= ROW_SCENE4 ? ROW_SCENE1 - id : -1; }   /* which scene's (-1: no scene's) */
const char *const PAGE_NAME[PG_N] = { "TRACK", "SEQ", "EFFECTS", "MIX", "SYNC", "IO", "MIDI", "FILES" };
const char *const GRID_TITLE[GT_N] = { "LOOP", "PITCH  DECAY", "LEVEL  SENDS", "TRACK %d PATTERN",
    "TRACK %d SHAPE", "MIX PATTERN", "MIX SHAPE", "DRIVE  CRUSH  FILTER", "DELAY", "DELAY COLOUR", "REVERB", "REVERB TONE",
    "BAR", "MIDI CLOCK IN", "MIDI CLOCK OUT", "INPUT", "LIVE FX  TAKES", "DEVICES", "ROUTING",
    "EQ  FILTER", "SCENES", "GLUE  (THE MIX)", "CAPTURE  SESSION", "TEMPO  CLICK", "MIX FEEDBACK", "OUTPUT", "MOVE 1", "MOVE 2", "EFFECTS MOVE" };
const int GRID[PG_N][64] = {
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
int PAGE_ROWS[PG_N][64];
int grid_page(int pg) { return GRID[pg][0] <= GCOL(0); }
void page_rows_init(void)
{
    for (int pg = 0; pg < PG_N; pg++) {
        int n = 0;
        for (int i = 0; grid_page(pg) && GRID[pg][i] != ROW_END; i++)
            if (GRID[pg][i] > GCOL(0) && GRID[pg][i] != GPAIR && GRID[pg][i] != GBREAK) PAGE_ROWS[pg][n++] = GRID[pg][i];
        PAGE_ROWS[pg][n] = ROW_END;
    }
}
int page_count(int pg) { int n = 0; while (PAGE_ROWS[pg][n] != ROW_END) n++; return n; }

/* ------------------------------------------------------------- input */

const char *const ACT_KEY[A_N] = { "up", "down", "left", "right", "a", "b", "x", "y",
                                          "l1", "r1", "l2", "r2", "select", "start", "menu" };
