/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Drawing: the metal, lamps and lettering, and the lanes of both screens.
 */
#include "app.h"
#include "font_data.h"

/* ----------------------------------------------------------- drawing */

void col(Uint32 c, Uint8 a) { SDL_SetRenderDrawColor(G.ren, c >> 16, (c >> 8) & 255, c & 255, a); }
void fill(int x, int y, int w, int h, Uint32 c, Uint8 a) { SDL_Rect r = { x, y, w, h }; col(c, a); SDL_RenderFillRect(G.ren, &r); }

static uint32_t hash32(uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352d; x ^= x >> 15; x *= 0x846ca68b; x ^= x >> 16;
    return x;
}

/* lettering on the metal: capitals, in solid black, dead straight, so it can be read at arm's length */
static int stamp_cw(float sc, int sp) { return (int)(FONT_CW * sc) + sp; }
int stamp_w(const char *s, float sc, int sp) { return (int)strlen(s) * stamp_cw(sc, sp) - sp; }
int stamp_ink(int x, int y, Uint32 ink, float sc, int sp, const char *s)
{
    char ch[2] = { 0, 0 };
    int cw = stamp_cw(sc, sp);
    for (int i = 0; s[i]; i++) { ch[0] = (char)toupper((unsigned char)s[i]); text(x + i * cw, y, ink, sc, ch); }
    return stamp_w(s, sc, sp);
}
int stamp(int x, int y, float sc, int sp, const char *s) { return stamp_ink(x, y, INK, sc, sp, s); }

/* a window let into the metal: dark, its upper edge in shadow, its lower edge lit */
void well(int x, int y, int w, int h, Uint32 c)
{
    fill(x - 1, y - 1, w + 2, h + 2, 0x050607, 255);
    fill(x, y, w, h, c, 255);
    fill(x - 1, y + h + 1, w + 2, 1, INK_LIGHT, 140);
    fill(x + w + 1, y, 1, h + 1, INK_LIGHT, 70);
}

/* the lamps: a jewel lens with Fresnel rings, dull copper when off; lit, it glows in its colour */
SDL_Texture *tex_glow, *tex_disc, *tex_lens, *tex_knob;
/* a Fairfield-style knob: a glossy black dome with one bright curved reflection, on a finely
 * knurled skirt (the pointer, a teardrop nub, is drawn with it) */
void make_knob(void)
{
    enum { N = 128 };
    Uint32 *px = malloc(N * N * 4);
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            float dx = (x + 0.5f - N / 2.f) / (N / 2.f), dy = (y + 0.5f - N / 2.f) / (N / 2.f), d = sqrtf(dx * dx + dy * dy);
            float aa = d > 1 ? 0 : d > 0.975f ? (1 - d) / 0.025f : 1;
            float v;
            if (d > 0.84f) {
                /* the skirt: fine ridges, lit from above */
                float ang = atan2f(dy, dx), ridge = 0.5f + 0.5f * cosf(ang * 64.f);
                v = 0x14 + 0x16 * ridge - 12.f * dy;
            } else if (d > 0.79f) v = 0x08;                     /* the step up to the dome */
            else {
                /* the dome: darker to its edge, a curved band of light across its top, and a
                 * faint one from below */
                float u = d / 0.79f;
                v = 0x16 + 0x0a * (1 - u * u);
                float band = dy + 0.42f + 0.55f * dx * dx;          /* a curve, bowed down at the sides */
                float hl = expf(-band * band * 70.f) * (1.f - fabsf(dx) * 1.1f);
                if (hl < 0) hl = 0;
                v += 175.f * hl;
                float lo = dy - 0.55f + 0.5f * dx * dx;
                v += 22.f * expf(-lo * lo * 60.f) * (1.f - fabsf(dx));
            }
            int iv = v < 0 ? 0 : v > 255 ? 255 : (int)v;
            px[y * N + x] = (Uint32)(aa * 255) << 24 | (Uint32)(iv << 16 | iv << 8 | (iv + 3 > 255 ? 255 : iv + 3));
        }
    tex_knob = SDL_CreateTexture(G.ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, N, N);
    if (tex_knob) { SDL_UpdateTexture(tex_knob, NULL, px, N * 4); SDL_SetTextureBlendMode(tex_knob, SDL_BLENDMODE_BLEND); }
    free(px);
}
void make_lamps(void)
{
    enum { N = 64 };
    Uint32 *px = malloc(N * N * 4);
    for (int k = 0; k < 3; k++) {
        for (int y = 0; y < N; y++)
            for (int x = 0; x < N; x++) {
                float dx = (x + 0.5f - N / 2.f) / (N / 2.f), dy = (y + 0.5f - N / 2.f) / (N / 2.f), d = sqrtf(dx * dx + dy * dy);
                float a;
                int v = 255;
                if (k == 0) { a = d >= 1 ? 0 : (1 - d) * (1 - d); }
                else {
                    a = d > 1 ? 0 : d > 1 - 2.f / N * 1.5f ? (1 - d) / (2.f / N * 1.5f) : 1;
                    if (k == 2) {
                        /* the rings, and a highlight up and to the left */
                        float ring = 0.78f + 0.22f * cosf(d * 26.f);
                        float hl = expf(-((dx + 0.35f) * (dx + 0.35f) + (dy + 0.4f) * (dy + 0.4f)) * 18.f);
                        float vv = ring * (0.75f + 0.25f * (1 - d)) + hl * 0.6f;
                        v = (int)(255 * (vv > 1 ? 1 : vv));
                    }
                }
                px[y * N + x] = (Uint32)(a * 255) << 24 | (Uint32)v << 16 | (Uint32)v << 8 | (Uint32)v;
            }
        SDL_Texture *t = SDL_CreateTexture(G.ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, N, N);
        SDL_UpdateTexture(t, NULL, px, N * 4);
        SDL_SetTextureBlendMode(t, k == 0 ? SDL_BLENDMODE_ADD : SDL_BLENDMODE_BLEND);
        if (k == 0) tex_glow = t; else if (k == 1) tex_disc = t; else tex_lens = t;
    }
    free(px);
}
void disc(int cx, int cy, float r, SDL_Texture *t, Uint32 c, Uint8 a)
{
    if (!t) return;
    SDL_Rect d = { (int)(cx - r), (int)(cy - r), (int)(2 * r + 0.5f), (int)(2 * r + 0.5f) };
    SDL_SetTextureColorMod(t, c >> 16, (c >> 8) & 255, c & 255);
    SDL_SetTextureAlphaMod(t, a);
    SDL_RenderCopy(G.ren, t, NULL, &d);
}
Uint32 mixc(Uint32 a, Uint32 b, float t)
{
    int r = (int)(((a >> 16) & 255) * (1 - t) + ((b >> 16) & 255) * t), g = (int)(((a >> 8) & 255) * (1 - t) + ((b >> 8) & 255) * t),
        bl = (int)((a & 255) * (1 - t) + (b & 255) * t);
    return (Uint32)(r << 16 | g << 8 | bl);
}
void lamp(int cx, int cy, int r, Uint32 c, int lit)
{
    disc(cx, cy + 1, r + 2.5f, tex_disc, INK_LIGHT, 160);   /* the bezel's lit lower edge */
    disc(cx, cy, r + 2.f, tex_disc, 0x0c0d0f, 255);
    if (lit) {
        disc(cx, cy, r * 4.f, tex_glow, c, 90);
        disc(cx, cy, r, tex_lens, mixc(c, 0xffffff, 0.25f), 255);
        disc(cx, cy, r * 1.8f, tex_glow, c, 160);
    } else disc(cx, cy, r, tex_lens, 0x6a4a34, 255);           /* unlit: dull copper */
}
/* a ring of small LEDs round a lamp: lit up to how far through it is */
static void lamp_ring(int cx, int cy, float rr, int n, float frac, Uint32 c, int lit)
{
    int upto = (int)(frac * n + 0.5f);
    for (int i = 0; i < n; i++) {
        float a = -1.5707963f + 6.2831853f * i / n;
        int x = cx + (int)lroundf(rr * cosf(a)), y = cy + (int)lroundf(rr * sinf(a));
        if (lit && i < upto) { disc(x, y, 7.f, tex_glow, c, 120); disc(x, y, 2.6f, tex_disc, mixc(c, 0xffffff, 0.3f), 255); }
        else disc(x, y, 2.4f, tex_disc, 0x34302c, 255);
    }
}

