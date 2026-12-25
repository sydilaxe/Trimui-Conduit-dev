/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * The frame: the update prompt, the lists, the header, footer and toast, and draw().
 */
#include "app.h"
#include "font_data.h"   /* FONT_CW, FONT_CH */

/* ------------------------------------------------------- self-update */

/* a few seconds after starting (so Wi-Fi is up), then every minute until GitHub has answered, five tries */
void update_watch(Uint32 now)
{
    const UpdateStatus *u = update_status();
    static int logged;
    if ((u->state == UP_CURRENT || u->state == UP_AVAILABLE) && !logged) {
        logged = 1;
        fprintf(stderr, "[conduit] update: the latest release is v%s, this is v" CONDUIT_VERSION "\n", u->latest);
    }
    if (G.upd_auto && (u->state == UP_IDLE || u->state == UP_CHECK_FAILED) && G.upd_tries < 5 &&
        (Sint32)(now - G.upd_next) >= 0) {
        if (u->state == UP_CHECK_FAILED) fprintf(stderr, "[conduit] %s\n", u->err);
        G.upd_tries++;
        G.upd_next = now + 60000;
        update_check_start();
    }
    if (u->state == UP_AVAILABLE && !G.upd_asked) G.upd_asked = G.upd_open = 1;
    /* the check has answered (or won't be made, or gave up), and no prompt is up: brickio's audio mode
     * turns Wi-Fi off from here, for steadier audio (CONDUIT_WIFI=1 keeps it on). The prompt is only
     * offered at the start, while Wi-Fi is still on */
    static int wifi_handed, wifi_off;
    if (!wifi_handed && (!G.upd_auto || u->state == UP_CURRENT || (u->state == UP_CHECK_FAILED && G.upd_tries >= 5) ||
                         (u->state == UP_AVAILABLE && !G.upd_open))) {
        wifi_handed = 1;
    }
    /* (and Wi-Fi sync needs it, on again if it was off) */
    ws_mode((int)G.eng.p[P_WIFI]);
    if (wifi_off != (wifi_handed && G.eng.p[P_WIFI] < 0.5f)) ua_wifi(!(wifi_off = !wifi_off));
    if (u->state == UP_INSTALLED && !G.relaunch_at) {
        fprintf(stderr, "[conduit] update: v%s installed, relaunching\n", u->latest);
        G.relaunch_at = now + 1200; /* long enough to read "restarting" */
        if (!G.relaunch_at) G.relaunch_at = 1;
    }
    if (G.relaunch_at && (Sint32)(now - G.relaunch_at) >= 0) { G.running = 0; G.quit_why = "closing to start the updated version"; }
}

/* A updates (or tries again), B or MENU closes the prompt */
void update_input(int a)
{
    const UpdateStatus *u = update_status();
    if (u->state == UP_INSTALLING || u->state == UP_INSTALLED) return;
    if (a == A_A && (u->state == UP_AVAILABLE || u->state == UP_FAILED)) { update_install_start("."); return; }
    if (a == A_B || a == A_MENU) {
        G.upd_open = 0;
        if (u->state == UP_AVAILABLE) toast(0, "v%s will be offered again next time", u->latest);
    }
}

static void text_c(int y, Uint32 c, float sc, const char *s)
{
    text((SW - (int)(strlen(s) * FONT_CW * sc)) / 2, y, c, sc, s);
}

static void pop_fill(int x, int y, int w, int h, unsigned rgb, void *ud) { (void)ud; fill(x, y, w, h, rgb, 255); }
static void pop_text(int x, int y, const char *t, unsigned rgb, void *ud) { (void)ud; text(x, y, rgb, 1.f, t); }

