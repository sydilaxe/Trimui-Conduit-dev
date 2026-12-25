/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * The self-test (make test-e2e) and the manual's pictures and lists (make manual); tick_ui, one turn of the app.
 */
#include "app.h"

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

void tick_ui(void)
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
int selftest(const char *shot_dir)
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

int manual_shots(const char *dir)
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