/* the board and the two plates, made once: grainy board, speckled metal, rounded corners */
SDL_Texture *tex_bg, *tex_pop;
static void make_tex(SDL_Texture **t, const Uint32 *px, int w, int h)
{
    *t = SDL_CreateTexture(G.ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (*t) { SDL_UpdateTexture(*t, NULL, px, w * 4); SDL_SetTextureBlendMode(*t, SDL_BLENDMODE_BLEND); }
}
void make_bg(void)
{
    Uint32 *px = malloc((size_t)SW * SH * 4);
    if (!px) return;
    for (int y = 0; y < SH; y++)
        for (int x = 0; x < SW; x++) {
            uint32_t h = hash32((uint32_t)(y * SW + x) * 2654435761u);
            int v = 0x15 + (int)(h & 3);
            px[y * SW + x] = 0xff000000u | (Uint32)(v << 16 | (v + 1) << 8 | (v + 6));
        }
    static const int pl[2][2] = { { PLATE_H_Y, PLATE_H_B }, { PLATE_A_Y, PLATE_A_B } };
    for (int k = 0; k < 3; k++) {
        /* the header's plate, the lanes', and (drawn into its own picture) the pop-up's */
        if (k == 2) {
            make_tex(&tex_bg, px, SW, SH);
            free(px); px = malloc((size_t)POP_W * POP_H * 4);
            if (!px) return;
        }
        int pop = k == 2, stride = pop ? POP_W : SW, rows = pop ? POP_H : SH;
        int x0 = pop ? 0 : 8, w = pop ? POP_W : SW - 16, y0 = pop ? 0 : pl[k][0], hh = pop ? POP_H : pl[k][1] - pl[k][0], rr = 10;
        if (pop) for (int i = 0; i < POP_W * POP_H; i++) px[i] = 0;
        for (int y = y0; y < y0 + hh; y++)
            for (int x = x0; x < x0 + w; x++) {
                int dx = x < x0 + rr ? x0 + rr - x : x >= x0 + w - rr ? x - (x0 + w - rr - 1) : 0;
                int dy = y < y0 + rr ? y0 + rr - y : y >= y0 + hh - rr ? y - (y0 + hh - rr - 1) : 0;
                if (dx * dx + dy * dy > rr * rr) continue;
                uint32_t hsh = hash32((uint32_t)(y * 7919 + x * 104729 + k));
                int v = 0xb6 + (int)(hsh % 22) - 11;            /* the blast's speckle */
                if ((hsh >> 8) % 97 == 0) v -= 38;              /* a pit here and there */
                /* a little cloudy, as blasted metal is */
                v += (int)(5.f * sinf(x * 0.013f + y * 0.007f) * cosf(y * 0.011f - x * 0.004f));
                v += (int)(8.f * (1.f - (float)(y - y0) / hh));
                v += x - x0 < 2 || y - y0 < 2 ? 22 : (x0 + w - x <= 3 || y0 + hh - y <= 3) ? -45 : 0;
                v = v < 0 ? 0 : v > 255 ? 255 : v;
                px[y * stride + x] = 0xff000000u | (Uint32)(v << 16 | v << 8 | (v + 2 > 255 ? 255 : v + 2));
            }
        for (int y = y0 + hh; y < y0 + hh + 3 && y < SH; y++)
            for (int x = x0 + 4; x < x0 + w + 2 && x < stride; x++) if (y < rows) px[y * stride + x] = 0xff0a0b0e;
    }
    make_tex(&tex_pop, px, POP_W, POP_H);
    free(px);
}

/* the font at one size, scaled down from the big atlas once, each dot the average of what it covers (scaled as it is
 * drawn, whole rows and columns of a letter are left out and its thin strokes go) */
static SDL_Texture *font_at(int cw, int ch)
{
    static struct { int cw, ch; SDL_Texture *t; } have[24];
    int n = 0;
    for (; n < 24 && have[n].t; n++) if (have[n].cw == cw && have[n].ch == ch) return have[n].t;
    if (n == 24) return have[0].t;
    Uint32 *px = malloc((size_t)cw * FONT_COUNT * (size_t)ch * 4);
    if (!px) return have[0].t;
    const int sw = FONT_CW * FONT_X, sh = FONT_CH * FONT_X;
    float kx = (float)sw / cw, ky = (float)sh / ch;
    for (int g = 0; g < FONT_COUNT; g++)
        for (int y = 0; y < ch; y++)
            for (int x = 0; x < cw; x++) {
                float x0 = x * kx, x1 = x0 + kx, y0 = y * ky, y1 = y0 + ky, sum = 0;
                for (int j = (int)y0; j < sh && j < y1; j++)
                    for (int i = (int)x0; i < sw && i < x1; i++)
                        sum += (fminf(x1, i + 1) - fmaxf(x0, i)) * (fminf(y1, j + 1) - fmaxf(y0, j)) * font_atlas[j * FONT_ATLAS_W + g * sw + i];
                float a = sum / (kx * ky) * 1.3f;   /* (a little heavier: a thin stroke is still solid) */
                px[y * cw * FONT_COUNT + g * cw + x] = (Uint32)(a > 255 ? 255 : a) << 24 | 0xFFFFFF;
            }
    SDL_Texture *t = SDL_CreateTexture(G.ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, cw * FONT_COUNT, ch);
    if (t) { SDL_UpdateTexture(t, NULL, px, cw * FONT_COUNT * 4); SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND); }
    free(px);
    have[n].cw = cw; have[n].ch = ch; have[n].t = t;
    return t;
}

