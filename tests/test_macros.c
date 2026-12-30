/* SPDX-License-Identifier: GPL-3.0-only */
#include "macros.h"
#include "midi.h"
#include <assert.h>
#include <stdio.h>
int main(void){
    cc_bank b;cc_defaults(&b);assert(cc_valid(&b));
    st_track t={0};fx_eq eq={0};fx_defaults(&t.fx);
    for(unsigned id=0;id<CT_COUNT;id++){cc_set(id,&t,&eq,&b,cc_specs[id].max);assert(cc_get(id,&t,&eq,&b)==cc_specs[id].max);cc_set(id,&t,&eq,&b,0);assert(!cc_get(id,&t,&eq,&b));}
    assert(fx_valid(&t.fx)&&fx_eq_valid(&eq)&&cc_valid(&b));
    cc_row r={74,9,0,CT_CUTOFF,CC_ON,0,127};cc_runtime rt={0};unsigned out;
    assert(!cc_match(&r,&rt,0,0,74,127,&out));assert(cc_match(&r,&rt,0,9,74,127,&out)&&out==31);
    r.flags|=CC_REVERSE;assert(cc_match(&r,&rt,0,9,74,0,&out)&&out==31);
    r.flags=CC_ON|CC_TOGGLE;assert(cc_match(&r,&rt,0,9,74,127,&out)&&out==31);
    assert(!cc_match(&r,&rt,0,9,74,127,&out));assert(!cc_match(&r,&rt,0,9,74,0,&out));
    assert(cc_match(&r,&rt,0,9,74,127,&out)&&out==0);
    b.row[0]=r;b.count=1;assert(cc_valid(&b));b.row[0].target=CT_BPM;assert(!cc_valid(&b));b.row[0].track=CC_GLOBAL;assert(cc_valid(&b));
    const unsigned indices[]={0,31,32,63};rt=(cc_runtime){0};
    for(unsigned j=0;j<4;j++)assert(cc_match(&r,&rt,indices[j],9,74,127,&out)&&out==31);
    for(unsigned j=0;j<4;j++)assert(!cc_match(&r,&rt,indices[j],9,74,127,&out));
    assert(!cc_match(&r,&rt,32,9,74,0,&out));assert(cc_match(&r,&rt,32,9,74,127,&out)&&out==0);
    assert(!cc_match(&r,&rt,0,9,74,127,&out));
    for(unsigned j=0;j<4;j++){unsigned i=indices[j];assert(!cc_match(&r,&rt,i,9,74,0,&out));assert(cc_match(&r,&rt,i,9,74,127,&out)&&out==(i==32?31u:0u));}
    assert(!cc_match(&r,&rt,64,9,74,127,&out));
    b.count=64;for(unsigned i=0;i<64;i++)b.row[i]=r;
    assert(cc_valid(&b));b.row[63].target=CT_COUNT;assert(!cc_valid(&b));b.row[63]=r;b.count=65;assert(!cc_valid(&b));
    stream_midi m={0};assert(!midi_pitched_byte(&m,0xb9));assert(!midi_pitched_byte(&m,74));assert(midi_pitched_byte(&m,127)==MIDI_CC(9,74,127));
    assert(!midi_pitched_byte(&m,1));assert(!midi_pitched_byte(&m,0xf8));assert(midi_pitched_byte(&m,0)==MIDI_CC(9,1,0));
    assert(!midi_pitched_byte(&m,123));assert(midi_pitched_byte(&m,0)==PV_EVENT(PV_PANIC,9,0));
    puts("CC running status, targets, ranges, reverse, toggle and validation PASS");
}
