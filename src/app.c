/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * What every page shares: the app's state (G), toasts, names and lists of what is saved, the MIDI map and conduit.cfg.
 */
#include "app.h"

App G;

void toast(int bad, const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    vsnprintf(G.toast, sizeof G.toast, fmt, ap);
    va_end(ap);
    G.toast_until = SDL_GetTicks() + 2600; G.toast_bad = bad;
    perf_log(bad ? "ERROR" : "NOTE", "%s", G.toast);
}

Track *trk(int k) { return &G.eng.trk[k]; }
float *pp(int id) { return id < P_TRACK_N ? &G.eng.trk[G.sel].p[id] : &G.eng.p[id]; }

/* --------------------------------------------------------- utilities */

void mkdirs(const char *path)
{
    char t[512]; snprintf(t, sizeof t, "%s", path);
    for (char *p = t + 1; *p; p++) if (*p == '/') { *p = 0; mkdir(t, 0775); *p = '/'; }
    mkdir(t, 0775);
}

int ci_contains(const char *s, const char *needle)
{
    size_t n = strlen(needle);
    for (; s && *s; s++) if (!strncasecmp(s, needle, n)) return 1;
    return 0;
}

/* recordings/conduit_<time>[_n] -- one stamp for the files saved together */
/* what the last save from the buttons wrote, for the name pop-up to rename and move: base + "_" + sfx + ".wav" */
struct Saved saved;

void stamp_base(char *out, size_t sz, const char *probe_suffix)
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
const char *sess_root(void)
{
    static char p[600];
    snprintf(p, sizeof p, "%s/_sessions", G.rec_dir);
    return p;
}

/* the WAVs in recordings/ and in its folders ("FOLDER/name.wav"), newest first (brickio's samplefs) */
void scan_files(void)
{
    static SfsEntry ents[MAX_FILES];
    int n = sfs_list_wavs(G.rec_dir, ents, MAX_FILES, SFS_NEWEST);
    for (int i = 0; i < n; i++) { snprintf(G.files[i], sizeof G.files[i], "%.*s", SFS_REL - 1, ents[i].rel); G.fsize[i] = (long)ents[i].size; }
    G.nfiles = n;
    G.nsess = sess_list(sess_root(), G.sess, MAX_SESS);
    if (G.sel_row[PG_FILES] >= G.nfiles + FILE_ACT) G.sel_row[PG_FILES] = G.nfiles + FILE_ACT - 1;
}

/* the pop-ups: up, a page's controls take the buttons; down, the lanes do */
void pop_show(int pg)
{
    G.page = pg; G.pop = 1; G.learn = -1; G.del_confirm = 0;
    if (pg != PG_SEQ) G.pop_last = pg;
    if (pg == PG_FILES) scan_files();
}
void pop_close(void) { G.pop = 0; G.learn = -1; G.del_confirm = 0; }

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

void build_targets(void)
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

void bind_str(const Bind *b, char *o, size_t sz)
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
int legacy_seen;
static const int PERSIST_T[] = { P_DECAY, P_DECAY_MODE, P_VOLUME, P_PAN, P_FX_SEND, P_VERB_SEND, P_SYNC,
                                  P_SC_DIV, P_SC_AMOUNT, P_SC_GATE, P_SC_BARS, P_SC_TRIG, P_SC_HITS, P_SC_STEPS, P_SC_ROT,
                                  P_SC_EVOLVE, P_SC_ATTACK, P_STRETCH };
#define NPERSIST (int)(sizeof PERSIST / sizeof PERSIST[0])
#define NPERSIST_T (int)(sizeof PERSIST_T / sizeof PERSIST_T[0])

float clamp_param(int id, float x) { const ParamDesc *d = &PD[id]; return x < d->min ? d->min : x > d->max ? d->max : x; }

void load_cfg(void)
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

void save_cfg(void)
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
