/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Drawing the settings pop-ups: knobs, switches and cells.
 */
#include "app.h"
#include "font_data.h"   /* FONT_CW, FONT_CH */

/* ------------------------------------------- the settings pop-ups */

/* a control's name under its column's title: "Delay time" is "Time" under DELAY */
void grid_name(int id, char *o, size_t sz)
{
    const char *n = PD[id].name;
    static const char *const pre[] = { "Master ", "Delay ", "Reverb " };
    for (int i = G.page == PG_FX ? 1 : 0; i < (G.page == PG_FX ? 3 : 1); i++) {
        size_t l = strlen(pre[i]);
        if (!strncmp(n, pre[i], l) && n[l]) { n += l; break; }
    }
    if (!strcmp(n, "Reverb")) n = "Type";
    /* shorter where the column's title says the rest */
    static const struct { int id; const char *n; } ab[] = {
        { P_LOOP_START, "Start" }, { P_LOOP_END, "End" }, { P_FINE, "Fine" }, { P_DECAY, "Decay" }, { P_DECAY_MODE, "Mode" }, { P_REVERSE, "Rev" }, { P_VOLUME, "Vol" },
        { P_PINGPONG, "Ping" }, { P_DLY_MIX, "Mix" }, { P_SC_AMOUNT, "Amt" }, { P_MSC_AMOUNT, "Amt" },
        { P_SC_EVOLVE, "Evolve" }, { P_SC_ATTACK, "Attack" }, { P_MSC_ATTACK, "Attack" }, { P_IN_GAIN, "Gain" }, { P_MONITOR, "Monitor" }, { P_TRIGGER, "Trigger" }, { P_THRESH, "Thresh" },
        { P_AUTOPLAY, "Auto loop" }, { P_IN_FX_SEND, "FX" }, { P_IN_VERB_SEND, "Reverb" }, { P_IN_PRINT, "Record" },
        { P_MASTER, "Master" }, { P_SAVE_FMT, "Save as" }, { P_IN_CHAN, "Channels" }, { P_OUT_MONO, "Output" }, { P_BEATS, "Beats" }, { P_CLOCK_OFS, "Offset" },
        { P_CLOCK_START, "Start in" }, { P_CLOCK_OUT, "Clock out" }, { P_START_OUT, "Start out" },
        { P_IN_DIV, "Ratio" }, { P_OUT_DIV, "Ratio" }, { P_REC_WAIT, "Rec waits" }, { P_WAIT, "Buttons" }, { P_WIFI, "Wi-Fi" }, { P_SC_ROT, "Rotate" }, { P_SYNC, "Length" },
        { P_FX_SEND, "FX" }, { P_VERB_SEND, "Reverb" },
        { P_SC_MODE, "Mode" }, { P_MSC_MODE, "Mode" }, { P_SC_DIV, "Slice" }, { P_MSC_DIV, "Slice" },
        { P_SC_TRIG, "Picks" }, { P_MSC_TRIG, "Picks" }, { P_SC_BARS, "Length" }, { P_MSC_BARS, "Length" },
        { P_SC_VAR, "Var" }, { P_MSC_VAR, "Var" }, { P_MSC_FB, "Fdbk" },
        { P_EQ_LOW, "Low" }, { P_EQ_MID, "Mid" }, { P_EQ_HIGH, "High" }, { P_TFILT, "Filter" }, { P_TRES, "Reso" },
        { P_GLUE_ATT, "Attack" }, { P_GLUE_REL, "Release" }, { P_TEMPO_ON, "Bar" }, { P_TEMPO, "BPM" }, { P_CLICK, "Click" }, { P_CLICK_LVL, "Level" },
        { P_SCENE_WHEN, "Scenes" }, { P_SCENE_GLIDE, "Glide" },
        { P_MV1_TO, "Moves" }, { P_MV1_SHAPE, "Shape" }, { P_MV1_RATE, "Rate" }, { P_MV1_DEPTH, "Depth" },
        { P_MV2_TO, "Moves" }, { P_MV2_SHAPE, "Shape" }, { P_MV2_RATE, "Rate" }, { P_MV2_DEPTH, "Depth" },
        { P_FMV_TO, "Moves" }, { P_FMV_SHAPE, "Shape" }, { P_FMV_RATE, "Rate" }, { P_FMV_DEPTH, "Depth" }, { P_CAP_BARS, "Capture bars" },
        { P_BITS, "Bits" }, { P_DOWNS, "Down" }, { P_RESO, "Reso" }, { P_DLY_DRIVE, "Sat" }, { P_DLY_WOW_RATE, "Rate" },
        { P_VERB_PRE, "Pre" }, { P_VERB_DAMP, "Damp" }, { P_VERB_DIFF, "Diff" }, { P_VERB_LOWCUT, "Lo cut" },
        { P_VERB_HICUT, "Hi cut" }, { P_DLY_LOWCUT, "Lo cut" }, { P_DLY_FB, "Fdbk" },
    };
    for (size_t i = 0; i < sizeof ab / sizeof ab[0]; i++) if (ab[i].id == id) n = ab[i].n;
    snprintf(o, sz, "%s", n);
    if (o[0] >= 'a' && o[0] <= 'z') o[0] -= 32;
}

