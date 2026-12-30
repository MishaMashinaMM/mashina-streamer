/* SPDX-License-Identifier: GPL-3.0-only */
#include "encoder.h"
#include "master.h"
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
    stream_master m={0};
    assert(stream_master_sample(&m,-1,1)==0&&!m.ready);
    assert(stream_master_sample(&m,0,1)==0);
    assert(stream_master_sample(&m,512,1)==32);
    assert(stream_master_sample(&m,1023,1)==128);
    assert(stream_master_sample(&m,-1,0)==128);
    unsigned prev=128;
    for(unsigned i=0;i<120;i++){unsigned g=stream_master_sample(&m,0,0);assert(g<=prev);prev=g;}
    assert(prev==0);
    for(unsigned i=0;i<1024;i++){unsigned g=stream_master_sample(&m,(int32_t)i,1);assert(g>=prev&&g<=128);prev=g;}
    assert(prev==128);
    assert(stream_master_sample(&m,0,1)==0); /* fresh arm reads physical position */
    puts("FM1 panel encoder and physical MASTER taper/filter tests PASS");
}
