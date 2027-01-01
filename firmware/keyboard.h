/* SPDX-License-Identifier: GPL-3.0-only
 * Note coordinates from the verified MASHINA/Felucca fm1_input.h,
 * revision 730eaceb81f57020c2ff81fcc1db261e4b4305d3.
 * Copyright (C) 2026 Leo Kuroshita, Huegelton Instruments.
 */
#ifndef STREAMER_KEYBOARD_H
#define STREAMER_KEYBOARD_H
#include <stdint.h>
#include "pitch.h"
#define KB_COUNT 27u
#define KB_MASK ((1u<<KB_COUNT)-1u)
#define KB_BASE 53u
#define KB_PRESS 2u
#define KB_RELEASE 8u
/* PA6 columns 0..6 and PA8 columns 2..10 are notes; PA7 all columns. */
static inline uint32_t kb_col_pa6(unsigned c){
    static const uint8_t ids[]={20,21,22,23,24,26,25};
    return c<7?1u<<ids[c]:0u;
}
static inline uint32_t kb_col_pa7(unsigned c){return c<11?1u<<(9u+c):0u;}
static inline uint32_t kb_col_pa8(unsigned c){
    static const uint8_t ids[]={1,0,3,2,5,4,6,7,8};
    return c>=2&&c<11?1u<<ids[c-2]:0u;
}
static inline uint32_t kb_col_keys(unsigned c,unsigned raw){
    return ((raw&(1u<<6))?kb_col_pa6(c):0u)|
           ((raw&(1u<<7))?kb_col_pa7(c):0u)|
           ((raw&(1u<<8))?kb_col_pa8(c):0u);
}
static inline unsigned kb_col_leds(unsigned c,uint32_t notes){
    return ((notes&kb_col_pa6(c))?4u:0u)|((notes&kb_col_pa7(c))?8u:0u)|
           ((notes&kb_col_pa8(c))?16u:0u);
}
static inline int kb_octave(int octave,int delta){
    int n=octave+delta;return n< -4?-4:n>4?4:n;
}
static inline unsigned kb_note(int octave,unsigned key){return (unsigned)((int)KB_BASE+12*octave+(int)key);}
/* ENV OCT+ is a short/long gesture: exactly one action, on release
   or at the hold threshold. Cancellation never generates an action. */
enum {KB_HOLD_NONE,KB_HOLD_UP,KB_HOLD_ASSIGN};
typedef struct {uint32_t at;unsigned pending;} kb_hold;
static inline unsigned kb_hold_step(kb_hold *h,uint32_t now,unsigned down,unsigned allowed,uint32_t limit){
    if(!allowed){h->pending=0;return KB_HOLD_NONE;}
    if(!h->pending)return KB_HOLD_NONE;
    if(now-h->at>=limit){h->pending=0;return KB_HOLD_ASSIGN;}
    if(!down){h->pending=0;return KB_HOLD_UP;}
    return KB_HOLD_NONE;
}
typedef struct {
    uint32_t stable,epoch,blocked,pending;
    uint8_t enabled;
    uint8_t count[KB_COUNT];
    uint16_t off[KB_COUNT]; /* original track and pitch, never current settings on release */
} kb_state;
typedef void (*kb_emit_fn)(unsigned e);
static inline void kb_tick(kb_state *s,uint32_t raw,unsigned enabled,unsigned track,int octave,uint32_t epoch,kb_emit_fn emit){
    if(s->epoch!=epoch||(s->enabled&&!enabled)){s->epoch=epoch;s->blocked|=raw|s->stable;for(unsigned k=0;k<KB_COUNT;k++)s->off[k]=0;}
    s->enabled=(uint8_t)enabled;
    s->blocked&=raw|s->stable;if(!enabled)s->blocked|=raw;
    uint32_t changes=raw^s->stable,work=changes|s->pending;
    if(!work)return;
    for(unsigned k=0;k<KB_COUNT;k++){
        uint32_t b=1u<<k;
        if(!(work&b))continue;
        if(!(changes&b)){s->count[k]=0;s->pending&=~b;continue;}
        if(++s->count[k]<((raw&b)?KB_PRESS:KB_RELEASE)){s->pending|=b;continue;}
        s->count[k]=0;s->pending&=~b;s->stable^=b;
        if(raw&b){
            if(enabled&&!(s->blocked&b)&&track<PV_TRACKS){
                unsigned note=kb_note(octave,k);
                s->off[k]=(uint16_t)PV_EVENT(PV_LOCAL_OFF,track,note);
                emit(PV_EVENT(PV_LOCAL_ON,track,note));
            }
        }else{
            s->blocked&=~b;
            unsigned e=s->off[k];s->off[k]=0;if(!e)continue;
            /* Two physical keys may coincide after an octave shift. */
            unsigned shared=0;for(unsigned j=0;j<KB_COUNT;j++)if(s->off[j]==e)shared=1;
            if(enabled&&!shared)emit(e);
        }
    }
}
#endif
