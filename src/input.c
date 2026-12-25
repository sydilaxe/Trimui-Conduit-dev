/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * What moves the controls: MIDI, the sticks, the buttons and pads.
 */
#include "app.h"

/* ------------------------------------------------------------- MIDI */

void midi_apply(int i, const MidiMsg *m)
{
    Target *g = &G.tg[i];
    Bind *b = &G.bind[i];
    int k = g->trk >= 0 ? g->trk : G.sel;
    float v = m->type == MM_PB ? m->val / 16383.f : m->val / 127.f;
    int on = m->type == MM_NOTE ? 1 : m->type == MM_NOTE_OFF ? 0 : v >= 0.5f;
    int rise = on && !b->hi;
    b->hi = (uint8_t)on;
    switch (g->kind) {
    case MT_ACT: if (rise) do_action(g->id, k); break;
    case MT_PARAM: {
        const ParamDesc *d = &PD[g->id];
        float cur = g->id < P_TRACK_N ? trk(k)->p[g->id] : G.eng.p[g->id];
        if (m->type == MM_NOTE || m->type == MM_NOTE_OFF) {
            /* a pad steps through a switch's values */
            if (rise && d->kind == K_ENUM) set_param(g->id, k, (float)(((int)cur + 1) % ((int)d->max + 1)));
            else if (rise && g->id == P_FX_SEND) do_action(ACT_FX, k);   /* a pad switches the send */
            else if (rise && g->id == P_VERB_SEND) do_action(ACT_VERB, k);
        } else {
            float x = d->min + v * (d->max - d->min);
            if (d->kind == K_ENUM || d->kind == K_INT) x = floorf(x + 0.5f);
            set_param(g->id, k, x);
        }
        break;
    }
    case MT_LIVE:
        if (m->type == MM_NOTE || m->type == MM_NOTE_OFF) { if (rise && g->id == LIVE_DIR) do_action(ACT_REVERSE, k); }
        else live_set(g->id, k, v);
        break;
    }
}

void midi_tick(void)
{
    MidiMsg m;
    while (cm_poll(&m)) {
        perf_midi_in(1);
        char b[48]; Bind tmp = { m.type == MM_NOTE_OFF ? MM_NOTE : m.type, m.ch, m.num, 0 };
        bind_str(&tmp, b, sizeof b);
        snprintf(G.midi_last, sizeof G.midi_last, "%s%s", b, m.type == MM_CC || m.type == MM_PB ? "" : m.type == MM_NOTE ? " on" : " off");
        if (G.learn >= 0) {
            if (m.type != MM_NOTE && m.type != MM_CC && m.type != MM_PB) continue;
            /* one control, one target */
            for (int i = 0; i < G.ntg; i++) {
                Bind *o = &G.bind[i];
                if (o->type == m.type && o->ch == m.ch && (m.type == MM_PB || o->num == m.num)) memset(o, 0, sizeof *o);
            }
            Bind *nb = &G.bind[G.learn];
            nb->type = m.type; nb->ch = m.ch; nb->num = m.type == MM_PB ? 0 : m.num; nb->hi = 0;
            bind_str(nb, b, sizeof b);
            toast(0, "%s  <-  %s", G.tg[G.learn].name, b);
            G.learn = -1;
            continue;
        }
        int type = m.type == MM_NOTE_OFF ? MM_NOTE : m.type;
        for (int i = 0; i < G.ntg; i++) {
            Bind *o = &G.bind[i];
            if (o->type == type && o->ch == m.ch && (type == MM_PB || o->num == m.num)) midi_apply(i, &m);
        }
    }
}

/* ----------------------------------------------------- the sticks */

static float dead(float v, float d) { return fabsf(v) < d ? 0.f : (v - (v > 0 ? d : -d)) / (1 - d); }

/* X/Y mix: the left stick moves the point (full tilt crosses the pad in about
 * a second and a half) and it stays; the right stick throws it from there */
