/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef MASHINA_WAV_H
#define MASHINA_WAV_H
#include <stdint.h>
typedef int (*mw_read_at_fn)(void *ctx,uint32_t off,uint8_t *dst,uint32_t bytes);
typedef struct {uint32_t data_offset,data_bytes,sample_rate;uint16_t channels,bits;} mw_wav;
/* Reads chunks by offset; validates RIFF/WAVE PCM16 mono. Does not stream. */
int mw_parse(mw_read_at_fn read_at,void *ctx,uint32_t file_bytes,mw_wav *out);
#endif
