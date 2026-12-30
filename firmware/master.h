/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_MASTER_H
#define STREAMER_MASTER_H
#include <stdint.h>
typedef struct {int32_t filtered;unsigned ready,gain;} stream_master;
/* MASHINA square-law taper, rounded to existing Q7 mixer scale (0..128).
   First valid or explicitly refreshed sample applies immediately. */
static inline unsigned stream_master_sample(stream_master *m,int32_t adc,unsigned immediate){
    if(adc<0||adc>1023)return m->gain;
    if(!m->ready||immediate){m->filtered=adc*16;m->ready=1;}
    else m->filtered+=(adc*16-m->filtered)/8;
    unsigned k=(unsigned)(m->filtered+8)/16u;
    m->gain=(k*k+4096u)>>13;
    return m->gain;
}
#endif