static void xy_sticks(float dt)
{
    if (G.have_gc) {
        for (int i = 0; i < 2; i++) {
            float v = dead(G.ax[i], 0.15f), *p = i ? &G.xy_y : &G.xy_x;
            *p += (v > 0 ? v * v : -v * v) * 1.4f * dt;
            *p = *p < -1 ? -1 : *p > 1 ? 1 : *p;
        }
    }
    float tx = G.have_gc ? dead(G.ax[2], 0.12f) : 0.f, ty = G.have_gc ? dead(G.ax[3], 0.12f) : 0.f;
    G.xy_px = G.xy_x + tx * 2; G.xy_py = G.xy_y + ty * 2;
    G.xy_px = G.xy_px < -1 ? -1 : G.xy_px > 1 ? 1 : G.xy_px;
    G.xy_py = G.xy_py < -1 ? -1 : G.xy_py > 1 ? 1 : G.xy_py;
    xy_apply();
}

/* left stick: x scrubs the window along the track, y doubles / halves it.
 * right stick: y bends the pitch (springs back), x flicks the direction.
 * With the X/Y mix on, both mix the tracks instead (xy_sticks). */
void sticks_tick(void)
{
    Uint32 now = SDL_GetTicks();
    float dt = G.last_tick ? (now - G.last_tick) / 1000.f : 0.f;
    if (dt > 0.1f) dt = 0.1f;
    G.last_tick = now;
    if (G.xy_on) { xy_sticks(dt); return; }
    if (!G.have_gc) return;
    Track *t = trk(G.sel);
    /* scrub: full tilt moves the window 60% of the track a second */
    float x = G.ax[0];
    if (fabsf(x) > 0.15f && t->len > 0) {
        float s = t->p[P_LOOP_START], z = t->p[P_LOOP_END] - s;
        float sp = (fabsf(x) - 0.15f) / 0.85f;
        win_set(t, s + (x > 0 ? 1 : -1) * sp * sp * 0.6f * dt, z);
    }
    /* flicks: past 60% once, then back under 30% before the next */
    for (int ax = 1; ax <= 2; ax++) {
        float v = G.ax[ax];
        int f = v > 0.6f ? 1 : v < -0.6f ? -1 : 0;
        if (f && !G.flick[ax] && t->len > 0) {
            if (ax == 1) {
                float s = t->p[P_LOOP_START], z = t->p[P_LOOP_END] - s;
                win_set(t, s, f < 0 ? z * 2 : z / 2);
                toast(0, "Track %d window: %.1f%% of the track", G.sel + 1, (t->p[P_LOOP_END] - t->p[P_LOOP_START]) * 100);
            } else { eng_later_drop(&G.eng, G.sel, P_REVERSE); t->p[P_REVERSE] = f < 0 ? 1.f : 0.f; }
        }
        if (f) G.flick[ax] = 1;
        else if (fabsf(v) < 0.3f) G.flick[ax] = 0;
    }
    /* bend: +-12 semitones, back to none when the stick is let go */
    float y = -G.ax[3];
    float bend = fabsf(y) < 0.12f ? 0.f : (y - (y > 0 ? 0.12f : -0.12f)) / 0.88f * 12.f;
    if (G.bend_on && (bend == 0.f || G.bend_trk != G.sel)) { trk(G.bend_trk)->bend = 0.f; G.bend_on = 0; }
    if (bend != 0.f) { t->bend = bend; G.bend_trk = G.sel; G.bend_on = 1; }
}

/* -------------------------------------------------------- the UI */

void adjust(int id, int dir)
{
    const ParamDesc *d = &PD[id];
    float step = G.held[A_R2] ? d->coarse : d->step;
    if (G.held[A_R2]) G.trig_used[A_R2] = 1;
    if (G.held[A_L2]) G.trig_used[A_L2] = 1;
    if (G.held[A_L2] && d->kind != K_ENUM && d->kind != K_INT) step *= 0.1f;
    float cur = *pp(id), v = cur + dir * step;
    if (d->kind == K_ENUM) {
        int n = (int)d->max + 1;
        v = (float)(((int)cur + dir + n) % n);
    }
    set_param(id, G.sel, fabsf(v) < 1e-6f ? 0 : v);
}

int row_count(int pg) { return pg == PG_FILES ? G.nfiles + FILE_ACT : pg == PG_MIDI ? G.ntg : page_count(pg); }

