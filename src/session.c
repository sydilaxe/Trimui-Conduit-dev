/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "session.h"
#include "wav.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define PATHN 1024
#define CHUNK 16384   /* frames read at a time: a moment's hold on the takes */

static const char *const *keys;
static float (*clampv)(int id, float v);

void sess_setup(const char *const *k, float (*c)(int id, float v)) { keys = k; clampv = c; }

int sess_param(int id)
{
    return id < P_TRACK_N || eng_scene_param(id) || id == P_MASTER || id == P_BEATS || id == P_TEMPO_ON || id == P_TEMPO;
}

int sess_steady(const Engine *e)
{
    for (int k = 0; k < CD_TRACKS; k++)
        if (e->trk[k].rec_state == ST_REC || e->trk[k].overdub || e->trk[k].clear_pending) return 0;
    return !e->busy;
}

int sess_any(const SessSnap *s) { for (int k = 0; k < CD_TRACKS; k++) if (s->len[k] > 1) return 1; return 0; }

void sess_snap(Engine *e, SessSnap *s)
{
    memset(s, 0, sizeof *s);
    for (int k = 0; k < CD_TRACKS; k++) {
        const Track *t = &e->trk[k];
        s->buf[k] = t->buf; s->edit[k] = t->edit; s->wrote[k] = t->wrote; s->len[k] = t->rec_state == ST_REC ? 0 : t->len; s->synced[k] = t->synced;
        s->phase0[k] = t->phase0; s->cyc_rec[k] = t->cyc_rec; s->cycles[k] = t->cycles;
        memcpy(s->t[k], t->p, sizeof s->t[k]);
    }
    memcpy(s->g, e->p, sizeof s->g);
    memcpy(s->scene, e->scene, sizeof s->scene);
    s->scene_cur = e->scene_cur; s->cyc = e->tr.cyc;
}

static void sync_dir(const char *dir)
{
    int fd = open(dir, O_RDONLY | O_DIRECTORY);
    if (fd >= 0) { fsync(fd); close(fd); }
}

/* what a session's folder holds: the takes, and the files they were last written to (or read from) */
typedef struct {
    char dir[PATHN], file[CD_TRACKS][48];
    float *buf[CD_TRACKS]; uint32_t edit[CD_TRACKS], wrote[CD_TRACKS]; int len[CD_TRACKS];
    int fades;   /* a loop that has only faded since (Decay) is as good as the same: the autosave's, or it would never rest */
} Held;
static Held held = { .fades = 1 };   /* the autosave's: only its thread uses it */
static Held named;                   /* the session last saved or opened by name: only the UI thread's */

/* the file in h's folder that is track k's take as it is now (on this track or, swapped since, another), whole; or NULL */
static const char *held_file(const Held *h, const SessSnap *s, int k)
{
    for (int j = 0; j < CD_TRACKS; j++) {
        if (!h->file[j][0] || h->buf[j] != s->buf[k] || h->edit[j] != s->edit[k] || h->len[j] != s->len[k]) continue;
        if (!h->fades && h->wrote[j] != s->wrote[k]) continue;
        char p[PATHN + 100]; struct stat st;
        snprintf(p, sizeof p, "%s/%s", h->dir, h->file[j]);
        if (!stat(p, &st) && st.st_size == 44 + (off_t)s->len[k] * 8) return h->file[j];
    }
    return NULL;
}

static void hold(Held *h, const SessSnap *s, char (*file)[48])
{
    memcpy(h->file, file, sizeof h->file);
    memcpy(h->buf, s->buf, sizeof h->buf); memcpy(h->edit, s->edit, sizeof h->edit);
    memcpy(h->wrote, s->wrote, sizeof h->wrote); memcpy(h->len, s->len, sizeof h->len);
}

/* h is about dir from now on: what it knew of another folder goes */
static void hold_dir(Held *h, const char *dir)
{
    if (!strcmp(h->dir, dir)) return;
    memset(h->file, 0, sizeof h->file);
    snprintf(h->dir, sizeof h->dir, "%s", dir);
}

