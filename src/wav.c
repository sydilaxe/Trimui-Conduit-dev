/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "wav.h"
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void put16(uint8_t *p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
static void put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static uint16_t get16(const uint8_t *p) { return p[0] | p[1] << 8; }
static uint32_t get32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

struct WavOut { FILE *f; int bits, rate, ok, raw; uint32_t frames; char path[1024], tmp[1100]; };

static void header(uint8_t *h, int bits, int rate, uint32_t frames)
{
    uint32_t bps = bits / 8, data = frames * 2 * bps;
    memcpy(h, "RIFF", 4); put32(h + 4, 36 + data); memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16); put16(h + 20, bits == 32 ? 3 : 1); put16(h + 22, 2);
    put32(h + 24, rate); put32(h + 28, rate * 2 * bps); put16(h + 32, 2 * bps);
    put16(h + 34, bits); memcpy(h + 36, "data", 4); put32(h + 40, data);
}

WavOut *wav_open(const char *path, int rate, int bits)
{
    WavOut *w = calloc(1, sizeof *w);
    if (!w) return NULL;
    w->bits = bits == 32 ? 32 : 16; w->rate = rate;
    snprintf(w->path, sizeof w->path, "%s", path);
    snprintf(w->tmp, sizeof w->tmp, "%s.part", path);
    w->f = fopen(w->tmp, "wb");
    if (!w->f) { free(w); return NULL; }
    uint8_t h[44]; header(h, w->bits, rate, 0);
    w->ok = fwrite(h, 1, 44, w->f) == 44;
    return w;
}

void wav_raw(WavOut *w) { w->raw = w->bits == 32; }

int wav_append(WavOut *w, const float *st, int frames)
{
    uint32_t bps = w->bits / 8;
    uint8_t chunk[8192];
    int per = (int)(sizeof chunk / (2 * bps));
    for (int i = 0; w->ok && i < frames; i += per) {
        int n = frames - i < per ? frames - i : per;
        for (int j = 0; j < n * 2; j++) {
            float v = st[(size_t)i * 2 + j];
            if (!w->raw) { if (v > 1.f) v = 1.f; else if (v < -1.f) v = -1.f; }
            if (w->bits == 32) memcpy(chunk + j * 4, &v, 4);  /* little-endian targets */
            else put16(chunk + j * 2, (uint16_t)(int16_t)(v * 32767.f + (v >= 0 ? 0.5f : -0.5f)));
        }
        w->ok = fwrite(chunk, 1, (size_t)n * 2 * bps, w->f) == (size_t)n * 2 * bps;
    }
    if (w->ok) w->frames += (uint32_t)frames;
    return w->ok ? 0 : -1;
}

int wav_close(WavOut *w, int keep)
{
    int ok = w->ok && keep;
    if (ok) {
        uint8_t h[44]; header(h, w->bits, w->rate, w->frames);
        ok = fseek(w->f, 0, SEEK_SET) == 0 && fwrite(h, 1, 44, w->f) == 44;
    }
    ok = ok && fflush(w->f) == 0 && fsync(fileno(w->f)) == 0;
    ok = (fclose(w->f) == 0) && ok;
    if (!ok || rename(w->tmp, w->path) != 0) { remove(w->tmp); ok = 0; }
    free(w);
    return ok ? 0 : -1;
}

int wav_write(const char *path, const float *st, int frames, int rate, int bits)
{
    WavOut *w = wav_open(path, rate, bits);
    if (!w) return -1;
    wav_append(w, st, frames);
    int r = wav_close(w, 1);
    if (!r) sync();
    return r;
}

/* ---- reading: a block of the file at a time, so a long take needs room for itself and nothing more */

typedef struct {
    FILE *f; int fmt, ch, rate, bits, fs;   /* fs: a frame's bytes */
    long n, at;                             /* the frames there are, and read so far */
    uint8_t *raw; int per, have, next;      /* the block: its room, what is in it, the next one out */
} WavIn;

static void in_close(WavIn *w) { if (w->f) fclose(w->f); free(w->raw); }