void move_sel(int dir)
{
    int n = row_count(G.page);
    if (n <= 0) return;
    int s = G.sel_row[G.page] + dir;
    s = s < 0 ? n - 1 : s >= n ? 0 : s;
    G.sel_row[G.page] = s;
    if (s < G.scroll[G.page]) G.scroll[G.page] = s;
    if (s >= G.scroll[G.page] + LIST_ROWS) G.scroll[G.page] = s - LIST_ROWS + 1;
    G.del_confirm = 0;
}

/* SELECT held, and another */
static void press_select(int a)
{
    Uint32 now = SDL_GetTicks();
    G.trig_used[A_SEL] = 1;   /* a combination: letting SELECT go isn't a tap */
    switch (a) {
    case A_START: G.trig_used[A_START] = 1; if (save_all()) name_open(); break;
    case A_Y: resample(G.sel); break;
    case A_B: do_undo(G.sel); break;
    case A_X:
        if (!G.clear_confirm) { G.clear_confirm = 1; G.confirm_until = now + 2500; toast(1, "Press SELECT+X again to erase track %d", G.sel + 1); }
        else { do_action(ACT_ERASE, G.sel); G.clear_confirm = 0; }
        break;
    case A_A: if (save_track(G.sel)) name_open(); break;
    case A_L2: G.trig_used[A_L2] = 1; do_action(ACT_MUTE, G.sel); break;
    case A_R2: G.trig_used[A_R2] = 1; play_all(); break;
    case A_UP: do_action(ACT_FX, G.sel); break;
    case A_DOWN: do_action(ACT_VERB, G.sel); break;
    case A_RIGHT: xy_toggle(); break;
    case A_LEFT: xy_centre(); break;
    case A_MENU: G.running = 0; G.quit_why = "closed with SELECT + MENU"; break;
    case A_L1: case A_R1:
        /* both: quit. One: scatter on / off (L1), its next variation (R1);
         * neither is saved, so pressing one first on the way out is harmless */
        if (G.held[A_L1] && G.held[A_R1]) { G.running = 0; G.quit_why = "closed with SELECT + L1 + R1"; }
        else {
            /* on the SEQ page's mix rows, the master scatter */
            int r = G.page == PG_SEQ && G.pop ? PAGE_ROWS[PG_SEQ][G.sel_row[PG_SEQ]] : 0;
            int master = r >= P_MSC_MODE && r <= P_MSC_FREEZE;
            do_action(a == A_L1 ? (master ? ACT_MSC : ACT_SCATTER) : (master ? ACT_MSC_NEXT : ACT_SC_NEXT), G.sel);
        }
        break;
    }
}

/* START held: the d-pad's up / down pick the track, as the lanes are stacked, left / right swap it
 * with its neighbour; the face buttons and shoulders do what the README's table says; a tap plays / stops them all */
static void press_start(int a)
{
    G.trig_used[A_START] = 1;
    if (a == A_L2 || a == A_R2) G.trig_used[a] = 1;
    switch (a) {
    case A_UP: do_action(ACT_PREV, G.sel); break;
    case A_DOWN: do_action(ACT_NEXT, G.sel); break;
    case A_LEFT: do_action(ACT_SWAP_UP, G.sel); break;
    case A_RIGHT: do_action(ACT_SWAP_DOWN, G.sel); break;
    case A_A: do_action(ACT_CAPTURE, G.sel); break;
    case A_B: do_action(ACT_REDO, G.sel); break;
    case A_X: do_action(ACT_MULTIPLY, G.sel); break;
    case A_Y: do_action(ACT_COPY, G.sel); break;
    case A_L1: do_action(ACT_SCENE_PREV, G.sel); break;
    case A_R1: do_action(ACT_SCENE_NEXT, G.sel); break;
    case A_L2: do_action(ACT_TAP, G.sel); break;
    case A_R2: {
        /* the mix kept as the next empty scene */
        int i = 0; while (i < CD_SCENES && G.eng.scene[i].used) i++;
        if (i < CD_SCENES) scene_store(i); else toast(1, "All %d scenes are taken (MIX page: X keeps the mix over one)", CD_SCENES);
        break;
    }
    }
}

/* the lanes on their own: the d-pad picks the track, L1 / R1 switch the screen (loop / SEQ),
 * the face buttons work the selected track (a SELECT tap brings up the settings) */