/* settings that do nothing as things are set: greyed out */
static int grid_off(int id)
{
    float tp[P_TRACK_N]; int sid = sc_view(id, tp);
    if ((id == P_VERB_SIZE || id == P_VERB_DAMP || id == P_VERB_DIFF || id == P_VERB_TIME) && G.eng.p[P_VERB_TYPE] < 1.5f) return 1;
    if (id == P_DLY_TIME && G.eng.p[P_DLY_SYNC] > 0.5f) return 1;
    if (id == P_CUTOFF || id == P_RESO) return G.eng.p[P_FILT_MODE] < 0.5f;
    if (sid == P_SC_AMOUNT) return tp[P_SC_TRIG] >= 0.5f;
    if (sid == P_SC_HITS || sid == P_SC_STEPS || sid == P_SC_ROT) return tp[P_SC_TRIG] < 0.5f;
    if (sid >= 0 && sid != P_SC_MODE) return tp[P_SC_MODE] < 0.5f;
    if (id == P_MSC_FB || id == P_MSC_FREEZE) return G.eng.p[P_MSC_MODE] < 0.5f;
    if (id == P_TEMPO) return G.eng.p[P_TEMPO_ON] < 0.5f;
    if ((id > P_MV1_TO && id <= P_MV1_DEPTH) || (id > P_MV2_TO && id <= P_MV2_DEPTH) || (id > P_FMV_TO && id <= P_FMV_DEPTH))
        return *pp(id <= P_MV1_DEPTH ? P_MV1_TO : id <= P_MV2_DEPTH ? P_MV2_TO : P_FMV_TO) < 0.5f;
    if (id == P_TRES) return G.eng.trk[G.sel].p[P_TFILT] == 0;
    if (id == P_GLUE_ATT || id == P_GLUE_REL) return G.eng.p[P_GLUE] < 0.005f;
    if (id == P_CLOCK_START && (int)G.eng.p[P_WIFI] % 2) return 0;                 /* a leader over Wi-Fi may be */
    if (id == P_CLOCK_START || id == P_IN_DIV) return G.eng.p[P_CLOCK] < 0.5f;     /* no clock followed */
    if (id == P_START_OUT || id == P_OUT_DIV) return G.eng.p[P_CLOCK_OUT] < 0.5f;  /* none sent */
    return 0;
}

