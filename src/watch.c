/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * The log's lines about what is playing and changing.
 */
#include "app.h"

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

void log_watch(void)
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
int wifi_leads(void) { SyncStatus w = ws_status(); return w.leading && w.peers > 0; }

/* with each STAT line: the engine's side */
void log_engine(void)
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
