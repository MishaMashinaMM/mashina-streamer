/* SPDX-License-Identifier: GPL-3.0-only */
#include "vban_tx.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static vb_tx q;
static void check(uint32_t seq,unsigned seed){
    const uint8_t *p=vb_tx_peek(&q);assert(p);
    vb_packet v;assert(!vb_parse(p,VB_TX_PACKET,&v)&&v.rate==44100&&v.channels==2&&v.frames==256&&v.sequence==seq&&!strcmp(v.name,"STREAMER-OUT"));
    for(unsigned i=0;i<512;i++){
        unsigned expected=(seed+i)&65535u;
        assert((v.pcm[2*i]|(unsigned)v.pcm[2*i+1]<<8)==expected);
    }
}
static void half(unsigned seed,int second){
    int32_t pcm[VB_TX_HALF*2];
    for(unsigned i=0;i<VB_TX_HALF*2u;i++){
        unsigned x=(seed+i+(second?256u:0u))&65535u;
        pcm[i]=((int32_t)x-(x>=32768?65536:0))*256;
    }
    assert(vb_tx_push_half(&q,pcm)==second);
}
int main(void){
    vb_tx_init(&q,UINT32_MAX-2u);q.wr=q.rd=UINT32_MAX-3u;
    /* More than ten minutes of full-rate payload; producer/consumer wrap,
       no half-packet publish, no reorder or sample loss. */
    for(unsigned j=0;j<104000;j++){
        half(j*257u,0);assert(!vb_tx_peek(&q));half(j*257u,1);
        check(UINT32_MAX-2u+j,j*257u);assert(!vb_tx_consume(&q));
    }
    vb_tx_init(&q,7);
    for(unsigned j=0;j<VB_TX_RING;j++){half(j,0);half(j,1);}
    int32_t pcm[VB_TX_HALF*2]={0};assert(vb_tx_push_half(&q,pcm)<0&&q.fault&&q.wr-q.rd==VB_TX_RING);
    for(unsigned j=0;j<VB_TX_RING;j++){check(7+j,j);assert(!vb_tx_consume(&q));}
    assert(!vb_tx_peek(&q)&&vb_tx_push_half(&q,pcm)<0);
    /* A user STOP with a half in progress completes that packet only. */
    vb_tx_init(&q,0);half(1234,0);assert(q.half==1&&!vb_tx_peek(&q));
    half(1234,1);assert(!q.half);check(0,1234);assert(!vb_tx_consume(&q));
    vb_tx_init(&q,1);pcm[0]=8388608;pcm[1]=-8388609;pcm[2]=-1;pcm[3]=255;
    assert(!vb_tx_push_half(&q,pcm)&&vb_tx_push_half(&q,pcm)==1);
    const uint8_t *p=vb_tx_peek(&q)+VB_HEADER;
    assert(p[0]==255&&p[1]==127&&p[2]==0&&p[3]==128&&p[4]==255&&p[5]==255&&p[6]==0&&p[7]==0);
    printf("44.1 kHz stereo VBAN: 104000 packets, channels/order, signed conversion, wrap, overflow, %zu-byte queue PASS\n",sizeof q);
}
