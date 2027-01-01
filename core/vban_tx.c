/* SPDX-License-Identifier: GPL-3.0-only */
#include "vban_tx.h"
#include <string.h>
void vb_tx_init(vb_tx *s,uint32_t sequence){
    memset(s,0,sizeof *s);s->sequence=sequence;
}
int vb_tx_push_half(vb_tx *s,const int32_t pcm[VB_TX_HALF*2]){
    if(s->fault)return -1;
    uint32_t wr=s->wr;
    if(wr-s->rd>=VB_TX_RING){s->fault=1;return -1;}
    uint8_t *p=s->packets[wr&(VB_TX_RING-1u)];
    uint8_t *out=p+VB_HEADER+s->half*VB_TX_HALF*4u;
    for(unsigned i=0;i<VB_TX_HALF*2u;i++){
        int32_t v=pcm[i];
        if(v>8388607)v=8388607;
        else if(v< -8388608)v=-8388608;
        /* Defined floor division by 256 for all signed values. */
        uint16_t q=(uint16_t)(v>=0?v/256:-((255-v)/256));
        *out++=(uint8_t)q;*out++=(uint8_t)(q>>8);
    }
    if(!s->half){s->half=1;return 0;}
    static const uint8_t header[24]={'V','B','A','N',16,255,1,1,'S','T','R','E','A','M','E','R','-','O','U','T'};
    memcpy(p,header,sizeof header);
    uint32_t seq=s->sequence++;
    for(unsigned i=0;i<4u;i++)p[24+i]=(uint8_t)(seq>>(i*8u));
    s->half=0;__asm__ volatile("" ::: "memory");s->wr=wr+1u;
    return 1;
}
const uint8_t *vb_tx_peek(const vb_tx *s){
    uint32_t rd=s->rd;if(rd==s->wr)return 0;
    __asm__ volatile("" ::: "memory");
    return s->packets[rd&(VB_TX_RING-1u)];
}
int vb_tx_consume(vb_tx *s){
    uint32_t rd=s->rd;if(rd==s->wr)return -1;
    __asm__ volatile("" ::: "memory");s->rd=rd+1u;return 0;
}