int text(int x, int y, Uint32 c, float scale, const char *s)
{
    int cw = (int)(FONT_CW * scale), ch = (int)(FONT_CH * scale), x0 = x;
    SDL_Texture *t = font_at(cw, ch);
    SDL_SetTextureColorMod(t, c >> 16, (c >> 8) & 255, c & 255);
    for (; *s; s++) {
        int g = (unsigned char)*s - FONT_FIRST;
        if (g < 0 || g >= FONT_COUNT) g = '?' - FONT_FIRST;
        if (g) {
            SDL_Rect src = { g * cw, 0, cw, ch }, dst = { x, y, cw, ch };
            SDL_RenderCopy(G.ren, t, &src, &dst);
        }
        x += cw;
    }
    return x - x0;
}

void textf(int x, int y, Uint32 c, float sc, const char *fmt, ...)
{
    char b[256]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    text(x, y, c, sc, b);
}

void text_right(int xr, int y, Uint32 c, float sc, const char *s)
{
    text(xr - (int)(strlen(s) * FONT_CW * sc), y, c, sc, s);
}

void fit(char *out, size_t sz, const char *s, int maxch)
{
    int n = (int)strlen(s);
    if (n <= maxch) snprintf(out, sz, "%s", s);
    else snprintf(out, sz, "%.*s...", maxch - 3, s);
}

static void update_peaks(int k)
{
    Track *t = trk(k);
    Uint32 now = SDL_GetTicks();
    if (t->version == G.pk_version[k] && t->len == G.pk_len[k]) return;
    if (now - G.pk_time[k] < 70 && t->len == G.pk_len[k]) return;
    G.pk_version[k] = t->version; G.pk_len[k] = t->len; G.pk_time[k] = now;
    int len = t->len;
    for (int c = 0; c < LANE_W; c++) {
        long a = (long)c * len / LANE_W, b = (long)(c + 1) * len / LANE_W;
        if (b <= a) b = a + 1;
        long step = (b - a) / 48; if (step < 1) step = 1;
        float m = 0;
        for (long i = a; i < b && i < len; i += step) {
            float l = fabsf(t->buf[2 * i]), r = fabsf(t->buf[2 * i + 1]);
            if (l > m) m = l;
            if (r > m) m = r;
        }
        G.peak[k][c] = m;
    }
}

static void fmt_time(char *o, size_t sz, double s) { snprintf(o, sz, "%d:%04.1f", (int)(s / 60), fmod(s, 60)); }

/* a scatter setting's track (or the master's) settings, as a track's, and
 * which of them it is (-1: not a scatter setting) */
int sc_view(int id, float *tp)
{
    if (id >= P_SC_MODE && id <= P_SC_ATTACK) { memcpy(tp, trk(G.sel)->p, sizeof(float) * P_TRACK_N); return id; }
    if (id >= P_MSC_MODE && id <= P_MSC_ATTACK) { msc_params(G.eng.p, tp); return P_SC_MODE + (id - P_MSC_MODE); }
    return -1;
}