static int write_take(Engine *e, const SessSnap *s, int k, const char *path, int gentle)
{
    float *b = malloc(sizeof(float) * 2 * CHUNK);
    if (!b) return ENOMEM;
    errno = 0;
    WavOut *w = wav_open(path, CD_SR, 32);
    int r = w ? 0 : errno ? errno : EIO;
    if (w) wav_raw(w);
    for (int at = 0; !r && at < s->len[k]; at += CHUNK) {
        int n = s->len[k] - at < CHUNK ? s->len[k] - at : CHUNK;
        const Track *t = &e->trk[k];
        pthread_mutex_lock(&e->buf_mx);
        if (t->buf != s->buf[k] || t->edit != s->edit[k]) r = -1;
        else memcpy(b, t->buf + 2 * (size_t)at, sizeof(float) * 2 * (size_t)n);
        pthread_mutex_unlock(&e->buf_mx);
        if (!r && wav_append(w, b, n)) r = errno ? errno : EIO;
        if (gentle) usleep(2000);
    }
    /* changed while the last of it was read? */
    if (!r && e->trk[k].edit != s->edit[k]) r = -1;
    if (w && wav_close(w, !r) && !r) r = errno ? errno : EIO;
    free(b);
    return r;
}

/* the WAVs of a session's folder that session.txt doesn't name (keep: the names it does; NULL: none) */
static void sweep(const char *dir, char (*keep)[48])
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *f;
    while ((f = readdir(d))) {
        int k, n, end = 0, used = 0;
        if (sscanf(f->d_name, "take%d_%d.wav%n", &k, &n, &end) != 2 || !end) continue;
        if (f->d_name[end] && strcmp(f->d_name + end, ".part")) continue;
        for (int i = 0; keep && i < CD_TRACKS; i++) used |= !strcmp(keep[i], f->d_name);
        if (used) continue;
        char p[PATHN + 300]; snprintf(p, sizeof p, "%s/%s", dir, f->d_name);
        unlink(p);
    }
    closedir(d);
}

static void put_params(FILE *f, const char *pre, const float *t, const float *g, int scene)
{
    for (int id = 0; id < P_COUNT; id++) {
        if ((id < P_TRACK_N ? !t : !g) || !(scene ? eng_scene_param(id) : sess_param(id))) continue;
        fprintf(f, "%s%s=%.9g\n", pre, keys[id], id < P_TRACK_N ? t[id] : g[id]);
    }
}