static void draw_update(void)
{
    if (!G.upd_open) return;
    const UpdateStatus *u = update_status();
    int st = u->state, w = 720, h = 330, x = (SW - w) / 2, y = 190;
    char b[200];
    fill(0, 0, SW, SH, 0x000000, 150);
    fill(x, y, w, h, C_PANEL, 255);
    fill(x, y, w, 4, C_ACCENT, 255);
    snprintf(b, sizeof b, "Conduit v%s is out", u->latest);
    text_c(y + 30, C_ACCENT, 1.5f, b);
    text_c(y + 84, C_DIM, 0.9f, "this is v" CONDUIT_VERSION);
    if (st == UP_INSTALLING || st == UP_INSTALLED) {
        int bw = 520, bx = (SW - bw) / 2, p = st == UP_INSTALLED ? 100 : u->progress;
        p = p < 0 ? 0 : p > 100 ? 100 : p;
        fill(bx, y + 150, bw, 24, C_BG, 255);
        fill(bx + 3, y + 153, (bw - 6) * p / 100, 18, C_ACCENT, 255);
        if (st == UP_INSTALLED) snprintf(b, sizeof b, "updated - restarting...");
        else snprintf(b, sizeof b, "downloading... %d%%", p);
        text_c(y + 196, C_TEXT, 1.f, b);
        return;
    }
    if (st == UP_FAILED) {
        char e[70]; fit(e, sizeof e, u->err, 60);
        text_c(y + 146, C_REC, 1.f, e);
        text_c(y + 186, C_DIM, 0.9f, "nothing was changed");
        text_c(y + h - 60, C_TEXT, 1.f, "A try again    B close");
        return;
    }
    text_c(y + 146, C_TEXT, 1.f, "Download it and restart?");
    text_c(y + 186, C_DIM, 0.9f, "your recordings and settings stay as they are");
    text_c(y + h - 60, C_TEXT, 1.f, "A update and restart    B not now");
}

/* the list pages: every MIDI target and what it's mapped to; saving, the sessions and the recordings */
static void draw_list(int lx, int lw)
{
    int n = row_count(G.page), rh = LIST_RH, vis = LIST_ROWS;
    /* titled like the other pages' columns, in cells */
    int hy = PAGE_Y + 2;
    if (G.page == PG_MIDI) { stamp(lx + 2, hy, 0.95f, 2, "CONTROL"); stamp(lx + 586, hy, 0.95f, 2, "MIDI"); }
    else {
        char t[600], tf[90]; snprintf(t, sizeof t, "SAVE  /  RECORDINGS  in %s", G.rec_dir); fit(tf, sizeof tf, t, 66);
        stamp(lx + 2, hy, 0.95f, 1, tf); stamp(lx + lw - 2 - stamp_w("SIZE", 0.95f, 2), hy, 0.95f, 2, "SIZE");
    }
    if (G.sel_row[G.page] >= G.scroll[G.page] + vis) G.scroll[G.page] = G.sel_row[G.page] - vis + 1;
    int sc0 = G.scroll[G.page];
    if (G.page == PG_FILES && !G.nfiles && sc0 + vis > FILE_ACT)
        textf(lx + 16, LIST_Y + (FILE_ACT - sc0) * rh + 6, INK, 1.f, "No recordings yet in %s", G.rec_dir);
    for (int k = 0; k < vis && sc0 + k < n; k++) {
        int i = sc0 + k, y = LIST_Y + k * rh, ty = y + 6, on = i == G.sel_row[G.page];
        well(lx, y, lw - 6, rh - 6, on ? C_PANEL2 : C_PANEL); if (on) fill(lx, y, 4, rh - 6, C_ACCENT, 255);
        char v[300], nm[120];
        if (G.page == PG_MIDI) {
            text(lx + 16, ty, on ? C_TEXT : C_DIM, 1.f, G.tg[i].name);
            if (G.learn == i) snprintf(v, sizeof v, "%s", (SDL_GetTicks() / 400) & 1 ? "move a control..." : "");
            else bind_str(&G.bind[i], v, sizeof v);
            text(lx + 584, ty, G.learn == i ? C_ACCENT : G.bind[i].type ? (on ? C_ACCENT : C_TEXT) : C_DIM, 1.f, v);
            continue;
        }
        Uint32 c = C_TEXT;
        if (i < FILE_FIX) {
            /* saving, from here as with SELECT + START / SELECT + A */
            if (i == 0) snprintf(nm, sizeof nm, "Save the mix + every track");
            else if (i == 1) snprintf(nm, sizeof nm, "Save track %d (its window)", G.sel + 1);
            else snprintf(nm, sizeof nm, "Save the session (loops, mix, scenes)");
            snprintf(v, sizeof v, "%s", i == 0 ? "A  (or SELECT+START)" : i == 1 ? "A  (or SELECT+A)" : "A");
        } else if (i < FILE_ACT) {
            const SessInfo *si = &G.sess[i - FILE_FIX];
            char when[32]; struct tm tmv; localtime_r(&si->mtime, &tmv); strftime(when, sizeof when, "%d %b %H:%M", &tmv);
            snprintf(nm, sizeof nm, "Session %s%s", si->name, !strcmp(si->name, SESS_AUTO) ? "  (kept as you play)" : !strcmp(si->name, SESS_LAST) ? "  (the time before)" : "");
            snprintf(v, sizeof v, "%d track%s  %s", si->tracks, si->tracks == 1 ? "" : "s", when);
            c = C_PLAY;
        } else {
            fit(nm, sizeof nm, G.files[i - FILE_ACT], 60);
            snprintf(v, sizeof v, "%.1f MB", G.fsize[i - FILE_ACT] / 1048576.0);
            c = C_DIM;
        }
        text(lx + 16, ty, !on ? c : i < FILE_ACT ? C_ACCENT : C_TEXT, 1.f, nm);
        text_right(lx + lw - 24, ty, C_DIM, 1.f, v);
    }
    if (n > vis) {
        int th = vis * rh * vis / n;
        fill(lx + lw - 4, LIST_Y + sc0 * (vis * rh - th) / (n - vis), 4, th, C_DIM, 200);
    }
}

