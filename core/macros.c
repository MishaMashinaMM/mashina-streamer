/* SPDX-License-Identifier: GPL-3.0-only */
#include "macros.h"
#include <string.h>
_Static_assert(sizeof(fx_params)==24,"FX parameter byte order");
_Static_assert(sizeof(cc_bank)==CC_WIRE_SIZE+4u,"CC bank byte order");
const cc_spec cc_specs[CT_COUNT]={
 {"DRIVE",100},{"CHORUS",100},{"DELAY",100},{"REVERB",100},{"CUTOFF",31},{"FILTER",4},{"RESON",100},{"F MIX",100},{"CRUSH",15},{"B MIX",100},{"DOWN",63},{"D MIX",100},
 {"DRV MIX",100},{"SHAPE",2},{"DRV TONE",100},{"DLY TIME",98},{"FEEDBACK",90},{"DLY SYNC",5},{"REV SIZE",100},{"DECAY",100},{"DAMP",100},{"CHO RATE",100},{"DEPTH",100},{"WIDTH",100},
 {"VOL",100},{"PAN",200},{"TRANS",24},{"OFFSET",250},{"BPM",200},{"EQ LOW",30},{"EQ MID",30},{"EQ HIGH",30},{"EQ ON",1}
};
static int inverted(unsigned id){return id==CT_FILTER_MIX||id==CT_CRUSH_MIX||id==CT_DOWN_MIX||id==CT_DRIVE_MIX;}
void cc_defaults(cc_bank *b){memset(b,0,sizeof *b);b->bpm=120;b->meter_beats=b->meter_unit=4;b->quant_strength=100;}
int cc_valid(const cc_bank *b){
    if(b->bpm<40||b->bpm>240||b->count>CC_MAX||!sq_meter_valid(b->meter_beats,b->meter_unit)||b->quant_strength>100u||b->swing>12u)return 0;
    for(unsigned i=0;i<b->count;i++){const cc_row *r=&b->row[i];if(r->cc>119||r->ch>15||r->target>=CT_COUNT||r->flags>7||r->lo>127||r->hi>127||r->track>CC_GLOBAL||((r->target>=CT_BPM)!=(r->track==CC_GLOBAL)))return 0;}
    return 1;
}
unsigned cc_get(unsigned id,const st_track *t,const fx_eq *eq,const cc_bank *b){
    if(id<CT_VOLUME){unsigned x=((const uint8_t *)&t->fx)[id];return inverted(id)?100-x:x;}
    switch(id){
        case CT_VOLUME:return 100-t->attenuation;case CT_PAN:return t->pan+100;case CT_TRANSPOSE:return t->transpose+12;case CT_OFFSET:return t->delay_ms;
        case CT_BPM:return b->bpm-40;case CT_EQ_LOW:return eq->low+15;case CT_EQ_MID:return eq->mid+15;case CT_EQ_HIGH:return eq->high+15;case CT_EQ_ON:return eq->on;
        default:return 0;
    }
}
void cc_set(unsigned id,st_track *t,fx_eq *eq,cc_bank *b,unsigned value){
    if(id>=CT_COUNT)return;
    if(value>cc_specs[id].max)value=cc_specs[id].max;
    if(id<CT_VOLUME){((uint8_t *)&t->fx)[id]=(uint8_t)(inverted(id)?100-value:value);return;}
    switch(id){
        case CT_VOLUME:t->attenuation=100-value;break;case CT_PAN:t->pan=(int)value-100;break;case CT_TRANSPOSE:t->transpose=(int)value-12;break;case CT_OFFSET:t->delay_ms=value;break;
        case CT_BPM:b->bpm=value+40;break;case CT_EQ_LOW:eq->low=(int)value-15;break;case CT_EQ_MID:eq->mid=(int)value-15;break;case CT_EQ_HIGH:eq->high=(int)value-15;break;case CT_EQ_ON:eq->on=value;break;
    }
}
unsigned cc_live_get(unsigned id,const pv_track *t){
    if(id<CT_VOLUME){unsigned x=((const uint8_t *)&t->fx)[id];return inverted(id)?100-x:x;}
    switch(id){case CT_VOLUME:return 100-t->attenuation;case CT_PAN:return t->pan+100;case CT_TRANSPOSE:return t->transpose+12;case CT_OFFSET:return t->delay_ms;default:return 0;}
}
void cc_live_set(unsigned id,pv_track *t,unsigned v){
    if(id>=CT_BPM)return;
    if(v>cc_specs[id].max)v=cc_specs[id].max;
    if(id<CT_VOLUME){((uint8_t *)&t->fx)[id]=(uint8_t)(inverted(id)?100-v:v);if((id==CT_CUTOFF||id==CT_RESONANCE)&&!t->fx.type)t->fx.type=1;return;}
    switch(id){case CT_VOLUME:t->attenuation=100-v;break;case CT_PAN:t->pan=(int)v-100;break;case CT_TRANSPOSE:t->transpose=(int)v-12;break;case CT_OFFSET:t->delay_ms=v;break;}
}
int cc_match(const cc_row *r,cc_runtime *s,unsigned i,unsigned ch,unsigned cc,unsigned value,unsigned *out){
    if(i>=CC_MAX||r->target>=CT_COUNT||!(r->flags&CC_ON)||r->ch!=ch||r->cc!=cc)return 0;
    unsigned word=i>>5;uint32_t bit=1u<<(i&31u);
    if(r->flags&CC_TOGGLE){
        if(value<64){s->high[word]&=~bit;return 0;}
        if(s->high[word]&bit)return 0;
        s->high[word]|=bit;s->toggled[word]^=bit;value=s->toggled[word]&bit?127:0;
    }
    if(r->flags&CC_REVERSE)value=127-value;
    unsigned norm=(r->lo*(127-value)+r->hi*value+63)/127;
    *out=(norm*cc_specs[r->target].max+63)/127;
    return 1;
}
