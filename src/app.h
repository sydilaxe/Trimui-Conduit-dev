/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Conduit's app, between its files: the types, the state (G), and what one file uses of another.
 */
#ifndef CONDUIT_APP_H
#define CONDUIT_APP_H

#include <SDL2/SDL.h>
#include "dsp.h"
#include "motion.h"
#include "wav.h"
#include "session.h"
#include "clockmidi.h"
#include "wifisync.h"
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

enum { ROW_IN_DEV = -1, ROW_OUT_DEV = -2, ROW_FOLDER = -3, ROW_DIAG = -4, ROW_TEMPO = -5, ROW_MIDI_DEV = -6,
       ROW_BUFFER = -12, ROW_LATENCY = -13,   /* brickio's buffer and its round-trip test */
       ROW_ROUTING = -14,                     /* brickio's routing page: its preset */
       ROW_SCENE1 = -15, ROW_SCENE4 = -18,    /* the scenes */
       ROW_END = -100 };
enum { PG_TRACK, PG_SEQ, PG_FX, PG_MIX, PG_SYNC, PG_IO, PG_MIDI, PG_FILES, PG_N };
/* a page's controls in columns, each under a title. UP/DOWN walk them column by column: PAGE_ROWS,
 * worked out from this at the start (MIDI and FILES are lists, and have none) */
#define GCOL(t) (-200 - (t))
#define GPAIR (-150)   /* the next two share a row */
#define GBREAK (-151)  /* a page too full for big controls: the columns from here on a second screen of it (UP / DOWN go on to it) */
enum { GT_WINDOW, GT_PITCH, GT_LEVEL, GT_TSC_PAT, GT_TSC_SHAPE, GT_MSC_PAT, GT_MSC_SHAPE,
       GT_TONE, GT_DLY, GT_DLY2, GT_VERB, GT_VERB2,
       GT_CLOCK, GT_MIDI, GT_MIDI_OUT, GT_INPUT, GT_LIVE, GT_DEVS, GT_MULTI, GT_EQ, GT_SCENES, GT_GLUE, GT_KEEP, GT_TEMPO, GT_MSC_FB, GT_OUT, GT_MV1, GT_MV2, GT_FMV, GT_N };

/* ------------------------------------------------------------- input */

enum { A_UP, A_DOWN, A_LEFT, A_RIGHT, A_A, A_B, A_X, A_Y, A_L1, A_R1, A_L2, A_R2,
       A_SEL, A_START, A_MENU, A_N };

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

extern App G;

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

/* src/app.c */
extern struct Saved { char base[600]; char sfx[CD_TRACKS + 1][8]; int n; } saved;   /* what the last save from the buttons wrote */
extern int legacy_seen;   /* conduit.cfg had the old multichannel settings */
void toast(int bad, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
Track *trk(int k);
float *pp(int id);
void mkdirs(const char *path);
int ci_contains(const char *s, const char *needle);
void stamp_base(char *out, size_t sz, const char *probe_suffix);
const char *sess_root(void);
void scan_files(void);
void pop_show(int pg);
void pop_close(void);
void build_targets(void);
void bind_str(const Bind *b, char *o, size_t sz);
float clamp_param(int id, float x);
void load_cfg(void);
void save_cfg(void);

/* src/params.c */
extern const ParamDesc PD[P_COUNT];
extern const char *const PKEY[P_COUNT], *const L_ONOFF[], *const L_DSYNC[], *const L_SCAT[], *const L_SCDIV_SHORT[SC_SIZES], *const L_GLIDE[];
extern const char *const PAGE_NAME[PG_N], *const GRID_TITLE[GT_N], *const ACT_KEY[A_N];
extern const int GRID[PG_N][64];
extern int PAGE_ROWS[PG_N][64];
int row_scene(int id);
int grid_page(int pg);
void page_rows_init(void);
int page_count(int pg);

/* src/audio.c */
extern char routing_path[600];
extern int rt_live;   /* (__atomic) what the audio thread routes, for the self-test */
extern const UapRow POP_ROWS[];
void aud_lock(void);
void aud_unlock(void);
void route_channels(UarChannels *c, void *ud);
void route_load(void);
void bio_route(void);
void bio_process_mc(const float *in, int in_ch, float *out, int out_ch, int frames, int have_input, void *ud);
void bio_opened(int frames, const char *device);
void bio_tick(void);
int open_output(void);
void open_input(int announce);
void cycle_device(int capture, int dir);

/* src/actions.c */
void describe_len(char *o, size_t sz, int frames, double cyc);
int save_all(void);
int save_track(int k);
void name_open(void);
void name_button(int a);
void resample(int k);
void load_file(int i);
void play_all(void);
void do_undo(int k);
void do_swap(int k, int dir);
void capture_tick(void);
void scene_recall(int i);
void scene_store(int i);
void sess_dir(char *o, size_t n, const char *name);
int sess_there(const char *name);
int any_take(void);
void session_ask(void);
int session_open(const char *name);
void auto_tick(void);
void auto_close(void);
void xy_apply(void);
void xy_toggle(void);
void xy_centre(void);
void do_action(int act, int k);
void win_set(Track *t, float s, float z);
void live_set(int what, int k, float v);
void set_param(int id, int k, float v);

/* src/input.c */
void midi_apply(int i, const MidiMsg *m);
void midi_tick(void);
void sticks_tick(void);
void adjust(int id, int dir);
int row_count(int pg);
void move_sel(int dir);
void press(int a);
void set_held(int a, int down);
void repeat_tick(void);
void open_pads(void);
void handle_event(SDL_Event *e);

/* src/watch.c */
void log_watch(void);
int wifi_leads(void);
void log_engine(void);

/* src/draw.c */
extern SDL_Texture *tex_glow, *tex_disc, *tex_lens, *tex_knob, *tex_bg, *tex_pop;
void col(Uint32 c, Uint8 a);
void fill(int x, int y, int w, int h, Uint32 c, Uint8 a);
int text(int x, int y, Uint32 c, float scale, const char *s);
int stamp_w(const char *s, float sc, int sp);
int stamp_ink(int x, int y, Uint32 ink, float sc, int sp, const char *s);
int stamp(int x, int y, float sc, int sp, const char *s);
void well(int x, int y, int w, int h, Uint32 c);
void make_knob(void);
void make_lamps(void);
void disc(int cx, int cy, float r, SDL_Texture *t, Uint32 c, Uint8 a);
Uint32 mixc(Uint32 a, Uint32 b, float t);
void lamp(int cx, int cy, int r, Uint32 c, int lit);
void make_bg(void);
void textf(int x, int y, Uint32 c, float sc, const char *fmt, ...) __attribute__((format(printf, 5, 6)));
void text_right(int xr, int y, Uint32 c, float sc, const char *s);
void fit(char *out, size_t sz, const char *s, int maxch);
int sc_view(int id, float *tp);
void value_str(int id, char *o, size_t sz);
const char *track_state(int k, Uint32 *c);
void draw_master_seq(int y);
void draw_lane(int k);
const char *row_label(int id);
void row_info(int id, char *v, size_t sz, int maxch);

/* src/grid.c */
void grid_name(int id, char *o, size_t sz);
void tape_l(int x, int y, Uint32 c, float ts, const char *v, int room);
void draw_grid(int x0, int w, int y0, int y1);

/* src/screen.c */
void draw(void);
void draw_loading(void); /* the first thing on the screen, until everything is up */
void update_input(int a);
void update_watch(Uint32 now);

/* src/selftest.c */
void tick_ui(void);
int selftest(const char *shot_dir);
int manual_shots(const char *dir);

#endif