/* the settings pop-up: the lanes dimmed under it, a plate of its own, its pages' tabs across the top */
static void draw_pop(void)
{
    int lx = POP_X + 8, lw = POP_W - 16;   /* where the page goes */
    fill(0, PLATE_H_B + 2, SW, SH - PLATE_H_B - 2, 0x000000, 150);
    fill(POP_X + 6, POP_Y + 6, POP_W, POP_H, 0x000000, 160);   /* its shadow */
    if (tex_pop) { SDL_Rect r = { POP_X, POP_Y, POP_W, POP_H }; SDL_RenderCopy(G.ren, tex_pop, NULL, &r); }
    else fill(POP_X, POP_Y, POP_W, POP_H, ALU, 255);
    for (int i = 0; i < PG_N; i++) {
        /* stamped, a lamp beside each: lit on the page you're on */
        char nm[24];
        if (i == PG_TRACK || i == PG_SEQ) snprintf(nm, sizeof nm, "%s %d", PAGE_NAME[i], G.sel + 1);
        else snprintf(nm, sizeof nm, "%s", PAGE_NAME[i]);
        float ts = 0.95f;
        int w = lw / PG_N, tx = lx + i * w + (w - stamp_w(nm, ts, 1) - 18) / 2 + 18;
        lamp(tx - 13, TAB_Y + TAB_H / 2, 4, C_ACCENT, i == G.page);
        stamp(tx, TAB_Y + (TAB_H - (int)(FONT_CH * ts)) / 2, ts, 1, nm);
    }
    fill(lx, TAB_Y + TAB_H + 1, lw, 1, INK, 110); fill(lx, TAB_Y + TAB_H + 2, lw, 1, INK_LIGHT, 150);
    if (grid_page(G.page)) draw_grid(lx, lw, PAGE_Y, POP_Y + POP_H - 6);
    else draw_list(lx, lw);
}

/* the header: on its own plate, CONDUIT and the selected track stamped, its state a lamp */
static void draw_header(void)
{
    Engine *e = &G.eng;
    Uint32 sc; const char *st = track_state(G.sel, &sc);
    stamp(22, 11, 1.25f, 3, "CONDUIT");
    lamp(184, 25, 7, sc, sc != C_DIM);
    char sb[24]; snprintf(sb, sizeof sb, "%d %s", G.sel + 1, st);
    stamp(200, 15, 0.85f, 2, sb);
    /* transport: the beat, and where the bar comes from */
    int beats = (int)e->p[P_BEATS]; if (beats < 1) beats = 1;
    int shown = beats > 8 ? 8 : beats;
    double ph = e->tr.phase;
    int lit = e->tr.running ? (int)((ph - floor(ph)) * beats) : -1;
    for (int b = 0; b < shown; b++)
        lamp(316 + b * 17, 25, 5, b == 0 ? C_ACCENT : C_PLAY, b == lit);
    char tb[64];
    int nfol, lstate; cm_link_status(&nfol, &lstate);
    if (e->tr.following) {
        if (e->tr.bpm > 0) snprintf(tb, sizeof tb, "%s %.1f BPM%s", e->tr.wifi ? "WI-FI" : e->tr.linked ? "LINK" : "MIDI", e->tr.bpm, e->tr.running ? "" : " (stopped)");
        else snprintf(tb, sizeof tb, "MIDI: no clock");
    } else if (e->tr.cyc > 0) snprintf(tb, sizeof tb, "bar %.2f s (first loop)%s", e->tr.cyc / CD_SR,
                                       nfol || wifi_leads() ? "  LEADING" : "");
    else snprintf(tb, sizeof tb, "first loop sets the bar");
    if (!e->tr.following && eng_tempo_bar(e->p) > 0) snprintf(tb, sizeof tb, "%.1f BPM%s", e->p[P_TEMPO], nfol || wifi_leads() ? "  LEADING" : "");
    if (e->scene_req >= 0 || e->scene_cur >= 0) {
        size_t tl = strlen(tb);
        snprintf(tb + tl, sizeof tb - tl, "  SCENE %d%s", (e->scene_req >= 0 ? e->scene_req : e->scene_cur) + 1, e->scene_req >= 0 ? "..." : "");
    }
    tape_l(316 + shown * 17 + 4, 15, e->tr.running ? C_TEXT : C_DIM, 0.75f, tb, 716 - (316 + shown * 17 + 4));
}

