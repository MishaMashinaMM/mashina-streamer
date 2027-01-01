/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAM_WIFI_RX_H
#define STREAM_WIFI_RX_H
#include <stdint.h>
/* WL82 DMA: BE length, 16-byte RXWI, MPDU, BE RX status. */
static inline int sw_rx_decode(uint8_t *b,unsigned n,uint8_t **frame,unsigned *len,unsigned *wcid,unsigned *decrypted){
    if(n<40u||n>4088u||(n&3u))return -1;
    uint8_t *r=b+4,*f=r+16,*t=b+4+n;
    uint32_t flags=(uint32_t)t[0]<<24|(uint32_t)t[1]<<16|(uint32_t)t[2]<<8|t[3];
    unsigned m=(r[2]|(unsigned)r[3]<<8)&4095u;
    if((flags&0x700u)||m<24u||m>1536u||m>n-16u)return -1;
    if(flags&(1u<<14)){
        unsigned h=(f[0]&0x8cu)==0x88u?26u:24u;
        if(m<h||m+2u>n-16u)return -1;
        for(unsigned i=h;i<m;i++)f[i]=f[i+2];
    }
    *frame=f;*len=m;*wcid=r[0];*decrypted=!!(flags&(1u<<16));return 0;
}
#endif