/* a few choices, short enough to show side by side */
static const char *const *grid_segs(int id, int *n)
{
    static const char *const filt[] = { "Off", "LP", "HP", "BP" }, *const dec[] = { "Dub", "Fade", "Wear" },
                             *const len[] = { "Sync", "Free" }, *const trig[] = { "Random", "Euclid" },
                             *const bars[] = { "1", "2", "4", "8" };
    switch (id) {
    case P_FILT_MODE: *n = 4; return filt;
    case P_CLOCK: { static const char *const c[] = { "Internal", "MIDI", "Auto" }; *n = 3; return c; }
    case P_CLOCK_START: { static const char *const c[] = { "Follow", "Ignore" }; *n = 2; return c; }
    case P_TRIGGER: { static const char *const c[] = { "Instant", "Level" }; *n = 2; return c; }
    case P_IN_PRINT: { static const char *const c[] = { "Dry", "Wet" }; *n = 2; return c; }
    case P_SAVE_FMT: { static const char *const c[] = { "16-bit", "32 float" }; *n = 2; return c; }
    case P_IN_CHAN: { static const char *const c[] = { "Stereo", "Mono", "Left", "Right" }; *n = 4; return c; }
    case P_OUT_MONO: { static const char *const c[] = { "Stereo", "Mono" }; *n = 2; return c; }
    case P_STRETCH: { static const char *const c[] = { "Tape", "Stretch" }; *n = 2; return c; }
    case P_TEMPO_ON: { static const char *const c[] = { "Loop", "Set" }; *n = 2; return c; }
    case P_CLICK: { static const char *const c[] = { "Off", "Rec", "On" }; *n = 3; return c; }
    case P_COUNT_IN: { static const char *const c[] = { "Off", "1 bar", "2 bars" }; *n = 3; return c; }
    case P_WIFI: { static const char *const c[] = { "Off", "Auto", "Lead", "Follow" }; *n = 4; return c; }
    case P_WAIT: { static const char *const c[] = { "Now", "Beat", "Bar", "2 bars", "4 bars" }; *n = 5; return c; }
    case P_SCENE_WHEN: { static const char *const c[] = { "Bar", "Now" }; *n = 2; return c; }
    case P_CAP_BARS: *n = 4; return bars;
    case P_AUTOSAVE: { static const char *const c[] = { "Off", "On", "Reopen" }; *n = 3; return c; }
    case P_DECAY_MODE: *n = 3; return dec;
    case P_SYNC: *n = 2; return len;
    case P_SC_TRIG: case P_MSC_TRIG: *n = 2; return trig;
    case P_SC_BARS: case P_MSC_BARS: *n = 4; return bars;
    }
    return NULL;
}

/* the value, short: what's in brackets is left for the footer */
static void grid_value(int id, char *o, size_t sz)
{
    static const char *const verb[] = { "Bloom 1 exact", "Bloom 2 exact", "Bloom 1 adj", "Bloom 2 adj" };
    if (id == P_TEMPO) { snprintf(o, sz, "%.1f", G.eng.p[P_TEMPO]); return; }
    if (id == P_VERB_TYPE) { snprintf(o, sz, "%s", verb[(int)G.eng.p[P_VERB_TYPE] & 3]); return; }
    if (id == P_DLY_TIME && G.eng.p[P_DLY_SYNC] > 0.5f) { snprintf(o, sz, "sync"); return; }
    if (id == P_SCENE_GLIDE) { static const char *const c[] = { "Off", "1/2 bar", "1 bar", "2 bars", "4 bars", "8 bars", "16 bars" }; snprintf(o, sz, "%s", c[(int)*pp(id)]); return; }
    if ((id == P_MV1_SHAPE || id == P_MV2_SHAPE || id == P_FMV_SHAPE) && (int)*pp(id) == MV_FOLLOW) { snprintf(o, sz, "Follow"); return; }
    if (id == P_DLY_WOW_RATE) { snprintf(o, sz, "%.1fHz", *pp(id)); return; }
    if (id == P_SC_DIV || id == P_MSC_DIV) { snprintf(o, sz, "%s", L_SCDIV_SHORT[(int)*pp(id)]); return; }
    if (id == P_DLY_SYNC) { snprintf(o, sz, "%s", (int)*pp(id) ? L_DSYNC[(int)*pp(id)] : "Free"); char *b = strstr(o, " bar"); if (b) *b = 0; return; }
    char v[300]; value_str(id, v, sizeof v);
    if (v[0] == '(') { snprintf(o, sz, "-"); return; }
    char *c = strstr(v, "  "); if (c) *c = 0;
    c = strstr(v, " ("); if (c) *c = 0;
    if (PD[id].kind == K_DECAY) { c = strstr(v, " per pass"); if (c) *c = 0; }
    if (PD[id].kind == K_PAN) {
        float pn = *pp(id);
        if (fabsf(pn) < 0.005f) snprintf(v, sizeof v, "C"); else snprintf(v, sizeof v, "%c%.0f", pn < 0 ? 'L' : 'R', fabsf(pn) * 100);
    }
    if (!strncmp(v, "a bar", 5)) snprintf(v, sizeof v, "bar");
    c = strstr(v, " Hz"); if (c) memmove(c, c + 1, strlen(c));
    c = strstr(v, " kHz"); if (c) memmove(c, c + 1, strlen(c));
    c = strstr(v, " of "); if (c) memmove(c + 1, c + 4, strlen(c + 4) + 1), *c = '/';
    snprintf(o, sz, "%.*s", (int)sz - 1, v);
}