static void press_lanes(int a)
{
    switch (a) {
    case A_MENU: G.running = 0; G.quit_why = "closed with MENU"; break;
    case A_UP: case A_DOWN: do_action(a == A_UP ? ACT_PREV : ACT_NEXT, G.sel); break;
    case A_L1: case A_R1: G.screen = !G.screen; break;
    case A_A: do_action(ACT_REC, G.sel); break;
    case A_B: G.b_hold = 1; do_action(ACT_PLAY, G.sel); break;
    case A_X: do_action(ACT_DUB, G.sel); break;
    case A_Y: do_action(ACT_REVERSE, G.sel); break;
    }
}

/* the pop-up, a scene's row: A brings it in, X keeps the mix over it, Y empties it */
static void scene_button(int i, int a)
{
    if (a == A_A) scene_recall(i);
    else if (a == A_X) scene_store(i);
    else if (G.eng.scene[i].used) {
        aud_lock(); eng_scene_clear(&G.eng, i); aud_unlock();
        toast(0, "Scene %d emptied", i + 1);
    }
}

/* left / right on a row: its control, or the audio device's rows, which have none */
static void row_adjust(int row, int dir)
{
    if (row >= 0) adjust(row, dir);
    else if (row == ROW_IN_DEV) { if (G.bio) ua_cycle_device(1, dir); else cycle_device(1, dir); }
    else if (row == ROW_OUT_DEV) { if (G.bio) ua_cycle_device(0, dir); else cycle_device(0, dir); }
    else if (row == ROW_BUFFER && G.bio) ua_cycle_buffer(dir);
    else if (row == ROW_ROUTING && G.bio) uar_row_adjust(dir, &route_page);
    else if (row == ROW_LATENCY && G.bio) { ua_latency_test(); toast(0, "Latency test: a cable from the output to the input"); }
}

/* FILES: A saves or opens what the row says; Y deletes it, asked for twice */
static void files_a(void)
{
    Uint32 now = SDL_GetTicks();
    int i = G.sel_row[PG_FILES];
    if (i == 0) { if (save_all()) name_open(); }
    else if (i == 1) { if (save_track(G.sel)) name_open(); }
    else if (i == 2) session_ask();
    else if (i < FILE_ACT) {
        if (any_take() && G.del_confirm != 3) {
            G.del_confirm = 3; G.confirm_until = now + 2500;
            toast(1, "Press A again to open %s (it takes the place of these loops)", G.sess[i - FILE_FIX].name);
        } else { G.del_confirm = 0; session_open(G.sess[i - FILE_FIX].name); }
    }
    else load_file(i - FILE_ACT);
}
static void files_y(void)
{
    Uint32 now = SDL_GetTicks();
    int fi = G.sel_row[PG_FILES] - FILE_ACT, si = G.sel_row[PG_FILES] - FILE_FIX;
    if (si >= 0 && si < G.nsess) {
        const char *nm = G.sess[si].name;
        if (!strcmp(nm, SESS_AUTO) && G.auto_on) toast(1, "That is this session's autosave");
        else if (G.del_confirm != 2) { G.del_confirm = 2; G.confirm_until = now + 2500; toast(1, "Press Y again to delete the session %s", nm); }
        else {
            char p[800]; sess_dir(p, sizeof p, nm);
            int e = sess_delete(p);
            sync();
            if (e) toast(1, "Delete failed: %s", strerror(e)); else toast(0, "Deleted");
            G.del_confirm = 0; scan_files();
        }
        return;
    }
    if (fi < 0 || fi >= G.nfiles) return;
    if (G.del_confirm != 1) { G.del_confirm = 1; G.confirm_until = now + 2500; toast(1, "Press Y again to delete %s", G.files[fi]); }
    else {
        char p[800]; snprintf(p, sizeof p, "%s/%s", G.rec_dir, G.files[fi]);
        if (remove(p) == 0) { sync(); toast(0, "Deleted"); } else toast(1, "Delete failed");
        G.del_confirm = 0; scan_files();
    }
}