static int in_open(WavIn *w, const char *path)
{
    memset(w, 0, sizeof *w);
    if (!(w->f = fopen(path, "rb"))) return -1;
    uint8_t h[12], ck[8]; uint32_t len = 0; int found = 0;
    if (fread(h, 1, 12, w->f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) return -1;
    while (!found && fread(ck, 1, 8, w->f) == 8) {
        uint32_t sz = get32(ck + 4);
        if (!memcmp(ck, "fmt ", 4) && sz >= 16 && sz < 256) {
            uint8_t b[256];
            if (fread(b, 1, sz, w->f) != sz) return -1;
            w->fmt = get16(b); w->ch = get16(b + 2); w->rate = (int)get32(b + 4); w->bits = get16(b + 14);
            if (w->fmt == 0xFFFE && sz >= 26) w->fmt = get16(b + 24);
            if (sz & 1) fgetc(w->f);
        } else if (!memcmp(ck, "data", 4)) {
            long cur = ftell(w->f); fseek(w->f, 0, SEEK_END); long end = ftell(w->f); fseek(w->f, cur, SEEK_SET);
            len = sz == 0 || sz > (uint32_t)(end - cur) ? (uint32_t)(end - cur) : sz;  /* streamed/truncated files */
            found = 1;
        } else if (fseek(w->f, sz + (sz & 1), SEEK_CUR)) return -1;
    }
    if (!found || w->ch < 1 || w->rate < 1000) return -1;
    if (w->fmt == 1 ? w->bits != 8 && w->bits != 16 && w->bits != 24 && w->bits != 32 : w->fmt != 3 || (w->bits != 32 && w->bits != 64)) return -1;
    w->fs = w->ch * (w->bits / 8);
    w->n = (long)(len / (uint32_t)w->fs);
    w->per = 65536 / w->fs > 0 ? 65536 / w->fs : 1;
    return w->n > 0 && (w->raw = malloc((size_t)w->per * (size_t)w->fs)) ? 0 : -1;
}

/* the next frame, as stereo; 0: no more */
static int in_frame(WavIn *w, float *o)
{
    if (w->at >= w->n) return 0;
    if (w->next >= w->have) {
        w->have = (int)fread(w->raw, (size_t)w->fs, (size_t)(w->n - w->at < w->per ? w->n - w->at : w->per), w->f); w->next = 0;
        if (w->have < 1) { w->n = w->at; return 0; }
    }
    const uint8_t *fr = w->raw + (size_t)w->next * (size_t)w->fs;
    for (int c = 0; c < 2; c++) {
        const uint8_t *p = fr + (c < w->ch ? c : 0) * (w->bits / 8);
        if (w->fmt == 3 && w->bits == 32) memcpy(&o[c], p, 4);
        else if (w->fmt == 3) { double d; memcpy(&d, p, 8); o[c] = (float)d; }
        else if (w->bits == 8) o[c] = (p[0] - 128) / 128.f;
        else if (w->bits == 16) o[c] = (int16_t)get16(p) / 32768.f;
        else if (w->bits == 24) o[c] = (int32_t)((uint32_t)p[0] << 8 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 24) / 2147483648.f;
        else o[c] = (int32_t)get32(p) / 2147483648.f;
    }
    w->next++; w->at++;
    return 1;
}

/* the frames it comes to at dst_rate */
static long in_len(const WavIn *w, int dst_rate, int max)
{
    long m = w->rate == dst_rate ? w->n : (long)(w->n / ((double)w->rate / dst_rate));
    return m > max ? max : m;
}

/* m frames of it at dst_rate: how many there were */
static int in_fill(WavIn *w, int dst_rate, float *dst, long m)
{
    long i = 0;
    if (w->rate == dst_rate) {
        while (i < m && in_frame(w, dst + 2 * i)) i++;
        return (int)i;
    }
    /* linear resample: between frame a and the one after it (at the end, itself) */
    double ratio = (double)w->rate / dst_rate;
    float A[2] = { 0, 0 }, B[2];
    long a = 0;
    if (!in_frame(w, A)) return 0;
    if (!in_frame(w, B)) memcpy(B, A, sizeof B);
    for (; i < m; i++) {
        double sp = i * ratio; long to = (long)sp; float fr = (float)(sp - to);
        for (; a < to; a++) { memcpy(A, B, sizeof A); if (!in_frame(w, B) && a + 1 >= w->n) return (int)i; }
        for (int c = 0; c < 2; c++) dst[2 * i + c] = A[c] * (1 - fr) + B[c] * fr;
    }
    return (int)i;
}

int wav_into(const char *path, int dst_rate, float *dst, int max_frames)
{
    WavIn w;
    int n = in_open(&w, path) ? 0 : in_fill(&w, dst_rate, dst, in_len(&w, dst_rate, max_frames));
    in_close(&w);
    return n;
}

float *wav_read(const char *path, int dst_rate, int max_frames, int *out_frames)
{
    WavIn w; float *dst = NULL;
    *out_frames = 0;
    if (!in_open(&w, path)) {
        long m = in_len(&w, dst_rate, max_frames);
        if ((dst = malloc((size_t)(m > 0 ? m : 1) * 2 * sizeof(float)))) *out_frames = in_fill(&w, dst_rate, dst, m);
    }
    in_close(&w);
    return dst;
}