/* a readout on black Dymo tape, from x (smaller when it's tight, left out when it won't fit: the footer has it) */
void tape_l(int x, int y, Uint32 c, float ts, const char *v, int room)
{
    if ((int)(strlen(v) * FONT_CW * ts) + 8 > room) ts = 0.55f;
    int tw = (int)(strlen(v) * FONT_CW * ts), th = (int)(FONT_CH * ts);
    if (tw + 8 > room) return;
    fill(x, y - 1, tw + 8, th + 2, 0x101114, 255);
    fill(x, y + th + 1, tw + 8, 1, INK_LIGHT, 120);
    text(x + 4, y, c, ts, v);
}

/* a knob, pointing its teardrop nub at v (0..1, from 7:30 round to 4:30); the big and the middle
 * ones have a white line too, as the pedals' main knob does. Punched dots for the positions of a selector
 * (and the middle of one that goes either way). It reaches 1.3 r with its nub. */
#define KNOB_A0 (0.75f * 3.14159265f)
#define KNOB_SPAN (1.5f * 3.14159265f)
static void knob(int cx, int cy, int r, float v, int bip, int n, int off, int line)
{
    float a = KNOB_A0 + KNOB_SPAN * v, ca = cosf(a), sa = sinf(a);
    int nd = n > 1 ? n : bip ? 1 : 0;
    for (int i = 0; i < nd; i++) {
        float t = n > 1 ? (float)i / (n - 1) : 0.5f, b = KNOB_A0 + KNOB_SPAN * t;
        float rr = r * 1.42f + 3;
        int dx = cx + (int)lroundf(rr * cosf(b)), dy = cy + (int)lroundf(rr * sinf(b));
        disc(dx, dy + 1, 1.9f, tex_disc, INK_LIGHT, 200);
        disc(dx, dy, 1.7f, tex_disc, INK, 255);
    }
    /* its shadow on the metal, the nub's too */
    disc(cx + 2, cy + 3, r + 2.f, tex_disc, 0x4d4f53, 140);
    for (int i = 0; i <= 10; i++) {
        float f = 0.7f + 0.6f * i / 10, nr = r * (0.33f - 0.27f * i / 10);
        disc(cx + 2 + (int)lroundf(ca * r * f), cy + 3 + (int)lroundf(sa * r * f), nr + 1, tex_disc, 0x4d4f53, 110);
    }
    /* the nub: a teardrop growing out of the skirt */
    for (int i = 0; i <= 14; i++) {
        float f = 0.68f + 0.62f * i / 14, nr = r * (0.34f - 0.29f * i / 14);
        disc(cx + (int)lroundf(ca * r * f), cy + (int)lroundf(sa * r * f), nr, tex_disc, 0x17181b, 255);
    }
    for (int i = 0; i <= 8; i++) {   /* its ridge catching the light */
        float f = 0.95f + 0.3f * i / 8;
        disc(cx + (int)lroundf(ca * r * f - sa * r * 0.05f), cy + (int)lroundf(sa * r * f + ca * r * 0.05f) - 1,
             r * 0.045f + 0.4f, tex_disc, 0x55585e, 200);
    }
    if (tex_knob) {
        SDL_Rect d = { cx - r, cy - r, 2 * r, 2 * r };
        SDL_SetTextureAlphaMod(tex_knob, 255);
        SDL_SetTextureColorMod(tex_knob, 255, 255, 255);
        SDL_RenderCopy(G.ren, tex_knob, NULL, &d);
    }
    if (line) {
        Uint32 lc = off ? 0x7d8085 : 0xf4f4f2;
        for (int i = 0; i <= 10; i++) {
            float f = 0.25f + 0.62f * i / 10;
            disc(cx + (int)lroundf(ca * r * f), cy + (int)lroundf(sa * r * f), r * 0.06f + 0.6f, tex_disc, lc, 255);
        }
    }
    if (off) disc(cx, cy, r + 1.f, tex_disc, ALU, 90);   /* doing nothing now: dulled */
}