/* the pop-up's pages */
static void press_pop(int a)
{
    int row = G.page >= PG_MIDI ? 0 : PAGE_ROWS[G.page][G.sel_row[G.page]];
    int i = row_scene(row);
    if (i >= 0 && (a == A_A || a == A_X || a == A_Y)) { scene_button(i, a); return; }
    switch (a) {
    case A_MENU: G.running = 0; G.quit_why = "closed with MENU"; break;
    case A_L1: case A_R1: pop_show((G.page + (a == A_R1 ? 1 : PG_N - 1)) % PG_N); break;
    case A_UP: move_sel(-1); break;
    case A_DOWN: move_sel(1); break;
    case A_LEFT: case A_RIGHT: {
        int dir = a == A_RIGHT ? 1 : -1;
        if (G.page == PG_FILES || G.page == PG_MIDI) { move_sel(dir * LIST_ROWS); break; }
        row_adjust(row, dir);
        break;
    }
    case A_A:
        if (G.page == PG_FILES) files_a();
        else if (G.page == PG_MIDI) {
            G.learn = G.sel_row[PG_MIDI];
            toast(0, "Move a knob or hit a pad for: %s", G.tg[G.learn].name);
        }
        else do_action(ACT_REC, G.sel);
        break;
    case A_B:
        if (G.page == PG_MIDI && G.learn >= 0) { G.learn = -1; toast(0, "Learning cancelled"); break; }
        pop_close();
        break;
    case A_X: do_action(ACT_DUB, G.sel); break;
    case A_Y:
        if (G.page == PG_FILES) files_y();
        else if (G.page == PG_MIDI) {
            int i = G.sel_row[PG_MIDI];
            memset(&G.bind[i], 0, sizeof G.bind[i]); G.learn = -1;
            toast(0, "Unmapped %s", G.tg[i].name);
        }
        else do_action(ACT_REVERSE, G.sel);
        break;
    }
}

void press(int a)
{
    Uint32 now = SDL_GetTicks();
    if (now > G.confirm_until) { G.del_confirm = 0; G.clear_confirm = 0; }
    if (a == A_L2 || a == A_R2 || a == A_START || a == A_SEL) G.trig_used[a] = 0;
    if (a == A_START || a == A_SEL) G.b_hold = 0;

    if (G.held[A_SEL] && a != A_SEL) press_select(a);
    else if (G.held[A_START] && a != A_START && a != A_MENU) press_start(a);
    else if (!G.pop) press_lanes(a);
    else press_pop(a);
}

/* START tapped on its own plays / stops every track (held, it is the first of a combination) */
static void release(int a)
{
    if (a == A_B) G.b_hold = 0;
    if (a == A_START && !G.trig_used[a] && !G.held[A_SEL] && SDL_GetTicks() - G.held_since[a] < 600)
        play_all();
    /* SELECT tapped on its own: the settings pop-up up (the SEQ screen's scatter settings on that screen,
     * otherwise the one last used), or down again */
    if (a == A_SEL && !G.trig_used[a] && SDL_GetTicks() - G.held_since[a] < 600) {
        if (G.pop) pop_close();
        else pop_show(G.screen ? PG_SEQ : G.pop_last);
    }
}

/* brickio's audio pop-up: while it's up the buttons are its own (START still starts and stops) */
static int pop_take(int a)
{
    static const int map[A_N] = { [A_UP] = UAP_UP + 1, [A_DOWN] = UAP_DOWN + 1, [A_LEFT] = UAP_LEFT + 1,
                                  [A_RIGHT] = UAP_RIGHT + 1, [A_A] = UAP_A + 1, [A_B] = UAP_B + 1, [A_X] = UAP_X + 1,
                                  [A_Y] = UAP_Y + 1, [A_L1] = UAP_L1 + 1, [A_R1] = UAP_R1 + 1 };
    if (!uap_is_open() || a == A_START) return 0;
    if (map[a]) uap_button(map[a] - 1);
    return 1;
}
/* brickio's routing page (from the pop-up's ROUTING row): while it's up the buttons are its own; MENU still
 * opens the pop-up over it, START still starts and stops */
static int page_take(int a)
{
    static const int map[A_N] = { [A_UP] = UAP_UP + 1, [A_DOWN] = UAP_DOWN + 1, [A_LEFT] = UAP_LEFT + 1,
                                  [A_RIGHT] = UAP_RIGHT + 1, [A_A] = UAP_A + 1, [A_B] = UAP_B + 1, [A_X] = UAP_X + 1,
                                  [A_Y] = UAP_Y + 1, [A_L1] = UAP_L1 + 1, [A_R1] = UAP_R1 + 1 };
    if (!uar_page_is_open(&route_page) || a == A_START || a == A_MENU) return 0;
    if (map[a]) uar_page_button(&route_page, map[a] - 1);
    return 1;
}

