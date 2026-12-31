/* SPDX-License-Identifier: GPL-3.0-only */
#include "wav.h"
#include <string.h>
static uint16_t le16(const uint8_t *p){return (uint16_t)(p[0]|(uint16_t)p[1]<<8);}
static uint32_t le32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
int mw_parse(mw_read_at_fn rd,void *ctx,uint32_t len,mw_wav *out){
    uint8_t h[60],c[8];uint32_t off=12,limit;uint8_t fmt=0,data=0,smpl=0,fade=0;uint32_t crossfade=0,tail=0;
    if(!rd||!out||len<44||rd(ctx,0,h,12))return -1;
    if(memcmp(h,"RIFF",4)||memcmp(h+8,"WAVE",4))return -1;
    uint32_t riff=le32(h+4);
    if(riff<36||riff>len-8)return -1;
    limit=riff+8;
    memset(out,0,sizeof *out);
    while(off<=limit&&limit-off>=8){
        if(rd(ctx,off,c,8))return -1;
        uint32_t n=le32(c+4),payload=off+8;
        if(n>limit-payload||(n&1u)>limit-payload-n)return -1;
        if(!memcmp(c,"fmt ",4)){
            if(fmt||n<16||n>1024||rd(ctx,payload,h,16))return -1;
            if(le16(h)!=1||le16(h+2)!=1||le16(h+14)!=16)return -1;
            uint32_t rate=le32(h+4),byterate=le32(h+8);
            if(rate!=11025&&rate!=22050&&rate!=44100)return -1;
            if(byterate!=rate*2||le16(h+12)!=2)return -1;
            out->sample_rate=rate;out->channels=1;out->bits=16;fmt=1;
        }else if(!memcmp(c,"smpl",4)){
            /* Standard single forward infinite loop. Ignore unsupported
               loop forms, malformed metadata or duplicate definitions. */
            if(smpl){out->loop=(mw_loop){0};smpl=2;}
            else{
                smpl=1;
                if(n>=60){
                    if(rd(ctx,payload,h,60))return -1;
                    if(le32(h+28)==1u&&!le32(h+40)&&!le32(h+52)&&!le32(h+56)&&le32(h+48)!=UINT32_MAX)
                        out->loop=(mw_loop){le32(h+44),le32(h+48)+1u,0,0};
                }
            }
        }else if(!memcmp(c,"msxf",4)){
            /* v1: crossfade frames; v2: crossfade frames and tail flag. */
            if(fade)fade=2;
            else{
                fade=2; /* duplicate or invalid definition is ignored */
                if(n==8||n==12){
                    if(rd(ctx,payload,h,n))return -1;
                    if((n==8&&le32(h)==1u)||(n==12&&le32(h)==2u&&le32(h+8)<=1u)){
                        crossfade=le32(h+4);tail=n==12?le32(h+8):0;fade=1;
                    }
                }
            }
        }else if(!memcmp(c,"data",4)){
            if(data||!n||(n&1u))return -1;
            out->data_offset=payload;out->data_bytes=n;data=1;
        }
        if(payload>UINT32_MAX-n-(n&1u))return -1;
        off=payload+n+(n&1u);
    }
    if(!fmt||!data)return -1;
    if(fade==1&&crossfade<=out->sample_rate*MW_FADE_MAX_MS/1000u&&out->loop.start<out->loop.end&&crossfade<=(out->loop.end-out->loop.start)/2u){out->loop.fade=crossfade;out->loop.tail=tail;}
    if(!mw_loop_valid(&out->loop,out->data_bytes/2u))out->loop=(mw_loop){0};
    return 0;
}