/* a mini toggle on its nut: lever up (-1), down (1) or in the middle (0) */
static void toggle(int cx, int cy, int dir, float k)
{
    disc(cx + 1, cy + 2, 10 * k, tex_disc, 0x55575b, 140);
    disc(cx, cy, 9.5f * k, tex_disc, 0x5e6166, 255);
    disc(cx, cy, 8 * k, tex_disc, 0xd3d5d7, 255);
    disc(cx, cy, 4 * k, tex_disc, 0x2a2b2e, 255);
    if (!dir) { disc(cx, cy, 4.6f * k, tex_disc, 0x4a4c50, 255); disc(cx, cy, 3.8f * k, tex_disc, 0xf2f2f0, 255); disc(cx - 1, cy - 1, 1.4f * k, tex_disc, 0xffffff, 255); return; }
    int n = (int)(12 * k), tip = cy + dir * (int)(14 * k);
    for (int i = 0; i <= n; i++) disc(cx, cy + dir * i, (2.9f - 0.6f * i / n) * k, tex_disc, 0x4a4c50, 255);
    for (int i = 0; i <= n; i++) disc(cx, cy + dir * i, (2.2f - 0.6f * i / n) * k, tex_disc, 0xe2e3e4, 255);
    disc(cx, tip, 4.0f * k, tex_disc, 0x4a4c50, 255);
    disc(cx, tip, 3.3f * k, tex_disc, 0xf4f4f2, 255);
    disc(cx - 1, tip - 1, 1.2f * k, tex_disc, 0xffffff, 255);
}

/* 2: a column's main knob, big; 0: a trim, small; else 1 */
static int knob_size(int id)
{
    switch (id) {
    case P_VOLUME: case P_PITCH: case P_DRIVE: case P_CUTOFF: case P_DLY_MIX: case P_VERB_LEVEL:
    case P_IN_GAIN: case P_MASTER: case P_SC_AMOUNT: case P_MSC_AMOUNT: case P_FX_SEND: case P_BEATS: case P_TFILT: case P_GLUE: case P_TEMPO:
        return 2;
    case P_FINE: case P_CLOCK_OFS: case P_DUB_ALIGN: case P_SC_ROT: case P_MSC_ROT: case P_DLY_WOW_RATE:
    case P_THRESH: case P_IN_DIV: case P_OUT_DIV: case P_SC_VAR: case P_MSC_VAR: case P_DOWNS: case P_RESO:
        return 0;
    }
    return 1;
}

/* a control on the plate: its name stamped, a knob or a toggle to work it, and what it's
 * set to on tape; the selected one ringed in orange */
#define CELL_T 0.95f                       /* its text */
#define CELL_LH ((int)(FONT_CH * CELL_T))  /* ... a line of it */

/* the size a text fits the room at, from ts down */
static float fit_ts(const char *s, float ts, int room, int sp)
{
    while (ts > 0.6f && stamp_w(s, ts, sp) > room) ts -= 0.05f;
    return ts;
}

/* a value on tape, in the middle of a cell */
static void tape_c(int x, int w, int y, Uint32 c, const char *v)
{
    float ts = fit_ts(v, CELL_T, w - 12, 0);
    tape_l(x + (w - (int)(strlen(v) * FONT_CW * ts) - 8) / 2, y, c, ts, v, w - 2);
}