/* brickio's padnav paces the d-pad's repeats, as in every app. Conduit's face buttons stay the looper's, so its
 * left / right (which change a setting) go in as padnav's X / B: they speed up the longer they're held, but not with
 * L2 (fine) held; up / down move at padnav's steady pace */
static PadNav nav;
static int nav_ready;
static int nav_button(int a)
{
    switch (a) {
    case A_UP: return PN_UP;
    case A_DOWN: return PN_DOWN;
    case A_LEFT: return PN_B;
    case A_RIGHT: return PN_X;
    case A_L2: return PN_L2;
    case A_R2: return PN_R2;
    default: return -1;
    }
}
static int nav_action(int pb) { return pb == PN_UP ? A_UP : pb == PN_DOWN ? A_DOWN : pb == PN_B ? A_LEFT : pb == PN_X ? A_RIGHT : -1; }
static void nav_feed(int a, int down)
{
    if (!nav_ready) { pn_init(&nav); nav.tap_mods = 0; nav_ready = 1; } /* Conduit's taps are its own */
    PnAction pa;
    int pb = nav_button(a);
    if (pb >= 0) pn_button(&nav, pb, down, SDL_GetTicks(), &pa);
}

void set_held(int a, int down)
{
    if (a < 0 || a >= A_N) return;
    if (!down != !G.held[a]) nav_feed(a, down);
    if (!down != !G.held[a]) perf_input(a, ACT_KEY[a], down, G.ev_ms ? G.ev_ms : SDL_GetTicks());
    /* MENU alone: held, brickio's audio pop-up; a tap closes the app (or the update prompt), as it is let go.
     * SELECT + MENU still closes it at once */
    if (down && !G.held[a] && np_is_open()) { /* the name pop-up takes the press, and its release */
        G.held[a] = 1; G.held_since[a] = SDL_GetTicks(); G.next_rep[a] = G.held_since[a] + 320; G.upd_ate[a] = 1;
        name_button(a);
        return;
    }
    if (a == A_MENU && !G.held[A_SEL] && !G.upd_ate[a]) {
        if (!down == !G.held[a]) return;
        G.held[a] = down;
        if (down) { G.held_since[a] = SDL_GetTicks(); uap_menu_press(G.held_since[a]); }
        else if (uap_menu_release(SDL_GetTicks()) == UAP_MENU_QUIT) {
            if (G.upd_open) update_input(a);
            else press(a);
        }
        return;
    }
    if (down && !G.held[a] && G.held[A_MENU]) uap_menu_combo();
    if (down && !G.held[a] && uap_is_open() && pop_take(a)) { /* the pop-up takes the press, and its release */
        G.held[a] = 1; G.held_since[a] = SDL_GetTicks(); G.upd_ate[a] = 1;
        return;
    }
    if (down && !G.held[a] && !uap_is_open() && uar_page_is_open(&route_page) && page_take(a)) { /* the routing page's */
        G.held[a] = 1; G.held_since[a] = SDL_GetTicks(); G.upd_ate[a] = 1;
        return;
    }
    if (down && !G.held[a] && G.upd_open) { /* the prompt takes the press */
        G.held[a] = 1; G.held_since[a] = SDL_GetTicks(); G.upd_ate[a] = 1;
        update_input(a);
        return;
    }
    if (!down && G.held[a] && G.upd_ate[a]) { G.held[a] = 0; G.upd_ate[a] = 0; return; }
    if (down && !G.held[a]) {
        G.held[a] = 1;
        G.held_since[a] = SDL_GetTicks();
        G.next_rep[a] = G.held_since[a] + 320;
        press(a);
    } else if (!down && G.held[a]) { G.held[a] = 0; release(a); }
}