/* the meters, thin */
static void draw_meters(void)
{
    Engine *e = &G.eng;
    static const char *const ml[2] = { "IN", "OUT" };
    float pk[2] = { e->in_peak, e->out_peak };
    well(724, 10, 230, 31, C_BG);   /* a window for them */
    for (int m = 0; m < 2; m++) {
        float db = pk[m] > 1e-6f ? 20.f * log10f(pk[m]) : -90.f;
        float t = (db + 60.f) / 60.f; t = t < 0 ? 0 : t > 1 ? 1 : t;
        int my = 14 + m * 15, mx = 756;
        text(mx - 30, my - 3, C_DIM, 0.55f, ml[m]);
        /* a ladder of LEDs: green, amber near the top, red at it */
        for (int i = 0; i < 24; i++) {
            float sv = (i + 0.5f) / 24, sdb = sv * 60.f - 60.f;
            Uint32 c = sdb > -1.5f ? C_REC : sdb > -9.f ? C_ACCENT : C_PLAY;
            int sx = mx + i * 8;
            if (sv <= t) { fill(sx, my, 6, 8, c, 255); disc(sx + 3, my + 4, 7, tex_glow, c, 60); }
            else fill(sx, my, 6, 8, mixc(c, BOARD, 0.8f), 255);
        }
    }
}

/* the X/Y pad: tracks 1 2 / 3 4 in the corners, the point, and where the left stick left it */
static void draw_xy(void)
{
    int px = 962, py = 9, pw = 44, ph = 33;
    well(px, py, pw, ph, C_PANEL2);
    static const char *const cn[CD_TRACKS] = { "1", "2", "3", "4" };
    for (int k = 0; k < CD_TRACKS; k++)
        text(px + (k & 1 ? pw - 9 : 2), py + (k & 2 ? ph - 15 : 0), k == G.sel ? C_ACCENT : C_DIM, 0.55f, cn[k]);
    int bx = px + (int)((G.xy_x + 1) * 0.5f * (pw - 6)), by = py + (int)((G.xy_y + 1) * 0.5f * (ph - 6));
    int dx = px + (int)((G.xy_px + 1) * 0.5f * (pw - 6)), dy = py + (int)((G.xy_py + 1) * 0.5f * (ph - 6));
    fill(bx + 1, by + 1, 4, 4, C_DIM, 255);
    fill(dx, dy, 6, 6, C_ACCENT, 255);
}