void value_str(int id, char *o, size_t sz)
{
    float stp[P_TRACK_N]; int sid = sc_view(id, stp);
    const ParamDesc *d = &PD[id]; float v = *pp(id);
    switch (d->kind) {
    case K_ENUM:
        /* following the input, a rate is how long it takes to let go */
        if ((id == P_MV1_RATE || id == P_MV2_RATE || id == P_FMV_RATE) && (int)*pp(id - 1) == MV_FOLLOW) {
            float s = mv_release((int)v);
            if (s < 1) snprintf(o, sz, "%.0f ms", s * 1000); else snprintf(o, sz, "%.1f s", s);
        } else snprintf(o, sz, "%s", d->labels[(int)v]);
        break;
    case K_PCT:
        if ((id == P_VERB_SIZE || id == P_VERB_DAMP || id == P_VERB_DIFF) && G.eng.p[P_VERB_TYPE] < 1.5f)
            snprintf(o, sz, "(fixed on the exact Bloom)");
        else if (id == P_DLY_TONE) snprintf(o, sz, "%.0f%%  (%.1f kHz)", v * 100, powf(16.f, v));
        else if (sid == P_SC_AMOUNT && stp[P_SC_TRIG] >= 0.5f) snprintf(o, sz, "%.0f%%  (Random only)", v * 100);
        else if (sid == P_SC_EVOLVE && v < 0.005f) snprintf(o, sz, "Off  (the pattern repeats)");
        else if (sid == P_SC_EVOLVE) snprintf(o, sz, "%.0f%%  of the steps change each time round", v * 100);
        else if (id == P_MSC_FB && v < 0.005f) snprintf(o, sz, "Off  (cuts up the mix as it is)");
        else if (id == P_MSC_FB) snprintf(o, sz, "%.0f%%  (cuts up its own output too)", v * 100);
        else if (id == P_GLUE && v < 0.005f) snprintf(o, sz, "Off");
        else if (id == P_GLUE) snprintf(o, sz, "%.0f%%  (holding %.1f dB now)", v * 100, G.eng.glue.gr);
        else if (id == P_VOLUME && v > 1.001f) snprintf(o, sz, "%.0f%%  (warm soft clip if it would distort)", v * 100);
        else snprintf(o, sz, d->min < 0 ? "%+.0f%%" : "%.0f%%", v * 100);
        break;
    case K_SEND:
        if (v < 0.005f) snprintf(o, sz, "Off  (dry, past the FX)");
        else if (v > 0.995f) snprintf(o, sz, "100%%  (all through the FX)");
        else snprintf(o, sz, "%.0f%%  (the rest dry)", v * 100);
        break;
    case K_SEC:
        if (G.eng.p[P_VERB_TYPE] < 1.5f) snprintf(o, sz, "%s (fixed on the exact Bloom)", G.eng.p[P_VERB_TYPE] < 0.5f ? "8 s" : "7 s");
        else snprintf(o, sz, "%.1f s", v);
        break;
    case K_HZ:
        if ((id == P_DLY_LOWCUT || id == P_VERB_LOWCUT) && v < 20.5f) snprintf(o, sz, "Off");
        else if (id == P_VERB_HICUT && v > 15999.f) snprintf(o, sz, "Off");
        else if (v >= 1000.f) snprintf(o, sz, "%.1f kHz", v / 1000.f);
        else if (v < 10.f) snprintf(o, sz, "%.2f Hz", v);
        else snprintf(o, sz, "%.0f Hz", v);
        break;
    case K_PAN:
        if (fabsf(v) < 0.005f) snprintf(o, sz, "Center");
        else snprintf(o, sz, "%s %.0f", v < 0 ? "Left" : "Right", fabsf(v) * 100);
        break;
    case K_DECAY:
        if (v < 0.0001f) snprintf(o, sz, "Off  (layers add up)");
        else if (trk(G.sel)->p[P_DECAY_MODE] > 1.5f) snprintf(o, sz, "%.*f%% per pass  (wear)", v < 0.01f ? 2 : 1, v * 100);
        else snprintf(o, sz, "%.*f%% per pass  (%.2f dB)", v < 0.01f ? 2 : 1, v * 100, 20 * log10f(1 - v));
        break;
    case K_LOOPPOS: { char t[32]; fmt_time(t, sizeof t, v * trk(G.sel)->len / CD_SR); snprintf(o, sz, "%s  (%.1f%%)", t, v * 100); } break;
    case K_ST: snprintf(o, sz, "%+.0f st  x%.3f", v, eng_rate(trk(G.sel)->p, 0)); break;
    case K_CENTS: snprintf(o, sz, "%+.0f ct", v); break;
    case K_BPM: snprintf(o, sz, "%.1f BPM  (START+L2 taps it)", v); break;
    case K_TFILT: {
        char f[16]; float hz = eng_tfilt_hz(v);
        if (hz >= 1000.f) snprintf(f, sizeof f, "%.1f kHz", hz / 1000); else snprintf(f, sizeof f, "%.0f Hz", hz);
        if (fabsf(v) < 0.005f) snprintf(o, sz, "Off  (left: low-pass, right: high-pass)");
        else snprintf(o, sz, "%s %s", v < 0 ? "LP" : "HP", f);
        break;
    }
    case K_DB: snprintf(o, sz, "%.0f dB", v); break;
    case K_GAIN: snprintf(o, sz, "%+.0f dB", v); break;
    case K_MS:
        if (id == P_DUB_ALIGN) snprintf(o, sz, "%+.0f ms%s", v, v == 0 ? "  (auto)" : v > 0 ? "  (earlier)" : "  (later)");
        else if (id == P_VERB_PRE) snprintf(o, sz, v < 0.5f ? "Off" : "%.0f ms", v);
        else if (id == P_CLOCK_OFS) snprintf(o, sz, "%+.0f ms%s", v, v == 0 ? "" : v > 0 ? "  (loops earlier)" : "  (loops later)");
        else if (sid == P_SC_ATTACK)
            snprintf(o, sz, "%.0f ms%s", v, v <= 4 ? "  (takes the click off the cuts)" : v <= 20 ? "  (soft cuts)" : "  (each cut swells in)");
        else if (id == P_DLY_TIME && G.eng.p[P_DLY_SYNC] > 0.5f) snprintf(o, sz, "(synced)");
        else snprintf(o, sz, "%.0f ms", v);
        break;
    case K_INT:
        if (id == P_BITS && v >= 16) snprintf(o, sz, "16 (off)");
        else if (sid == P_SC_VAR) snprintf(o, sz, "%.0f  (SELECT+R1: the next)", v);
        else if ((sid == P_SC_HITS || sid == P_SC_STEPS || sid == P_SC_ROT) && stp[P_SC_TRIG] < 0.5f)
            snprintf(o, sz, "%.0f  (Euclidean only)", v);
        else if (sid == P_SC_STEPS && v < 0.5f) snprintf(o, sz, "a bar (%d)", sc_bar_steps(stp, (int)G.eng.p[P_BEATS]));
        else if (sid == P_SC_HITS) snprintf(o, sz, "%d of %d", (int)fminf(v, (float)sc_cycle(stp, (int)G.eng.p[P_BEATS])),
                                            sc_cycle(stp, (int)G.eng.p[P_BEATS]));
        else if (id == P_DOWNS && v <= 1) snprintf(o, sz, "1 (off)");
        else snprintf(o, sz, "%.0f", v);
        break;
    }
}

const char *track_state(int k, Uint32 *c)
{
    Track *t = trk(k);
    Uint32 now = SDL_GetTicks();
    if (t->rec_state == ST_REC) { *c = C_REC; return t->stop_cyc > 0 ? "REC>|" : "REC"; }
    if (t->rec_state == ST_ARMED) { *c = (now / 300) & 1 ? C_REC : C_DIM; return "ARMED"; }
    if (t->later.on >> LT_PLAY & 1) { *c = (now / 300) & 1 ? C_PLAY : C_DIM; return t->playing ? ">STOP" : ">PLAY"; }
    if (t->overdub) { *c = C_DUB; return "DUB"; }
    if (t->playing && eng_track_synced(&G.eng, k) && !G.eng.tr.running) { *c = C_ACCENT; return "WAIT"; }
    if (t->playing) { *c = C_PLAY; return t->p[P_MUTE] > 0.5f ? "MUTE" : "PLAY"; }
    if (t->len > 0) { *c = C_DIM; return "STOP"; }
    *c = C_DIM; return "EMPTY";
}

/* the loudest of a few frames from src on, wrapping round the loop */
static float seq_peak(const Track *t, int ls, int L, double src, double span)
{
    float m = 0;
    int nn = span > 24 ? 24 : span < 1 ? 1 : (int)span;
    for (int i = 0; i < nn; i++) {
        long q = (long)(src - ls + span * i / nn) % L; if (q < 0) q += L;
        q += ls; if (q >= t->len) continue;
        float l = fabsf(t->buf[2 * q]), r = fabsf(t->buf[2 * q + 1]);
        if (l > m) m = l;
        if (r > m) m = r;
    }
    return m;
}

