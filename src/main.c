/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Conduit — four-track USB audio looper / sampler for TrimUI Brick & Brick Pro.
 * SDL2 only (audio, video, input); built for MustardOS.
 */
#include "app.h"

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
    draw_loading();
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