static void grid_cell(int x, int y, int w, int h, int id, int on)
{
    if (on) {
        disc(x + w / 2, y + h / 2, w * 0.5f, tex_glow, C_ACCENT, 26);
        fill(x - 3, y - 3, w + 6, 3, C_ACCENT, 255); fill(x - 3, y + h, w + 6, 3, C_ACCENT, 255);
        fill(x - 3, y, 3, h, C_ACCENT, 255); fill(x + w, y, 3, h, C_ACCENT, 255);
    }
    if (id < 0) {
        /* a scene, device, folder or what's going on: words, not a control */
        int sel = id == ROW_IN_DEV || id == ROW_OUT_DEV || (G.bio && (id == ROW_BUFFER || id == ROW_LATENCY || id == ROW_ROUTING)), sc = row_scene(id);
        char v[300]; int maxch = (int)((w - 24) / (FONT_CW * 0.9f));
        row_info(id, v, sizeof v, maxch);
        if ((int)strlen(v) > maxch) { char t[300]; fit(t, sizeof t, v, maxch); snprintf(v, sizeof v, "%s", t); }
        stamp(x + 10, y + 8, fit_ts(row_label(id), CELL_T, w - (sel ? 60 : 20), 1), 1, row_label(id));
        if (sel) stamp(x + w - 10 - stamp_w("< >", 0.9f, 0), y + 8, 0.9f, 0, "< >");
        if (sc >= 0) lamp(x + w - 22, y + 20, 8, G.eng.scene_cur == sc ? C_ACCENT : C_PLAY, G.eng.scene[sc].used);
        int ty = y + 14 + CELL_LH;
        fill(x + 8, ty, (int)(strlen(v) * FONT_CW * 0.9f) + 8, (int)(FONT_CH * 0.9f) + 4, 0x101114, 255);
        text(x + 12, ty + 2, on && (sel || sc >= 0) ? C_ACCENT : C_TEXT, 0.9f, v);
        return;
    }
    /* the value on tape, the control as big as the room allows, its name stamped under it, as on the pedals */
    const ParamDesc *d = &PD[id];
    int off = grid_off(id);
    char nm[48], v[64]; grid_name(id, nm, sizeof nm);
    Uint32 ink = off ? INK_OFF : INK, vc = off ? C_DIM : on ? C_ACCENT : C_TEXT;
    float val = *pp(id), ts = fit_ts(nm, CELL_T, w - 6, 1);
    int nseg = 0; const char *const *seg = d->kind == K_ENUM ? grid_segs(id, &nseg) : NULL;
    int vy = y + 4, cx = x + w / 2, cy = y + 4 + CELL_LH + (h - 8 - 2 * CELL_LH) / 2, room = h - 12 - 2 * CELL_LH;
    stamp_ink(x + (w - stamp_w(nm, ts, 1)) / 2, y + h - CELL_LH - 2, ink, ts, 1, nm);
    int onoff = d->kind == K_ENUM && d->labels == L_ONOFF;
    if (onoff || (seg && nseg <= 3)) {
        /* a toggle: up for on (or the first choice), down for off (or the last), the middle
         * for the one between; its positions stamped beside it */
        int n = onoff ? 2 : nseg, idx = onoff ? (val > 0.5f ? 0 : 1) : (int)(val + 0.5f);
        float k = room / 40.f; if (k > 2.2f) k = 2.2f;
        toggle(cx, cy, n == 3 && idx == 1 ? 0 : idx == 0 ? -1 : 1, k);
        for (int i = 0; i < n; i++) {
            char m[4];
            if (onoff) snprintf(m, sizeof m, "%s", i ? "0" : "1");
            else snprintf(m, sizeof m, "%.1s", seg[i]);
            int my = cy + (n == 3 ? i - 1 : i ? 1 : -1) * (int)(14 * k) - (int)(FONT_CH * 0.4f);
            stamp_ink(cx + (int)(14 * k), my, ink, 0.8f, 0, m);
        }
        const char *sv = onoff ? (val > 0.5f ? "ON" : "OFF") : seg[idx < 0 ? 0 : idx >= nseg ? nseg - 1 : idx];
        if (onoff) {
            /* and its lamp */
            int lx = x + (w - 24 - stamp_w(sv, CELL_T, 1)) / 2;
            lamp(lx + 8, vy + 11, 7, on ? C_ACCENT : C_PLAY, val > 0.5f && !off);
            stamp_ink(lx + 24, vy, ink, CELL_T, 1, sv);
        } else tape_c(x, w, vy, vc, sv);
        return;
    }
    /* a knob: a selector for a list of choices, else a pot (from the middle when it goes either way).
     * In three sizes, as on the pedals: the big one for what a column is mostly for, the small ones for trims */
    int size = knob_size(id), n = 0, big = (int)(room / 2 / 1.27f), wr = (int)((w / 2 - 6) / 1.3f);
    if (big > wr) big = wr;
    if (big > 54) big = 54;
    int kr = size == 2 ? big : size == 1 ? big * 9 / 10 : big * 3 / 4;
    float t = (val - d->min) / (d->max - d->min); t = t < 0 ? 0 : t > 1 ? 1 : t;
    if (d->kind == K_ENUM) { n = (int)(d->max - d->min) + 1; if (n > 12) n = 0; }   /* (too many for dots) */
    knob(cx, cy, kr, t, d->min < 0 && d->max > 0, n, off, size > 0);
    const MoveState *mv = id == P_MV1_DEPTH ? &trk(G.sel)->mv[0] : id == P_MV2_DEPTH ? &trk(G.sel)->mv[1] : id == P_FMV_DEPTH ? &G.eng.fmv : NULL;
    if (mv && !off) {
        /* where the move is now: a light going round outside the knob, from the middle */
        float m = 0.5f + 0.5f * mv->out * val, a = KNOB_A0 + KNOB_SPAN * m, rr = kr * 1.42f + 3;
        disc(cx + (int)lroundf(rr * cosf(a)), cy + (int)lroundf(rr * sinf(a)), 4.f, tex_disc, C_ACCENT, 255);
    }
    if (seg) snprintf(v, sizeof v, "%s", seg[(int)(val + 0.5f) < nseg ? (int)(val + 0.5f) : 0]);
    else grid_value(id, v, sizeof v);
    tape_c(x, w, vy, vc, v);
}

