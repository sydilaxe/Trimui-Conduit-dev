/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
/* Write stereo float frames as WAV. bits = 16 (PCM) or 32 (IEEE float).
 * Data is fsync'd before returning so it survives a sudden power-off. */
int wav_write(const char *path, const float *st, int frames, int rate, int bits);

/* The same, written a block at a time (to path.part, renamed when closed).
 * wav_close(w, 0) throws the file away. Returns 0 when the file is complete. */
typedef struct WavOut WavOut;
WavOut *wav_open(const char *path, int rate, int bits);
void wav_raw(WavOut *w);   /* 32-bit float past full scale too, as a loop's layers may be (not limited to +-1) */
int wav_append(WavOut *w, const float *st, int frames);
int wav_close(WavOut *w, int keep);

/* Read a WAV (PCM 8/16/24/32, float 32/64, mono..N channels, extensible),
 * convert to stereo float at dst_rate. Returns malloc'd buffer or NULL. */
float *wav_read(const char *path, int dst_rate, int max_frames, int *out_frames);
/* The same, into dst (room for max_frames): the frames read, 0 when it can't be. */
int wav_into(const char *path, int dst_rate, float *dst, int max_frames);