/* the SEQ tab: track k's steps in the bar it's playing, what the pattern
 * does at each and where it is */
static void draw_seq_lane(int k, int y)
{
    Track *t = trk(k);
    int on = k == G.sel, beats = (int)G.eng.p[P_BEATS]; if (beats < 1) beats = 1;
    well(LANE_X, y, LANE_W, LANE_H, on ? C_PANEL2 : C_PANEL);
    int spb = sc_bar_steps(t->p, beats), n = spb, ls = 0, L = 0;
    if (t->len > 1 && t->rec_state != ST_REC) {
        int le; eng_play_range(&G.eng, k, &ls, &le);
        double bar = t->synced && t->cyc_rec > 0 ? t->cyc_rec : 0;
        L = le - ls;
        if (L > 0) n = sc_steps(t->p, L, bar, beats);
    }
    double SL = L > 0 ? (double)L / n : 0;
    int live = t->playing && t->sc_pos_i >= 0;
    int st = live ? t->sc_step_i : -1;
    long g0 = live ? t->sc_pass_i * n : 0;
    /* a bar's steps (at least 4, or the loop's, when they're long), up to 64 */
    int grp = spb >= 4 ? spb : n < 4 ? n : 4;
    if (grp > 64) grp = 64;
    int b0 = st >= 0 ? st / grp * grp : 0, cnt = n - b0 < grp ? n - b0 : grp;
    double step_beats = beats / sc_bar_stepsf(t->p, beats);
    int mode = (int)t->p[P_SC_MODE], cw = LANE_W / (cnt > 0 ? cnt : 1);
    float sc = cw >= 40 ? 0.6f : 0.5f;
    for (int j = 0; j < cnt; j++) {
        int idx = b0 + j, hit, slice, rev, rep, mute; double where;
        sc_decide(t->p, k, g0 + idx, idx, n, beats, &hit, &slice, &where, &rev, &rep, &mute);
        int x = LANE_X + j * cw, cy = y + 20, ch = LANE_H - 26;
        double sb = idx * step_beats;   /* the steps that start on a beat (a bar line brighter) */
        if (fabs(sb - floor(sb + 0.5)) < 1e-6) {
            int bar_line = ((long)floor(sb + 0.5)) % beats == 0;
            fill(x, y + 4, 2, 8, bar_line ? C_TEXT : C_DIM, 200);
        }
        /* the step first: a hit filled and topped in the accent, the others a thin
         * line; the audio only faintly under it */
        Uint32 c = hit ? C_ACCENT : C_WAVE;
        int a = mode == SC_OFF ? 0 : mute ? 0 : hit ? 70 : 16;
        fill(x + 2, cy, cw - 4, ch, C_BG, 255);
        if (a) fill(x + 2, cy, cw - 4, ch, c, (Uint8)a);
        if (mode != SC_OFF && !mute) fill(x + 2, cy, cw - 4, hit ? 4 : 2, c, hit ? 255 : 110);
        if (L > 1 && !mute) {
            /* the audio it plays there: its own, or the slice the pattern puts
             * there (repeated, reversed, cut short by the gate) */
            int ww = cw - 4, mid = cy + ch / 2;
            double piece = SL / (rep > 0 ? rep : 1);
            float gate = mode == SC_OFF ? 1.f : t->p[P_SC_GATE];
            col(mode == SC_OFF || !hit ? C_WAVE : C_TEXT, mode == SC_OFF ? 90 : hit ? 70 : 55);
            for (int px = 0; px < ww; px++) {
                double f = (px + 0.5) * SL / ww, f2 = mode == SC_OFF ? f : fmod(f, piece);
                if (mode != SC_OFF && gate < 0.999f && f2 / piece >= gate) continue;
                double off = mode != SC_OFF && rev ? piece - f2 : f2;
                double src = mode == SC_OFF ? ls + idx * SL + f
                           : where >= 0 ? ls + fmod(where * L + off, (double)L) : ls + slice * SL + off;
                float pk = seq_peak(t, ls, L, src, SL / ww);
                int hh = (int)(sqrtf(pk) * (ch / 2 - 1));
                SDL_RenderDrawLine(G.ren, x + 2 + px, mid - hh, x + 2 + px, mid + hh);
            }
        }
        if (idx == st) { fill(x + 2, cy - 6, cw - 4, 4, C_TEXT, 255); fill(x + 2, cy + ch + 2, cw - 4, 2, C_TEXT, 255); }
        /* what it does there */
        char gl[12] = "";
        if (mode != SC_OFF && !mute) {
            if (where >= 0) snprintf(gl, sizeof gl, "~");
            else if (slice != idx) snprintf(gl, sizeof gl, "%d", slice + 1);
            if (rep > 1) { size_t l = strlen(gl); snprintf(gl + l, sizeof gl - l, "x%d", rep); }
            if (rev) { size_t l = strlen(gl); snprintf(gl + l, sizeof gl - l, "<"); }
        }
        if (gl[0] && (int)(strlen(gl) * FONT_CW * sc) <= cw - 6) {
            int gw = (int)(strlen(gl) * FONT_CW * sc) + 4, gh = (int)(FONT_CH * sc);
            fill(x + 3, cy + 1, gw, gh, hit ? C_ACCENT : C_PANEL2, 230);
            text(x + 5, cy + 1, hit ? C_BG : C_TEXT, sc, gl);
        }
    }
    /* the playhead, where it is in the step */
    if (live && L > 0 && t->pos_i >= ls) {
        double sp = (t->pos_i - ls) / SL - b0;
        if (sp >= 0 && sp < cnt) fill(LANE_X + (int)(sp * cw), y + 14, 2, LANE_H - 16, C_TEXT, 200);
    }
    /* how it's set */
    char info[96];
    static const char *const sn[SC_N] = { "off", "shuffle", "stutter", "reverse", "chop", "scatter", "grain" };
    char pick[40];
    if (t->p[P_SC_TRIG] >= 0.5f) {
        int e = sc_cycle(t->p, beats), h = (int)t->p[P_SC_HITS] < e ? (int)t->p[P_SC_HITS] : e;
        snprintf(pick, sizeof pick, "euclid %d/%d", h, e);
        if ((int)t->p[P_SC_ROT] % e) { size_t l = strlen(pick); snprintf(pick + l, sizeof pick - l, " +%d", (int)t->p[P_SC_ROT] % e); }
    } else snprintf(pick, sizeof pick, "random %.0f%%", t->p[P_SC_AMOUNT] * 100);
    snprintf(info, sizeof info, "%s  %s  %s  var %d%s", sn[mode], pick, L_SCDIV_SHORT[(int)t->p[P_SC_DIV]],
             (int)t->p[P_SC_VAR], n > spb ? (live ? "  (this bar)" : "") : "");
    int iw = (int)(strlen(info) * FONT_CW * 0.65f);
    fill(LANE_X + LANE_W - 10 - iw, y, iw + 10, (int)(FONT_CH * 0.65f) + 2, on ? C_PANEL2 : C_PANEL, 255);
    text_right(LANE_X + LANE_W - 5, y + 1, mode == SC_OFF ? C_DIM : C_TEXT, 0.65f, info);
    if (mode == SC_OFF && on) text(LANE_X + 8, y + 1, C_DIM, 0.65f, "Scatter off: SELECT+L1, or tap SELECT for its settings");
}