/* gentle: a pause between blocks. h: what dir holds already. takes: how many were written */
static int write_to(Engine *e, const SessSnap *s, const char *dir, int gentle, Held *h, int *takes)
{
    hold_dir(h, dir);
    *takes = 0;
    char p[PATHN + 100], q[PATHN + 100], file[CD_TRACKS][48] = { "" };
    if (mkdir(dir, 0775) && errno != EEXIST) return errno;
    int r = 0, made[CD_TRACKS] = { 0 };
    for (int k = 0; k < CD_TRACKS && !r; k++) {
        if (s->len[k] < 2) continue;
        const char *there = held_file(h, s, k);
        if (there) { memcpy(file[k], there, sizeof file[k]); continue; }
        struct stat st; int n = 1;
        do { snprintf(file[k], sizeof file[k], "take%d_%d.wav", k + 1, n++); snprintf(p, sizeof p, "%s/%s", dir, file[k]); }
        while (!stat(p, &st) && n < 100000);
        r = write_take(e, s, k, p, gentle);
        made[k] = !r; *takes += !r;
    }
    if (!r) {
        snprintf(p, sizeof p, "%s/session.txt.part", dir); snprintf(q, sizeof q, "%s/session.txt", dir);
        FILE *f = fopen(p, "w");
        if (!f) r = errno;
        else {
            fprintf(f, "# A Conduit session: opened from FILES\nsession=1\nbar=%.9g\nscene=%d\n", s->cyc, s->scene_cur);
            put_params(f, "", NULL, s->g, 0);
            for (int k = 0; k < CD_TRACKS; k++) {
                char pre[32]; snprintf(pre, sizeof pre, "t%d_", k + 1);
                if (file[k][0])
                    fprintf(f, "%sfile=%s\n%sframes=%d\n%ssynced=%d\n%sphase=%.17g\n%sbar=%.17g\n%sbars=%.17g\n", pre, file[k], pre, s->len[k],
                            pre, s->synced[k], pre, s->phase0[k], pre, s->cyc_rec[k], pre, s->cycles[k]);
                put_params(f, pre, s->t[k], NULL, 0);
            }
            for (int i = 0; i < CD_SCENES; i++) {
                if (!s->scene[i].used) continue;
                char pre[32]; snprintf(pre, sizeof pre, "s%d_", i + 1);
                put_params(f, pre, NULL, s->scene[i].g, 1);
                for (int k = 0; k < CD_TRACKS; k++) { snprintf(pre, sizeof pre, "s%d_t%d_", i + 1, k + 1); put_params(f, pre, s->scene[i].t[k], NULL, 1); }
            }
            fprintf(f, "end=1\n");
            int bad = fflush(f) || ferror(f) || fsync(fileno(f));
            if (fclose(f) || bad) r = errno ? errno : EIO;
            if (!r && rename(p, q)) r = errno;
            if (r) unlink(p);
        }
    }
    if (r) {
        /* only what this try wrote goes: the session that was there stays as it was */
        for (int k = 0; k < CD_TRACKS; k++) if (made[k]) { snprintf(p, sizeof p, "%s/%s", dir, file[k]); unlink(p); }
        rmdir(dir);   /* (when it's empty) */
        return r;
    }
    sync_dir(dir);
    sweep(dir, file);
    hold(h, s, file);
    return 0;
}

int sess_write(Engine *e, const SessSnap *s, const char *dir, int *takes) { int n; return write_to(e, s, dir, 0, &named, takes ? takes : &n); }

static int key_id(const char *k, int track)
{
    for (int id = track ? 0 : P_TRACK_N; id < (track ? P_TRACK_N : P_COUNT); id++) if (!strcmp(k, keys[id])) return id;
    return -1;
}

void sess_drop(SessLoad *l) { for (int k = 0; k < CD_TRACKS; k++) eng_take_drop(&l->k[k]); }

long sess_room_kb = -1;

/* the memory free for takes, in kB, less some for everything else; -1: not known */
static long room_kb(void)
{
    long kb = sess_room_kb; char line[128];
    FILE *f = kb < 0 ? fopen("/proc/meminfo", "r") : NULL;
    while (f && kb < 0 && fgets(line, sizeof line, f)) if (sscanf(line, "MemAvailable: %ld", &kb) != 1) kb = -1;
    if (f) fclose(f);
    return kb < 0 ? -1 : kb > 65536 ? kb - 65536 : 0;
}

