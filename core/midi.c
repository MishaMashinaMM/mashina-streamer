/* SPDX-License-Identifier: GPL-3.0-only */
#include "midi.h"
unsigned midi_byte(stream_midi *p,uint8_t b){
    if(b>=0xf8)return 0; /* realtime does not disturb running status */
    if(b&0x80){p->status=b<0xf0?b:0;p->got=0;return 0;}
    if(!p->status)return 0;
    unsigned type=p->status&0xf0;
    if(type==0xc0||type==0xd0)return 0;
    if(!p->got){p->first=b;p->got=1;return 0;}
    p->got=0;
    if(p->status&15u)return 0;
    if(type==0xb0&&(p->first==120||p->first==123))return MIDI_PANIC;
    if(p->first<36||p->first>41)return 0;
    if(type==0x90&&b)return 1u+p->first-36u;
    if(type==0x80||type==0x90)return 9u+p->first-36u;
    return 0;
}
#include "pitch.h"
unsigned midi_pitched_byte(stream_midi *p,uint8_t b){
    if(b>=0xf8)return 0;
    if(b&0x80){p->status=b<0xf0?b:0;p->got=0;return 0;}
    if(!p->status)return 0;
    unsigned type=p->status&0xf0,ch=p->status&15u;
    if(type==0xc0||type==0xd0)return 0;
    if(!p->got){p->first=b;p->got=1;return 0;}
    p->got=0;
    if(type==0xb0&&(p->first==120||p->first==123))return PV_EVENT(PV_PANIC,ch,0);
    if(type==0xb0&&p->first<120)return MIDI_CC(ch,p->first,b);
    if(type==0x90&&b)return PV_EVENT(PV_ON,ch,p->first);
    if(type==0x80||type==0x90)return PV_EVENT(PV_OFF,ch,p->first);
    return 0;
}