/* the SEQ screen: the master scatter's steps in the bar, under the lanes */
void draw_master_seq(int y)
{
    Engine *e = &G.eng;
    float tp[P_TRACK_N]; msc_params(e->p, tp);
    int beats = (int)e->p[P_BEATS]; if (beats < 1) beats = 1;
    int h = MSEQ_H, mode = (int)tp[P_SC_MODE], nb = sc_bar_steps(tp, beats);
    int live = e->msc.pos_ago >= 0 && e->tr.running;
    well(16, y, 76, h, C_PANEL);
    int frz = e->p[P_MSC_FREEZE] >= 0.5f;
    Uint32 stc = mode ? (live ? (frz ? C_DUB : C_PLAY) : C_DIM) : C_DIM;
    const char *sts = mode ? (live ? (frz ? "FROZEN" : "SCATTER") : "WAITS") : "off";
    text(24, y + 2, mode ? C_ACCENT : C_TEXT, 0.75f, "MIX");
    text(24, y + 20, stc, 0.6f, sts);
    well(LANE_X, y, LANE_W, h, C_PANEL);
    int cnt = nb > 64 ? 64 : nb, cw = LANE_W / cnt;
    long g = live ? e->msc.g : -1, g0 = g >= 0 ? g / nb * nb : 0;
    double step_beats = beats / sc_bar_stepsf(tp, beats);
    float sc = cw >= 40 ? 0.6f : 0.5f;
    for (int j = 0; j < cnt; j++) {
        int hit, slice, rev, rep, mute; double where;
        sc_decide(tp, MSC_TRACK, g0 + j, j, nb, beats, &hit, &slice, &where, &rev, &rep, &mute);
        int x = LANE_X + j * cw, cy = y + 8, ch = h - 12;
        double sb = j * step_beats;
        if (fabs(sb - floor(sb + 0.5)) < 1e-6)
            fill(x, y + 1, 2, 5, ((long)floor(sb + 0.5)) % beats == 0 ? C_TEXT : C_DIM, 200);
        int a = mode == SC_OFF ? 40 : mute ? 0 : hit ? 230 : 70;
        fill(x + 2, cy, cw - 4, ch, C_BG, 255);
        if (a) fill(x + 2, cy, cw - 4, ch, hit ? C_ACCENT : C_WAVE, (Uint8)a);
        if (g0 + j == g) fill(x + 2, cy + ch - 3, cw - 4, 3, C_TEXT, 255);
        char gl[12] = "";
        if (mode != SC_OFF && !mute) {
            if (where >= 0) snprintf(gl, sizeof gl, "~");
            else if (slice != j) snprintf(gl, sizeof gl, "%d", slice + 1);
            if (rep > 1) { size_t l = strlen(gl); snprintf(gl + l, sizeof gl - l, "x%d", rep); }
            if (rev) { size_t l = strlen(gl); snprintf(gl + l, sizeof gl - l, "<"); }
        }
        if (gl[0] && (int)(strlen(gl) * FONT_CW * sc) <= cw - 4)
            text(x + (cw - (int)(strlen(gl) * FONT_CW * sc)) / 2, cy + (ch - (int)(FONT_CH * sc)) / 2, hit ? C_BG : C_TEXT, sc, gl);
    }
}

