/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * The sound in and out: the routing, brickio's callback, the old SDL path, devices.
 */
#include "app.h"

/* ------------------------------------------------------------- audio */

/* the engine is changed from the main thread only with the audio stopped for a moment: SDL's device
 * lock, or with brickio (its own audio threads) this mutex, which its process callback holds */
static pthread_mutex_t bio_mx = PTHREAD_MUTEX_INITIALIZER;
void aud_lock(void) { if (G.bio) pthread_mutex_lock(&bio_mx); else if (G.out_dev) SDL_LockAudioDevice(G.out_dev); }
void aud_unlock(void) { if (G.bio) pthread_mutex_unlock(&bio_mx); else if (G.out_dev) SDL_UnlockAudioDevice(G.out_dev); }

/* The routing (route.h, brickio's routing page). The main thread changes it (the page, the IO tab's ROUTING row,
 * the pop-up's) and publishes it (route_box); the audio thread follows it with a 10 ms dip around a change and
 * resolves it each call for the interface of the moment. The pop-up's pairs go over as two atomics */
static int rt_in_pair, rt_out_pair;     /* (__atomic) UaStatus in_pair / out_pair */
int rt_live;                     /* (__atomic) what the audio thread routes, for the self-test: track 1's
                                         * OUT, + 256 tracks out, + 512 the mix out, + 1024 per-track inputs */
char routing_path[600];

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
void route_channels(UarChannels *c, void *ud)
{
    (void)ud;
    if (!G.bio) { *c = (UarChannels){ 2, 2, 0, 0 }; return; }
    UaStatus a; ua_status(&a);
    *c = (UarChannels){ a.in_ch, a.out_ch, a.in_pair, a.out_pair };
}
/* routing.txt beside conduit.cfg; without one, the old multichannel settings of conduit.cfg, once */
void route_load(void)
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
void bio_route(void)
{
    UaStatus a; ua_status(&a);
    __atomic_store_n(&rt_in_pair, a.in_pair, __ATOMIC_RELAXED);
    __atomic_store_n(&rt_out_pair, a.out_pair, __ATOMIC_RELAXED);
}

/* the audio pop-up's one row of Conduit's own: ROUTING, the routing page's preset (left / right step them, A opens
 * the page) */
const UapRow POP_ROWS[] = { { "ROUTING", uar_row_value, uar_row_adjust, uar_row_press, &route_page, 0 } };

#define BIO_MAXFR 4096   /* brickio's most frames a call */
static float bio_mix[BIO_MAXFR * 2], bio_trk[BIO_MAXFR * 2 * CD_TRACKS], bio_lanes[BIO_MAXFR * CD_LANES];

/* brickio's audio thread: every channel in (when there is input) and out, at 48 kHz, in one call
 * (UaConfig.process_mc). The input, routed into the engine's lanes, goes through its own FIFO, as from
 * SDL's capture callback; the mix (and the tracks, multichannel) are routed into the output's channels.
 * in_ch and out_ch can change with each call (a hot-plug): the routing reads them each time */
void bio_process_mc(const float *in, int in_ch, float *out, int out_ch, int frames, int have_input, void *ud)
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
    perf_audio_gain(g0, g1, frames);
    perf_audio_output(bio_mix, frames);
    perf_audio_end(t0);
}

void bio_opened(int frames, const char *device)
{
    G.out_block = frames;
    perf_audio_open(0, CD_SR, frames, 2, device);
}

/* each frame: what brickio has open, for the screen and the log; its notes as toasts; a latency
 * test's result */
void bio_tick(void)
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

int open_output(void)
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

void open_input(int announce)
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
void cycle_device(int capture, int dir)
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
