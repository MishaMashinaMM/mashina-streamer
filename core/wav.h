/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef MASHINA_WAV_H
#define MASHINA_WAV_H
#include <stdint.h>
typedef int (*mw_read_at_fn)(void *ctx,uint32_t off,uint8_t *dst,uint32_t bytes);
/* Frame indices, end exclusive. An absent/invalid loop has end == 0.
   A crossfade overlaps the last fade frames with the first fade frames;
   the next pass resumes at start+fade, avoiding a repeated head. */
typedef struct {uint32_t start,end,fade,tail;} mw_loop;
#define MW_FADE_MAX_MS 500u
static inline int mw_loop_valid(const mw_loop *l,uint32_t samples){
    return l->start<l->end&&l->end<=samples&&l->end-l->start>=2u&&l->fade<=(l->end-l->start)/2u&&l->tail<=1u;
}
static inline int32_t mw_loop_mix(int32_t tail,int32_t head,uint32_t i,uint32_t fade){
    if(!fade)return tail;
    if(fade==1u||i>=fade-1u)return head;
    uint32_t q=i*32768u/(fade-1u); /* max 500ms at 44.1k; fits uint32_t */
    return (tail*(int32_t)(32768u-q)+head*(int32_t)q)/32768;
}
typedef struct {uint32_t data_offset,data_bytes,sample_rate;uint16_t channels,bits;mw_loop loop;} mw_wav;
/* Reads chunks by offset; validates RIFF/WAVE PCM16 mono. Does not stream. */
int mw_parse(mw_read_at_fn read_at,void *ctx,uint32_t file_bytes,mw_wav *out);
#endif
