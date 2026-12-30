/* SPDX-License-Identifier: GPL-3.0-only
 * Detent decoder adapted from FM1 input HAL (Felucca/MATRIX,
 * Copyright (C) 2026 Leo Kuroshita, Huegelton Instruments).
 * Same PA0 column 0/1 state order and positive-clockwise transition tables.
 * One sample per millisecond; no I/O or platform dependencies here.
 */
#ifndef STREAM_ENCODER_H
#define STREAM_ENCODER_H
#include <stdint.h>
typedef struct {
    unsigned ready, previous, rest, still;
    int transitions;
} stream_encoder;

static inline int stream_encoder_sample(stream_encoder *e,unsigned state){
    state&=3u;
    if(!e->ready){
        e->ready=1;e->previous=e->rest=state;e->still=0;e->transitions=0;return 0;
    }
    if(state==e->previous){
        if(e->still<900u&&++e->still==900u&&state!=e->rest){
            /* Recover if powered on with the knob held between detents. */
            e->rest=state;e->transitions=0;
        }
        return 0;
    }
    e->still=0;
    unsigned idx=e->previous*4u+state;
    if((0x4182u>>idx)&1u)e->transitions++;
    else if((0x2814u>>idx)&1u)e->transitions--;
    else if(e->transitions>0)e->transitions+=2;
    else if(e->transitions<0)e->transitions-=2;
    /* With no observed direction, do not guess on a two-bit jump. */
    e->previous=state;
    if(e->transitions>100||e->transitions<-100)e->transitions=0;
    if(state!=e->rest)return 0;
    int n=e->transitions;
    e->transitions=0;
    int a=n<0?-n:n;
    int steps=a>=2?(a+2)/4:0;
    return n<0?-steps:steps;
}

static inline unsigned stream_volume_step(unsigned volume,int steps){
    /* Clamp before scaling; the input from the decoder is bounded. */
    int next=(int)volume+5*steps;
    return next<0?0u:next>100?100u:(unsigned)next;
}
#endif
