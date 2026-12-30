/* SPDX-License-Identifier: GPL-3.0-only */
#include "encoder.h"
#include <assert.h>
#include <stdio.h>
static int feed(stream_encoder *e,const unsigned *states,unsigned n){
    int steps=0;for(unsigned i=0;i<n;i++)steps+=stream_encoder_sample(e,states[i]);return steps;
}
#define FEED(e,...) feed((e),(const unsigned[]){__VA_ARGS__},sizeof((const unsigned[]){__VA_ARGS__})/sizeof(unsigned))
int main(void){
    stream_encoder e={0};
    assert(FEED(&e,0,1,3,2,0)==1);
    assert(FEED(&e,0,2,3,1,0)==-1);
    assert(FEED(&e,1,0,1,3,1,3,2,0)==1); /* contact bounce */
    assert(FEED(&e,1,3,1,0)==0); /* partial turn and reversal */
    assert(FEED(&e,3,0)==0); /* ambiguous jump with no known direction */
    assert(FEED(&e,1,2,0)==1); /* one skipped sample in known direction */
    assert(FEED(&e,2,1,0)==-1);
    stream_encoder held={0};
    assert(FEED(&held,1,3)==0);
    for(unsigned i=0;i<900;i++)assert(stream_encoder_sample(&held,3)==0);
    assert(FEED(&held,2,0,1,3)==1); /* rest state recovered */
    unsigned v=50;
    for(int i=0;i<50;i++)v=stream_volume_step(v,1);
    assert(v==100);
    for(int i=0;i<50;i++)v=stream_volume_step(v,-1);
    assert(v==0);
    assert(stream_volume_step(0,1)==5&&stream_volume_step(100,-1)==95);
    puts("FM1 SELECT encoder and volume tests PASS");
}