int sess_read(Engine *e, const char *dir, SessLoad *l)
{
    memset(l, 0, sizeof *l);
    l->scene_cur = -1;
    float def[P_TRACK_N]; eng_default_track(def);
    memcpy(l->g, e->p, sizeof l->g);
    for (int k = 0; k < CD_TRACKS; k++) memcpy(l->t[k], def, sizeof def);
    for (int i = 0; i < CD_SCENES; i++) { memcpy(l->scene[i].g, e->p, sizeof l->g); for (int k = 0; k < CD_TRACKS; k++) memcpy(l->scene[i].t[k], def, sizeof def); }
    /* one from before the effects had a move has none */
    float gdef[P_COUNT]; eng_default_params(gdef);
    for (int id = P_FMV_TO; id <= P_FMV_DEPTH; id++) {
        l->g[id] = gdef[id]; l->seen[id] = 1;
        for (int i = 0; i < CD_SCENES; i++) l->scene[i].g[id] = gdef[id];
    }
    char p[PATHN + 100], line[256], file[CD_TRACKS][48] = { "" };
    int frames[CD_TRACKS] = { 0 }, ours = 0, whole = 0;
    double ph[CD_TRACKS] = { 0 }, cr[CD_TRACKS] = { 0 }, cy[CD_TRACKS] = { 0 }; int syn[CD_TRACKS] = { 0 };
    snprintf(p, sizeof p, "%s/session.txt", dir);
    FILE *f = fopen(p, "r");
    if (!f) return errno;
    while (fgets(line, sizeof line, f)) {
        char *v = strchr(line, '='), *k = line;
        if (!v || *k == '#') continue;
        *v++ = 0; v[strcspn(v, "\r\n")] = 0;
        double d = atof(v);
        /* a number, not nan or inf (-ffast-math takes them for impossible) */
        if (strcmp(k + (strlen(k) > 4 ? strlen(k) - 4 : 0), "file") && (!isdigit((unsigned char)v[strspn(v, "+-.")]) || !(d > -1e12 && d < 1e12))) continue;
        if (!strcmp(k, "session")) { ours = d >= 1; continue; }
        if (!strcmp(k, "end")) { whole = 1; continue; }
        if (!strcmp(k, "bar")) { l->cyc = d > 0 && d < 1e9 ? d : 0; continue; }
        if (!strcmp(k, "scene")) { l->scene_cur = d >= 0 && d < CD_SCENES ? (int)d : -1; continue; }
        Scene *sc = NULL; float *tp = NULL; int t = -1;
        if (k[0] == 's' && k[1] >= '1' && k[1] <= '0' + CD_SCENES && k[2] == '_') { sc = &l->scene[k[1] - '1']; sc->used = 1; k += 3; }
        if (k[0] == 't' && k[1] >= '1' && k[1] <= '0' + CD_TRACKS && k[2] == '_') { t = k[1] - '1'; k += 3; tp = sc ? sc->t[t] : l->t[t]; }
        if (t >= 0 && !sc) {
            if (!strcmp(k, "file")) {
                int a, b, end = 0;   /* one of our own names, nothing else */
                if (sscanf(v, "take%d_%d.wav%n", &a, &b, &end) == 2 && end && !v[end] && end < 48) memcpy(file[t], v, (size_t)end + 1);
                continue;
            }
            if (!strcmp(k, "frames")) { frames[t] = d > 0 && d < 1e9 ? (int)d : 0; continue; }
            if (!strcmp(k, "synced")) { syn[t] = d > 0.5; continue; }
            if (!strcmp(k, "phase")) { ph[t] = d; continue; }
            if (!strcmp(k, "bar")) { cr[t] = d; continue; }
            if (!strcmp(k, "bars")) { cy[t] = d; continue; }
        }
        int id = key_id(k, t >= 0);
        if (id < 0 || !(sc ? eng_scene_param(id) : sess_param(id))) continue;
        float x = clampv ? clampv(id, (float)d) : (float)d;
        if (tp) tp[id] = x;
        else if (sc) sc->g[id] = x;
        else { l->g[id] = x; l->seen[id] = 1; }
    }
    fclose(f);
    if (!ours || !whole) return EINVAL;
    /* the loops there now stay until the new ones are all read: is there room for both? (the system would sooner
     * close Conduit than say no) */
    long need = 0, room = room_kb();
    for (int k = 0; k < CD_TRACKS; k++) if (file[k][0]) need += (frames[k] < e->trk[k].cap ? frames[k] : e->trk[k].cap) / 128;
    if (room >= 0 && need > room) return ENOMEM;
    snprintf(l->dir, sizeof l->dir, "%s", dir);
    for (int k = 0; k < CD_TRACKS; k++) {
        if (!file[k][0]) continue;
        snprintf(p, sizeof p, "%s/%s", dir, file[k]);
        Take *t = &l->k[k];
        if (!eng_take_new(e, t)) { sess_drop(l); return ENOMEM; }
        int n = t->len = wav_into(p, CD_SR, t->buf, e->trk[k].cap);
        if (n < 2 || (n != frames[k] && !(n == e->trk[k].cap && frames[k] > n))) { sess_drop(l); return access(p, R_OK) ? ENOENT : EIO; }
        if (n == frames[k]) memcpy(l->file[k], file[k], sizeof l->file[k]);
        t->synced = syn[k] && cr[k] > 1 && cy[k] > 0;
        if (t->synced) { t->phase0 = ph[k]; t->cyc_rec = cr[k]; t->cycles = cy[k]; }
        t->ls = l->t[k][P_LOOP_START]; t->le = l->t[k][P_LOOP_END];
        if (!(t->le > t->ls)) { t->ls = 0; t->le = 1; }
        t->has_p = 1; memcpy(t->p, l->t[k], sizeof t->p); t->playing = 0;
        l->has[k] = 1; l->tracks++;
    }
    return 0;
}