void repeat_tick(void)
{
    Uint32 now = SDL_GetTicks();
    if (np_is_open()) { /* the name pop-up's keyboard: the d-pad repeats */
        for (int a = A_UP; a <= A_RIGHT; a++)
            if (G.held[a] && now >= G.next_rep[a]) { name_button(a); G.next_rep[a] = now + 110; }
        return;
    }
    if (G.upd_open || uap_is_open() || uar_page_is_open(&route_page)) return;
    /* hold B for a second: stop and erase the selected track (no new recording) */
    if (G.b_hold && now - G.held_since[A_B] >= 1000) {
        G.b_hold = 0;
        do_action(ACT_ERASE, G.sel);
    }
    if (!nav_ready) return;
    PnAction r[8];
    int n = pn_tick(&nav, now, r, 8);
    for (int i = 0; i < n; i++) {
        int a = nav_action(r[i].button);
        if (a >= 0 && G.held[a] && !G.held[A_SEL] && !G.held[A_START] && G.pop) press(a);
    }
}

static int gc_action(int b)
{
    switch (b) {
    case SDL_CONTROLLER_BUTTON_A: return G.swap_ab ? A_B : A_A;
    case SDL_CONTROLLER_BUTTON_B: return G.swap_ab ? A_A : A_B;
    case SDL_CONTROLLER_BUTTON_X: return G.swap_ab ? A_Y : A_X;
    case SDL_CONTROLLER_BUTTON_Y: return G.swap_ab ? A_X : A_Y;
    case SDL_CONTROLLER_BUTTON_BACK: return A_SEL;
    case SDL_CONTROLLER_BUTTON_GUIDE: return A_MENU;
    case SDL_CONTROLLER_BUTTON_START: return A_START;
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return A_L1;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return A_R1;
    case SDL_CONTROLLER_BUTTON_DPAD_UP: return A_UP;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return A_DOWN;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return A_LEFT;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return A_RIGHT;
    }
    return -1;
}

static int key_action(int k)
{
    switch (k) {
    case SDLK_UP: return A_UP; case SDLK_DOWN: return A_DOWN;
    case SDLK_LEFT: return A_LEFT; case SDLK_RIGHT: return A_RIGHT;
    case 'x': return A_A; case 'z': return A_B; case 's': return A_X; case 'a': return A_Y;
    case 'q': return A_L1; case 'w': return A_R1; case '1': return A_L2; case '2': return A_R2;
    case SDLK_RSHIFT: case SDLK_BACKSPACE: return A_SEL;
    case SDLK_RETURN: return A_START; case SDLK_ESCAPE: return A_MENU;
    }
    return -1;
}

void open_pads(void)
{
    /* On NextUI the stock firmware's SDL maps the Brick's pad by position (A, the right-hand button, as
     * SDL's B): there the raw buttons are read, numbered as NextUI numbers them (load_cfg) */
    int raw_only = G.joy_trig_axes;
    for (int i = 0; i < SDL_NumJoysticks(); i++) {
        if (!raw_only && SDL_IsGameController(i)) { if (SDL_GameControllerOpen(i)) G.have_gc = 1; }
        else SDL_JoystickOpen(i);
        perf_log("PAD", "SDL pad %d: %s (%s)", i, SDL_JoystickNameForIndex(i),
                 !raw_only && SDL_IsGameController(i) ? "controller" : "raw joystick");
    }
}