/* a one-screen page: its columns, on one screen or two (GBREAK), the one with the selected control showing */
void draw_grid(int x0, int w, int y0, int y1)
{
    int pg = G.page, cur = PAGE_ROWS[pg][G.sel_row[pg]];
    const int *g = GRID[pg];
    int brk = -1, end = 0, first = 0, last;
    for (; g[end] != ROW_END; end++) if (g[end] == GBREAK) brk = end;
    last = end;
    if (brk >= 0) {
        int two = 0;
        for (int i = brk; i < end; i++) two |= g[i] == cur;
        if (two) first = brk + 1; else last = brk;
        /* what the other screen has, along the bottom */
        char m[120]; snprintf(m, sizeof m, "%s", two ? "UP:" : "DOWN:");
        for (int i = two ? 0 : brk; i < (two ? brk : end); i++)
            if (g[i] <= GCOL(0)) { char t[48]; snprintf(t, sizeof t, GRID_TITLE[GCOL(0) - g[i]], G.sel + 1); size_t l = strlen(m); snprintf(m + l, sizeof m - l, "  %s", t); }
        float ts = fit_ts(m, 0.8f, w - 60, 1);
        y1 -= 28;
        stamp(x0 + 2, y1 + 5, ts, 1, m);
        lamp(x0 + w - 34, y1 + 14, 6, C_ACCENT, !two); lamp(x0 + w - 12, y1 + 14, 6, C_ACCENT, two);
    }
    int ncol = 0;
    for (int i = first; i < last; i++) ncol += g[i] <= GCOL(0);
    int gap = 12, cw = (w - (ncol - 1) * gap) / (ncol ? ncol : 1), th = 34, c = -1, r = 0, rh = 0;
    for (int i = first; i < last; i++) {
        int id = g[i], x = x0 + c * (cw + gap), y = y0 + th + r * rh;
        if (id <= GCOL(0)) {
            c++; r = 0; x += cw + gap;
            int rows = 0;
            for (int j = i + 1; j < last && g[j] > GCOL(0); j++) { rows++; if (g[j] == GPAIR) j += 2; }
            rh = (y1 - y0 - th) / (rows < 3 ? 3 : rows);
            char t[48]; snprintf(t, sizeof t, GRID_TITLE[GCOL(0) - id], G.sel + 1);
            stamp(x + 2, y0 + 1, fit_ts(t, CELL_T, cw - 4, 2), 2, t);
            fill(x, y0 + th - 9, cw, 1, INK, 110);
            fill(x, y0 + th - 8, cw, 1, INK_LIGHT, 150);
            continue;
        }
        if (id == GPAIR) {
            int a = g[++i], b = g[++i], hw = (cw - 6) / 2;
            grid_cell(x + 2, y, hw - 2, rh - 8, a, a == cur);
            grid_cell(x + cw - hw, y, hw - 2, rh - 8, b, b == cur);
        } else grid_cell(x + 2, y, cw - 4, rh - 8, id, id == cur);
        r++;
    }
}