void sess_put(Engine *e, SessLoad *l)
{
    for (int k = 0; k < CD_TRACKS; k++) {
        eng_clear(e, k);
        if (l->has[k]) eng_take_put(e, k, &l->k[k]);
        else memcpy(e->trk[k].p, l->t[k], sizeof e->trk[k].p);
        eng_forget(e, k);
    }
    for (int id = P_TRACK_N; id < P_COUNT; id++) if (l->seen[id]) e->p[id] = l->g[id];
    memcpy(e->scene, l->scene, sizeof e->scene);
    e->scene_cur = l->scene_cur; e->scene_req = -1; e->glide.on = 0;
    eng_set_bar(e, l->cyc);
    /* its folder holds these takes: saving it again needn't write them */
    SessSnap s; sess_snap(e, &s);
    hold_dir(&named, l->dir); hold(&named, &s, l->file);
}

static int newer(const void *a, const void *b)
{
    const SessInfo *x = a, *y = b;
    return x->mtime < y->mtime ? 1 : x->mtime > y->mtime ? -1 : strcmp(x->name, y->name);
}

int sess_list(const char *root, SessInfo *out, int max)
{
    DIR *d = opendir(root);
    if (!d) return 0;
    struct dirent *f; int n = 0;
    while (n < max && (f = readdir(d))) {
        if (f->d_name[0] == '.' || strlen(f->d_name) >= sizeof out->name) continue;
        char p[PATHN + 300]; struct stat st;
        snprintf(p, sizeof p, "%s/%s/session.txt", root, f->d_name);
        FILE *s = stat(p, &st) ? NULL : fopen(p, "r");
        if (!s) continue;
        SessInfo *o = &out[n++]; memset(o, 0, sizeof *o);
        memcpy(o->name, f->d_name, strlen(f->d_name) + 1); o->mtime = st.st_mtime;
        /* how many tracks: they come before the scenes, which are most of the file */
        char line[256]; int k, fr;
        while (fgets(line, sizeof line, s) && !(line[0] == 's' && isdigit((unsigned char)line[1])))
            if (line[0] == 't' && sscanf(line, "t%d_frames=%d", &k, &fr) == 2) o->tracks++;
        fclose(s);
    }
    closedir(d);
    qsort(out, (size_t)n, sizeof *out, newer);
    return n;
}

int sess_delete(const char *dir)
{
    char p[PATHN + 100];
    snprintf(p, sizeof p, "%s/session.txt", dir);
    if (unlink(p) && errno != ENOENT) return errno;
    snprintf(p, sizeof p, "%s/session.txt.part", dir); unlink(p);
    sweep(dir, NULL);
    return rmdir(dir) ? errno : 0;   /* (anything else in there stays, and its folder) */
}

/* ------------------------------------------------------------ the autosave */

static struct {
    pthread_t th; pthread_mutex_t mx; pthread_cond_t cv;
    Engine *e; char dir[PATHN];
    SessSnap job, done;         /* being written; the last one written */
    int on, busy, quit, fresh, err, wrote; float secs;
} A = { .mx = PTHREAD_MUTEX_INITIALIZER, .cv = PTHREAD_COND_INITIALIZER };

