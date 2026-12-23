/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Sessions: the four loops as they are, their settings, the bar, the effects and the scenes, each in a folder of
 * its own: session.txt (the settings, by conduit.cfg's names) and a 32-bit float WAV a take.
 *
 * A session is only ever the old one or the new one, whenever the power goes: takes are written to new names and
 * synced, then session.txt is replaced (renamed over the old one), then the takes it no longer names are removed.
 * A take that hasn't changed since the last save (or since the session was opened) isn't written again.
 *
 * The autosave writes from a thread of its own, reading the takes a little at a time while they play. */
#pragma once
#include "dsp.h"
#include <time.h>

#define SESS_AUTO "AUTOSAVE"   /* what is being played now */
#define SESS_LAST "LAST"       /* the autosave of the time before */

/* a session as it was at one moment, but for the takes' samples */
typedef struct {
    float *buf[CD_TRACKS]; uint32_t edit[CD_TRACKS], wrote[CD_TRACKS];   /* the take: still the same one while
                                  the first two match, and not a sample of it different while all three do */
    int len[CD_TRACKS], synced[CD_TRACKS];
    double phase0[CD_TRACKS], cyc_rec[CD_TRACKS], cycles[CD_TRACKS], cyc;
    float t[CD_TRACKS][P_TRACK_N], g[P_COUNT];
    int scene_cur; Scene scene[CD_SCENES];
} SessSnap;

/* a session read back: put it in with sess_put */
typedef struct {
    Take k[CD_TRACKS]; int has[CD_TRACKS], tracks, scene_cur;
    double cyc;
    float t[CD_TRACKS][P_TRACK_N], g[P_COUNT];
    unsigned char seen[P_COUNT];
    Scene scene[CD_SCENES];
    char dir[1024], file[CD_TRACKS][48];   /* where from (a file: the whole take) */
} SessLoad;

typedef struct { char name[64]; time_t mtime; int tracks; } SessInfo;

/* keys: conduit.cfg's names of the settings; clamp: a value into its range */
void sess_setup(const char *const *keys, float (*clamp)(int id, float v));
int  sess_param(int id);               /* a setting a session holds (not the devices', the clock's or the recording's) */
int  sess_steady(const Engine *e);     /* nothing recording or being overdubbed: it can be saved */
int  sess_any(const SessSnap *s);      /* a track with a take */
void sess_snap(Engine *e, SessSnap *s);   /* [lock] */

/* Write it to dir (made when it isn't there). 0, an errno, or -1: a take changed meanwhile, nothing was replaced.
 * takes (may be NULL): how many had to be written. */
int  sess_write(Engine *e, const SessSnap *s, const char *dir, int *takes);
/* 0, or an errno (ENOMEM: there isn't the memory for its takes beside what is loaded); the takes too. No lock */
int  sess_read(Engine *e, const char *dir, SessLoad *l);
extern long sess_room_kb;              /* tests: this much memory is free (-1: ask the system) */
void sess_put(Engine *e, SessLoad *l); /* [lock] the tracks stopped, the undo steps gone */
void sess_drop(SessLoad *l);
int  sess_list(const char *root, SessInfo *out, int max);        /* newest first */
int  sess_delete(const char *dir);     /* only a session's own files, then its folder; 0 or an errno */

/* The autosave. sess_auto_begin moves the last run's to SESS_LAST, and starts the thread. */
int  sess_auto_begin(Engine *e, const char *root);   /* 1: there was one */
int  sess_auto_due(const Engine *e);   /* something changed since the last one, and the thread is free */
void sess_auto_same(const SessSnap *s);/* SESS_LAST, just opened: it is kept there already, until something changes */
void sess_auto_save(const SessSnap *s);/* hand it over (returns at once) */
int  sess_auto_result(int *err, float *secs);   /* one finished since the last call: 1, err as sess_write's */
void sess_auto_end(const SessSnap *s); /* the last one, if something changed (NULL: none), waits for it, stops the thread */