void draw_lane(int k)
{
    Track *t = trk(k);
    int y = LANE_Y + k * LANE_STEP, on = k == G.sel;
    Uint32 sc; const char *st = track_state(k, &sc);
    /* number box */
    /* stamped in the metal: the number, what it's doing, and its lamp in a ring of
     * LEDs that go round as the loop does (dark when nothing's going on) */
    if (on) {
        disc(54, y + LANE_H / 2, 50, tex_glow, C_ACCENT, 24);
        fill(14, y - 2, 80, 2, C_ACCENT, 255); fill(14, y + LANE_H, 80, 2, C_ACCENT, 255); fill(14, y, 2, LANE_H, C_ACCENT, 255);
        fill(LANE_X - 2, y - 2, LANE_W + 4, 2, C_ACCENT, 255); fill(LANE_X - 2, y + LANE_H, LANE_W + 4, 2, C_ACCENT, 255);
        fill(LANE_X + LANE_W, y, 2, LANE_H, C_ACCENT, 255);
    }
    char nb[4]; snprintf(nb, sizeof nb, "%d", k + 1);
    stamp(22, y + 4, 1.5f, 0, nb);
    stamp(22, y + LANE_H - 23, 0.8f, 1, st);
    int lit = sc != C_DIM;
    int ls, le; float frac = 0;
    if (t->rec_state == ST_REC) frac = 1;
    else if (t->len > 1) { eng_play_range(&G.eng, k, &ls, &le); if (le > ls && t->playing) frac = (float)(t->pos_i - ls) / (le - ls); }
    frac = frac < 0 ? 0 : frac > 1 ? 1 : frac;
    /* the lanes fill the screen: the ring under the number, bigger */
    int rcx = 54, rcy = y + LANE_H / 2 + 6, rr = 24, lr = 9;
    lamp_ring(rcx, rcy, rr, 20, frac, sc, lit && (t->playing || t->rec_state == ST_REC));
    lamp(rcx, rcy, lr, sc, lit);
    if ((t->p[P_MUTE] > 0.5f) != ((t->later.on >> LT_MUTE & 1) && (SDL_GetTicks() / 300 & 1))) stamp_ink(72, y + 4, 0xc0140c, 0.9f, 0, "M");
    if (G.xy_on) {
        /* the X/Y mix's gain for this track */
        int bh = LANE_H - 8, gh = (int)(bh * t->xy + 0.5f);
        fill(84, y + 4, 4, bh, C_BG, 255);
        fill(84, y + 4 + bh - gh, 4, gh, C_ACCENT, 255);
    }
    if (G.screen) { draw_seq_lane(k, y); return; }
    /* waveform */
    well(LANE_X, y, LANE_W, LANE_H, on ? C_PANEL2 : C_PANEL);
    int mid = y + LANE_H / 2;
    int tl = t->len;   /* once: the audio thread may finish an erase meanwhile */
    if (tl > 1) {
        update_peaks(k);
        int ls, le; eng_play_range(&G.eng, k, &ls, &le);
        int xs = LANE_X + (int)((long)ls * LANE_W / tl), xe = LANE_X + (int)((long)le * LANE_W / tl);
        Uint32 wc = t->rec_state == ST_REC ? C_REC : t->overdub ? C_DUB : t->p[P_MUTE] > 0.5f ? C_DIM : t->playing ? C_WAVE : C_WAVE_OFF;
        for (int c = 0; c < LANE_W; c++) {
            int x = LANE_X + c, h = (int)(sqrtf(fminf(G.peak[k][c], 1.f)) * (LANE_H / 2 - 3));   /* (a take turned up by Input gain can go past full scale) */
            int inside = t->rec_state == ST_REC || (x >= xs && x < xe);
            col(inside ? wc : C_DIM, inside ? 255 : 70);
            SDL_RenderDrawLine(G.ren, x, mid - h, x, mid + h);
        }
        if (t->rec_state != ST_REC) {
            /* bar lines of a synced take */
            if (eng_track_synced(&G.eng, k) && t->cycles >= 1 && t->cycles <= 32)
                for (int b = 1; b < (int)t->cycles; b++) fill(LANE_X + (int)(LANE_W * b / t->cycles), y, 1, LANE_H, C_DIM, 120);
            if (xs > LANE_X || xe < LANE_X + LANE_W - 2) {
                fill(xs - 1, y, 2, LANE_H, C_ACCENT, 255);
                fill(xe - 1, y, 2, LANE_H, C_ACCENT, 255);
            }
            if (t->p[P_SC_MODE] >= 0.5f && le - ls > CD_XFADE) {
                /* scatter: its slices, and where it reads */
                int L = le - ls - CD_XFADE;
                double bar = t->synced && t->cyc_rec > 0 ? t->cyc_rec : 0;
                int ns = sc_steps(t->p, L, bar, (int)G.eng.p[P_BEATS]);
                if (ns <= 128)
                    for (int j = 0; j <= ns; j++) fill(LANE_X + (int)((ls + (double)L * j / ns) * LANE_W / tl), y + LANE_H - 6, 1, 6, C_ACCENT, 200);
                if (t->playing && t->sc_pos_i >= 0) {
                    int sx = LANE_X + (int)((long)t->sc_pos_i * LANE_W / tl);
                    fill(sx - 1, y, 3, LANE_H, C_ACCENT, 230);
                }
            }
            if (t->playing) {
                int px = LANE_X + (int)((long)t->pos_i * LANE_W / tl);
                fill(px - 1, y, 2, LANE_H, C_TEXT, 230);
            }
        }
        char info[160], len[32];
        if (t->rec_state == ST_REC) {
            char tm[32]; fmt_time(tm, sizeof tm, t->rec_pos / (double)CD_SR);
            snprintf(info, sizeof info, "%s%s", tm, t->stop_cyc > 0 ? "  ends on the bar" : "");
        } else {
            describe_len(len, sizeof len, le - ls, eng_track_synced(&G.eng, k) ? t->cyc_rec : 0);
            float pan = t->p[P_PAN];
            char pn[16];
            if (fabsf(pan) < 0.005f) snprintf(pn, sizeof pn, "C");
            else snprintf(pn, sizeof pn, "%c%.0f", pan < 0 ? 'L' : 'R', fabsf(pan) * 100);
            char fx[128] = "";
            if (t->p[P_FX_SEND] < 0.005f) snprintf(fx, sizeof fx, "dry  ");
            else if (t->p[P_FX_SEND] < 0.995f) snprintf(fx, sizeof fx, "fx %.0f%%  ", t->p[P_FX_SEND] * 100);
            if (t->p[P_VERB_SEND] > 0.005f) { size_t fl = strlen(fx); snprintf(fx + fl, sizeof fx - fl, "rev %.0f%%  ", t->p[P_VERB_SEND] * 100); }
            if (t->p[P_EQ_LOW] != 0 || t->p[P_EQ_MID] != 0 || t->p[P_EQ_HIGH] != 0 || t->p[P_TFILT] != 0) { size_t fl = strlen(fx); snprintf(fx + fl, sizeof fx - fl, "eq  "); }
            if (mv_on(t->p)) { size_t fl = strlen(fx); snprintf(fx + fl, sizeof fx - fl, "moves  "); }
            if (G.xy_on) { size_t fl = strlen(fx); snprintf(fx + fl, sizeof fx - fl, "xy %.0f%%  ", t->xy * 100); }
            if (t->p[P_SC_MODE] >= 0.5f) {
                static const char *const sn[SC_N] = { "", "shuffle", "stutter", "reverse", "euclid", "scatter", "grain" };
                size_t fl = strlen(fx);
                snprintf(fx + fl, sizeof fx - fl, "%s %s  ", sn[(int)t->p[P_SC_MODE]], L_SCDIV_SHORT[(int)t->p[P_SC_DIV]]);
            }
            /* what waits for the bar (the mute's M and PLAY blink) */
            static const struct { int what; const char *s; } lt[] = { { LT_REVERSE, "rev" }, { LT_FX, "fx" }, { LT_VERB, "reverb" }, { LT_SCATTER, "scatter" } };
            for (int i = 0; i < 4; i++)
                if (t->later.on >> lt[i].what & 1) { size_t fl = strlen(fx); snprintf(fx + fl, sizeof fx - fl, ">%s %s  ", lt[i].s, t->later.v[lt[i].what] > 0.f ? "on" : "off"); }
            snprintf(info, sizeof info, "%s%s  %s%s%svol %.0f%%  %s", len, eng_track_synced(&G.eng, k) ? "" : " free",
                     t->p[P_REVERSE] > 0.5f ? "rev " : "", t->bend != 0.f ? "bend " : "", fx, t->p[P_VOLUME] * 100, pn);
        }
        int iw = (int)(strlen(info) * FONT_CW * 0.75f);
        fill(LANE_X + LANE_W - 10 - iw, y + 1, iw + 10, (int)(FONT_CH * 0.75f) + 2, C_BG, 200);
        text_right(LANE_X + LANE_W - 5, y + 2, C_TEXT, 0.75f, info);
    } else {
        const char *m = "";
        if (t->rec_state == ST_ARMED) {
            if (!t->arm_sync) m = "Waiting for signal above threshold...";
            else if (G.eng.tr.following && !G.eng.tr.running) m = "Waiting for MIDI clock (Start)...";
            else m = t->counting ? "Counting in..." : "Starts on the next bar...";
        } else if (on) m = "A records here";
        text(LANE_X + 16, mid - 10, C_DIM, 0.9f, m);
    }
}