void handle_event(SDL_Event *e)
{
    G.ev_ms = e->common.timestamp;
    switch (e->type) {
    case SDL_QUIT: G.running = 0; G.quit_why = "closed by the system (SDL_QUIT)"; break;
    case SDL_KEYDOWN: if (!e->key.repeat) set_held(key_action(e->key.keysym.sym), 1); break;
    case SDL_KEYUP: set_held(key_action(e->key.keysym.sym), 0); break;
    case SDL_CONTROLLERBUTTONDOWN: set_held(gc_action(e->cbutton.button), 1); break;
    case SDL_CONTROLLERBUTTONUP: set_held(gc_action(e->cbutton.button), 0); break;
    case SDL_CONTROLLERAXISMOTION: {
        float v = e->caxis.value / 32767.f;
        switch (e->caxis.axis) {
        case SDL_CONTROLLER_AXIS_TRIGGERLEFT: set_held(A_L2, e->caxis.value > 16000); break;
        case SDL_CONTROLLER_AXIS_TRIGGERRIGHT: set_held(A_R2, e->caxis.value > 16000); break;
        case SDL_CONTROLLER_AXIS_LEFTX: G.ax[0] = v; break;
        case SDL_CONTROLLER_AXIS_LEFTY: G.ax[1] = v; break;
        case SDL_CONTROLLER_AXIS_RIGHTX: G.ax[2] = v; break;
        case SDL_CONTROLLER_AXIS_RIGHTY: G.ax[3] = v; break;
        }
        break;
    }
    case SDL_CONTROLLERDEVICEADDED: case SDL_JOYDEVICEADDED: break;
    case SDL_CONTROLLERDEVICEREMOVED: case SDL_JOYDEVICEREMOVED:
        perf_log("PAD", "SDL: a controller went (instance %d)", (int)e->cdevice.which);
        break;
    case SDL_JOYBUTTONDOWN: case SDL_JOYBUTTONUP:
        G.last_raw_btn = e->jbutton.button;
        if (G.have_gc) break;
        for (int a = 0; a < A_N; a++)
            if (G.joy_map[a] == e->jbutton.button) set_held(a, e->type == SDL_JOYBUTTONDOWN);
        break;
    case SDL_JOYHATMOTION:
        if (G.have_gc) break;
        set_held(A_UP, e->jhat.value & SDL_HAT_UP); set_held(A_DOWN, e->jhat.value & SDL_HAT_DOWN);
        set_held(A_LEFT, e->jhat.value & SDL_HAT_LEFT); set_held(A_RIGHT, e->jhat.value & SDL_HAT_RIGHT);
        break;
    case SDL_JOYAXISMOTION:
        if (G.have_gc) break;
        if (e->jaxis.axis == 0) { set_held(A_LEFT, e->jaxis.value < -16000); set_held(A_RIGHT, e->jaxis.value > 16000); }
        if (e->jaxis.axis == 1) { set_held(A_UP, e->jaxis.value < -16000); set_held(A_DOWN, e->jaxis.value > 16000); }
        if (G.joy_trig_axes && e->jaxis.axis == 2) set_held(A_L2, e->jaxis.value > 16000);
        if (G.joy_trig_axes && e->jaxis.axis == 5) set_held(A_R2, e->jaxis.value > 16000);
        break;
    case SDL_AUDIODEVICEADDED:
        if (G.bio) { ua_event(e); break; }
        perf_log("AUDIO", "%s device came: %s", e->adevice.iscapture ? "a capture" : "an output",
                 SDL_GetAudioDeviceName((int)e->adevice.which, e->adevice.iscapture) ?: "?");
        if (e->adevice.iscapture && !G.in_name[0]) {
            const char *nm = SDL_GetAudioDeviceName((int)e->adevice.which, 1);
            if ((ci_contains(nm, "usb") && !ci_contains(G.in_open, "usb")) || !G.in_dev) open_input(1);
        }
        if (!e->adevice.iscapture && !G.out_name[0]) {
            /* an interface plugged in: the mix moves to it, off the speakers */
            const char *nm = SDL_GetAudioDeviceName((int)e->adevice.which, 0);
            if ((ci_contains(nm, "usb") && !ci_contains(G.out_open, "usb")) || !G.out_dev) {
                if (!open_output()) toast(0, "Output: %s", G.out_open);
            }
        }
        break;
    case SDL_AUDIODEVICEREMOVED:
        if (G.bio) { ua_event(e); break; }
        perf_log("AUDIO", "%s device went (%s)", e->adevice.iscapture ? "a capture" : "an output",
                 (e->adevice.iscapture ? e->adevice.which == G.in_dev : e->adevice.which == G.out_dev) ? "the one in use" : "not in use");
        if (G.in_dev && e->adevice.which == G.in_dev) {
            SDL_CloseAudioDevice(G.in_dev); G.in_dev = 0; perf_audio_closed(1);
            toast(1, "Input disconnected");
            open_input(0);
        }
        if (G.out_dev && e->adevice.which == G.out_dev) {
            /* unplugged: back to the next USB device or the speakers (a chosen one is kept, for
             * when it comes back) */
            SDL_CloseAudioDevice(G.out_dev); G.out_dev = 0; perf_audio_closed(0);
            toast(1, "Output disconnected");
            if (!open_output()) toast(0, "Output: %s", G.out_open);
        }
        break;
    }
}