static void *auto_thread(void *u)
{
    (void)u;
    pthread_mutex_lock(&A.mx);
    for (;;) {
        while (!A.busy && !A.quit) pthread_cond_wait(&A.cv, &A.mx);
        if (!A.busy) break;
        int hurry = A.quit;
        pthread_mutex_unlock(&A.mx);
        double t0 = eng_clock();
        int n, r = write_to(A.e, &A.job, A.dir, !hurry, &held, &n);
        float took = (float)(eng_clock() - t0);
        pthread_mutex_lock(&A.mx);
        A.err = r; A.secs = took;
        if (!r) { A.done = A.job; A.wrote = 1; }
        A.busy = 0; A.fresh = 1;
        pthread_cond_broadcast(&A.cv);
    }
    pthread_mutex_unlock(&A.mx);
    return NULL;
}

int sess_auto_begin(Engine *e, const char *root)
{
    char from[PATHN], to[PATHN], p[PATHN + 100];
    snprintf(from, sizeof from, "%s/" SESS_AUTO, root); snprintf(to, sizeof to, "%s/" SESS_LAST, root);
    snprintf(p, sizeof p, "%s/session.txt", from);
    int had = 0;
    if (!access(p, F_OK)) {
        if (sess_delete(to) && !access(to, F_OK)) {   /* something else in there: that folder is moved aside */
            snprintf(p, sizeof p, "%s-%ld", to, (long)time(NULL)); rename(to, p);
        }
        had = !rename(from, to); sync_dir(root);
    }
    held.dir[0] = 0;
    A.e = e; snprintf(A.dir, sizeof A.dir, "%s", from);
    A.quit = A.busy = A.fresh = A.wrote = 0;
    A.on = !pthread_create(&A.th, NULL, auto_thread, NULL);
    return had;
}

/* the settings and takes a session holds: the same as the last written */
static int same_as(const Engine *e, const SessSnap *s)
{
    for (int k = 0; k < CD_TRACKS; k++) {
        const Track *t = &e->trk[k];
        if (t->edit != s->edit[k] || t->len != s->len[k] || memcmp(t->p, s->t[k], sizeof s->t[k])) return 0;
    }
    for (int id = P_TRACK_N; id < P_COUNT; id++) if (sess_param(id) && e->p[id] != s->g[id]) return 0;
    return e->scene_cur == s->scene_cur && !memcmp(e->scene, s->scene, sizeof s->scene);
}

int sess_auto_due(const Engine *e)
{
    if (!A.on) return 0;
    pthread_mutex_lock(&A.mx);
    int r = !A.busy && !(A.wrote && same_as(e, &A.done));
    pthread_mutex_unlock(&A.mx);
    return r;
}

void sess_auto_same(const SessSnap *s)
{
    pthread_mutex_lock(&A.mx);
    A.done = *s; A.wrote = 1;
    pthread_mutex_unlock(&A.mx);
}

void sess_auto_save(const SessSnap *s)
{
    if (!A.on) return;
    pthread_mutex_lock(&A.mx);
    if (!A.busy) { A.job = *s; A.busy = 1; pthread_cond_broadcast(&A.cv); }
    pthread_mutex_unlock(&A.mx);
}

int sess_auto_result(int *err, float *secs)
{
    pthread_mutex_lock(&A.mx);
    int r = A.fresh; A.fresh = 0; *err = A.err; *secs = A.secs;
    pthread_mutex_unlock(&A.mx);
    return r;
}

void sess_auto_end(const SessSnap *s)
{
    if (!A.on) return;
    pthread_mutex_lock(&A.mx);
    while (A.busy) pthread_cond_wait(&A.cv, &A.mx);
    A.quit = 1;
    if (s && !(A.wrote && same_as(A.e, &A.done))) { A.job = *s; A.busy = 1; }
    pthread_cond_broadcast(&A.cv);
    pthread_mutex_unlock(&A.mx);
    pthread_join(A.th, NULL);
    A.on = 0;
}