/* the rows that aren't settings: their names, and what they show */
const char *row_label(int id)
{
    static const char *const sn[CD_SCENES] = { "Scene 1", "Scene 2", "Scene 3", "Scene 4" };
    return id >= 0 ? PD[id].name : id == ROW_IN_DEV ? "Input device" : id == ROW_OUT_DEV ? "Output device"
         : id == ROW_BUFFER ? "Buffer" : id == ROW_LATENCY ? "Latency test" : id == ROW_ROUTING ? "Routing"
         : id == ROW_FOLDER ? "Save folder" : id == ROW_TEMPO ? "Tempo" : id == ROW_MIDI_DEV ? "MIDI in"
         : row_scene(id) >= 0 ? sn[row_scene(id)] : "Diagnostics";
}

void row_info(int id, char *v, size_t sz, int maxch)
{
    Engine *e = &G.eng;
    char md[200];
    if (G.bio && (id == ROW_IN_DEV || id == ROW_OUT_DEV)) {
        UaStatus a; ua_status(&a);
        int in = id == ROW_IN_DEV, au = in ? a.in_auto : a.out_auto;
        const char *nm = in ? a.in_name : a.out_name;
        char t[200]; snprintf(t, sizeof t, "%s%s", au ? "Auto: " : "", nm[0] ? nm : "none");
        fit(v, sz, t, maxch);
    } else if (id == ROW_IN_DEV) fit(v, sz, G.in_name[0] ? G.in_name : "Auto (USB first, else default)", maxch);
    else if (id == ROW_OUT_DEV) fit(v, sz, G.out_name[0] ? G.out_name : "Auto (USB first, else default)", maxch);
    else if (id == ROW_BUFFER || id == ROW_LATENCY) {
        if (!G.bio) { fit(v, sz, "SDL path: n/a", maxch); return; }
        UaStatus a; ua_status(&a);
        char t[64]; float ms = 0.f; int lt = ua_latency_result(&ms);
        if (id == ROW_BUFFER) snprintf(t, sizeof t, "%s%d (~%.0f ms)", a.buffer_auto ? "Auto " : "", a.buffer, a.latency_ms);
        else if (lt == 2) snprintf(t, sizeof t, "%.1f ms", ms);
        else snprintf(t, sizeof t, "%s", lt == 1 ? "listening..." : lt == -1 ? "no return" : "< > runs it");
        fit(v, sz, t, maxch);
    }
    else if (id == ROW_ROUTING) {   /* the preset; the page itself from the audio pop-up (A is the looper's here) */
        if (!G.bio) { fit(v, sz, "SDL path: n/a", maxch); return; }
        Route r; UarChannels c; route_channels(&c, NULL);
        route_build(&r, &route_r, c.in_ch, c.out_ch, c.in_pair, c.out_pair);
        char t[160];
        snprintf(t, sizeof t, "%s%s  (the page: hold MENU, ROUTING, A)", uar_page_preset_name(&route_page),
                 r.need_trk && r.mix_base < 0 ? ", no mix" : "");
        fit(v, sz, t, maxch);
    }
    else if (row_scene(id) >= 0) {
        int i = row_scene(id);
        if (e->glide.on && e->scene_cur == i && e->scene_req != i) snprintf(v, sz, "coming in: %.0f%%", e->glide.at * 100);
        else snprintf(v, sz, "%s", !e->scene[i].used ? "empty: X keeps the mix" : e->scene_req == i ? "on the next bar..."
                 : e->scene_cur == i ? "last one in  (X, Y)" : "A brings it in");
    }
    else if (id == ROW_FOLDER) fit(v, sz, G.rec_dir, maxch);
    else if (id == ROW_TEMPO) {
        int nfol, lstate; cm_link_status(&nfol, &lstate);
        if (e->tr.linked) snprintf(v, sz, "%s %.2f BPM, %s", e->tr.wifi ? "a leader over Wi-Fi" : "a leading Brick (USB link)", e->tr.bpm, e->tr.running ? "playing" : "stopped");
        else if (e->tr.bpm > 0) snprintf(v, sz, "MIDI clock %.1f BPM, %s%s", e->tr.bpm, e->tr.ext_run ? "playing" : "stopped",
                                         e->tr.following ? "" : "  (not followed)");
        else if (e->tr.cyc > 0) snprintf(v, sz, "bar %.3f s (%s)%s", e->tr.cyc / CD_SR, eng_tempo_bar(e->p) > 0 ? "set tempo" : "first loop",
                                         nfol ? (nfol == 1 ? ", leading a Brick" : ", leading Bricks") : wifi_leads() ? ", leading over Wi-Fi" : "");
        else snprintf(v, sz, "no bar yet: the first synced loop sets it");
    } else if (id == ROW_MIDI_DEV) {
        cm_devices(md, sizeof md);
        fit(v, sz, md[0] ? md : "none (plug in a USB MIDI device)", maxch);
    }
    else snprintf(v, sz, "%s | in %.1f kHz | %d in devs | xrun %u/%u | btn %d | %s",
                  SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "?",
                  e->in_ratio * CD_SR / 1000.0, SDL_GetNumAudioDevices(1), (unsigned)e->overruns, (unsigned)e->underruns, G.last_raw_btn,
                  G.midi_last[0] ? G.midi_last : "no MIDI yet");
}

/* the loading screen: shown once, before the sound, the pads and the last session are there */
void draw_loading(void)
{
    col(C_BG, 255);
    SDL_RenderClear(G.ren);
    fill(354, 330, 12, 72, C_ACCENT, 255);
    text(386, 330, C_TEXT, 3.f, "CONDUIT");
    text((SW - 10 * FONT_CW) / 2, 470, C_DIM, 1.f, "LOADING...");
    SDL_RenderPresent(G.ren);
}
