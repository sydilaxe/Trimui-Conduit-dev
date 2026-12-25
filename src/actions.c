/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * What a control does: saving, naming, takes, scenes, sessions, the X/Y mix, the loop window.
 */
#include "app.h"

/* ----------------------------------------------------------- actions */

static void begin_busy(void) { for (int k = 0; k < CD_TRACKS; k++) trk(k)->overdub = 0; G.eng.busy = 1; SDL_Delay(25); }
static void end_busy(void) { G.eng.busy = 0; }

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

void describe_len(char *o, size_t sz, int frames, double cyc)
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
int save_all(void)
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
int save_track(int k)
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
void name_open(void)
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
void name_button(int a)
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

void resample(int k)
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

void load_file(int i)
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

void play_all(void)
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

void do_undo(int k)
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

void do_swap(int k, int dir)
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

void capture_tick(void)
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

void scene_recall(int i)
{
    if (!eng_scene_recall(&G.eng, i)) toast(1, "Scene %d is empty (MIX page: X keeps the mix there)", i + 1);
    else {
        char over[40] = ""; int g = (int)G.eng.p[P_SCENE_GLIDE];
        if (g) snprintf(over, sizeof over, ", o%s", L_GLIDE[g] + 1);
        toast(0, "Scene %d%s%s", i + 1, G.eng.p[P_SCENE_WHEN] < 0.5f && G.eng.tr.running ? " on the next bar" : "", over);
    }
}

void scene_store(int i)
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
void sess_dir(char *o, size_t n, const char *name) { snprintf(o, n, "%s/%s", sess_root(), name); }
int sess_there(const char *name)
{
    char d[700], p[720]; sess_dir(d, sizeof d, name); snprintf(p, sizeof p, "%s/session.txt", d);
    return !access(p, F_OK);
}
static int sess_own(const char *name) { return !strcmp(name, SESS_AUTO) || !strcmp(name, SESS_LAST); }   /* the autosave's */

int any_take(void) { for (int k = 0; k < CD_TRACKS; k++) if (trk(k)->len > 1) return 1; return 0; }

void session_ask(void)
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

int session_open(const char *name)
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
void auto_tick(void)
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
void auto_close(void)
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

void xy_apply(void)
{
    float g[CD_TRACKS];
    xy_gains(G.xy_px, G.xy_py, g);
    for (int k = 0; k < CD_TRACKS; k++) trk(k)->xy = G.xy_on ? g[k] : 1.f;
}

void xy_toggle(void)
{
    G.xy_on = !G.xy_on;
    if (G.xy_on && G.bend_on) { trk(G.bend_trk)->bend = 0.f; G.bend_on = 0; }
    for (int i = 0; i < 4; i++) G.flick[i] = 1;   /* a stick held over doesn't flick when it's switched off */
    xy_apply();
    toast(0, G.xy_on ? "Sticks: X/Y mix (1 2 / 3 4 in the corners; SELECT+left centres it)"
                     : "Sticks: window and bend (X/Y mix off, every track back to its volume)");
}

void xy_centre(void)
{
    G.xy_x = G.xy_y = 0.f;
    if (!G.xy_on) { toast(0, "X/Y mix centred (SELECT+right switches it on)"); return; }
    toast(0, "X/Y mix centred");
}

void do_action(int act, int k)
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

void win_set(Track *t, float s, float z)
{
    float zmin = t->len > 0 ? fmaxf(1.f / 256, (float)(CD_SR / 50) / t->len) : 1.f / 256;
    if (z < zmin) z = zmin;
    if (z > 1) z = 1;
    if (s < 0) s = 0;
    if (s > 1 - z) s = 1 - z;
    t->p[P_LOOP_START] = s; t->p[P_LOOP_END] = s + z;
}

void live_set(int what, int k, float v)   /* v 0..1 (bend: 0.5 = none) */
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
void set_param(int id, int k, float v)
{
    float *p = id < P_TRACK_N ? trk(k)->p : G.eng.p;
    v = clamp_param(id, v);
    if (id == P_TEMPO_ON && v > 0.5f) { tempo_on(); return; }   /* it takes over the loops' own tempo */
    if (id == P_LOOP_START && v > p[P_LOOP_END] - 0.001f) v = p[P_LOOP_END] - 0.001f;
    if (id == P_LOOP_END && v < p[P_LOOP_START] + 0.001f) v = p[P_LOOP_START] + 0.001f;
    p[id] = v < PD[id].min ? PD[id].min : v;
    eng_later_drop(&G.eng, k, id);   /* by hand now: not again on the bar */
}