/* the footer: what the buttons do now, or the selected control in full */
static void draw_footer(void)
{
    int grid = G.pop && grid_page(G.page);
    const char *hint =
        G.pop && G.page == PG_FILES ? "A save / load into the track   Y delete   L1/R1 pop-up   B close"
        : G.pop && G.page == PG_MIDI ? "A learn (move a knob / hit a pad)   Y unmap   B cancel / close   L1/R1 pop-up"
        : G.held[A_SEL] ? "SEL+ START save  A trk  B undo  X erase  Y resamp  L2 mute  R2 all  UP fx  DN rev  RT xy  L1 scatter  R1 next"
        : G.held[A_START] ? "START+ A capture  B redo  X double  Y copy  L/R swap  L1/R1 scene  R2 keep scene  L2 tap  UP/DN track"
        : G.screen ? "A rec  B play  X dub  Y rev  UP/DN track  L1/R1 loops  tap SELECT: scatter settings"
                   : "A rec  B play (hold: erase)  X dub  Y rev  UP/DN track  L1/R1 SEQ  tap SELECT: settings";
    if (grid && !G.held[A_SEL] && !G.held[A_START]) {
        /* the selected control in full, and how to work the page */
        int id = PAGE_ROWS[G.page][G.sel_row[G.page]];
        char v[300];
        if (id >= 0) value_str(id, v, sizeof v); else row_info(id, v, sizeof v, 80);
        int nw = text(16, 734, C_TEXT, 1.f, row_label(id));
        char vf[100]; fit(vf, sizeof vf, v, (1000 - 16 - nw - 16) / FONT_CW);
        nw += 32 + text(16 + nw + 16, 734, C_ACCENT, 1.f, vf);
        /* how to work the page, where the value leaves room for it */
        const char *how = row_scene(id) >= 0 ? "A bring in  X keep the mix here  Y empty  B close" : "UP/DN move  L/R set  L1/R1 pop-up  B close";
        for (int k = 0; k < 2; k++, how = "B close")
            if (nw + 24 + (int)(strlen(how) * FONT_CW * 0.8f) < 1008) { text_right(1008, 737, C_DIM, 0.8f, how); break; }
    } else {
        int small = (G.held[A_SEL] || G.held[A_START]) && (G.page < PG_MIDI || !G.pop);
        text(16, 736 + (small ? 3 : 0), C_DIM, small ? 0.75f : !G.pop ? 0.8f : 0.9f, hint);
    }
}

/* brickio's menus, over it all */
static void draw_menus(void)
{
    static const UapDraw look = { pop_fill, pop_text, FONT_CW, FONT_CH + 6, 0, C_PANEL, C_PANEL2, C_ACCENT, C_TEXT, C_DIM,
                                  C_PANEL2, C_PLAY, C_REC, NULL };
    if (uar_page_is_open(&route_page)) {
        fill(0, 0, SW, SH, 0x000000, 150);
        uar_page_draw(&route_page, &look, 40, 40, SW - 80, SH - 80);
    }
    if (uap_is_open()) {
        fill(0, 0, SW, SH, 0x000000, 150);
        uap_draw(&look, 112, 40, SW - 224, SH - 80);
    }
    if (np_is_open()) {
        fill(0, 0, SW, SH, 0x000000, 150);
        np_draw(&look, 40, 40, SW - 80, SH - 80);
    }
}

static void draw_toast(void)
{
    if (SDL_GetTicks() >= G.toast_until) return;
    int w = (int)strlen(G.toast) * FONT_CW + 40; if (w > 980) w = 980;
    int x = (SW - w) / 2;
    int y = G.pop ? POP_Y + POP_H - 50 : 150;   /* (off the controls) */
    fill(x, y, w, 44, C_BG, 235);
    fill(x, y, 4, 44, G.toast_bad ? C_REC : C_ACCENT, 255);
    char t[90]; fit(t, sizeof t, G.toast, 78);
    text(x + 20, y + 10, C_TEXT, 1.f, t);
}

void draw(void)
{
    uint64_t draw_t0 = perf_now_us();
    col(C_BG, 255); SDL_RenderClear(G.ren);
    SDL_SetRenderDrawBlendMode(G.ren, SDL_BLENDMODE_BLEND);
    if (tex_bg) SDL_RenderCopy(G.ren, tex_bg, NULL, NULL);
    draw_header();
    draw_meters();
    if (G.xy_on) draw_xy();

    /* the four lanes fill the screen (looping, or their scatter steps on the SEQ screen, with the
     * mix's under them); the settings come up in a pop-up over them */
    for (int k = 0; k < CD_TRACKS; k++) draw_lane(k);
    if (G.screen) draw_master_seq(LANE_Y + CD_TRACKS * LANE_STEP);

    if (G.pop) draw_pop();
    draw_footer();
    draw_menus();
    draw_update();
    draw_toast();
    SDL_RenderPresent(G.ren);
    perf_frame(perf_now_us() - draw_t0, SDL_GetTicks());
}
