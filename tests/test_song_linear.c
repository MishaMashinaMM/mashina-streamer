/* SPDX-License-Identifier: GPL-3.0-only */
#include "song_matrix.h"
#include <assert.h>
#include <stdio.h>
static sq_bank bank;
static sq_transport q;
static uint8_t a[MP_WIRE_MAX],b[MP_WIRE_MAX],multi[MP_WIRE_MAX];
static unsigned on[SQ_TRACKS][128],off[SQ_TRACKS][128];
static void emit(void *ctx,unsigned kind,unsigned t,unsigned n,unsigned v){
    (void)ctx;(void)v;if(kind==SQ_ON)on[t][n]++;if(kind==SQ_OFF)off[t][n]++;
}
int main(void){
    sq_init(&bank);sq_bind(&q,&bank);
    assert(!sq_length(&bank,0,3,2)&&sq_put(&bank,0,3,0,60,100,1)==1);
    assert(!sq_length(&bank,1,4,4)&&sq_put(&bank,1,4,0,61,100,1)==1);
    int na=mp_encode(&bank,0,a,sizeof a),nb=mp_encode(&bank,1,b,sizeof b);
    assert(na>0&&nb>0);
    sm_ref ra,rb,rm;assert(!sm_ref_from_pattern(&ra,"A","ONE",a,na)&&!sm_ref_from_pattern(&rb,"B","TWO",b,nb));
    assert(!sq_length(&bank,2,0,4)&&!sq_length(&bank,2,5,4));
    assert(sq_put(&bank,2,0,0,70,100,2)==1&&sq_put(&bank,2,5,0,71,100,2)==1);
    int nm=mp_encode(&bank,2,multi,sizeof multi);assert(nm>0&&!sm_ref_from_pattern(&rm,"A","MULTI",multi,nm));
    sm_row r0,r1;sm_row_init(&r0,4);r0.repeat=2;
    assert(!sm_assign(&r0,1,&ra,0)&&!sm_assign(&r0,2,&rb,0));
    sm_row_init(&r1,4);assert(!sm_assign(&r1,4,&rm,0));
    sm_stage stage={0};assert(!sm_stage_begin(&stage,&bank,&q,&r0,0));
    assert(!sm_stage_feed(&stage,&bank,&q,&r0,0,a,na));
    assert(sm_stage_queue(&stage,&q,&r0,0,0)<0&&!q.armed);
    assert(!sm_stage_feed(&stage,&bank,&q,&r0,1,b,nb)&&!sm_stage_queue(&stage,&q,&r0,0,0));
    sq_tick(&q,0,emit,0);assert(q.running&&q.remaining==7&&on[0][60]==1&&on[1][61]==1);
    assert(sm_stage_begin(&stage,&bank,&q,&r1,0)<0);
    assert(!sm_stage_begin(&stage,&bank,&q,&r1,1));
    assert(!sm_stage_feed(&stage,&bank,&q,&r1,0,multi,nm)&&stage.ready==33);
    assert(!sm_stage_queue(&stage,&q,&r1,0,1));
    for(unsigned tick=1;tick<8;tick++)sq_tick(&q,tick,emit,0);
    assert(q.pattern==SQ_SCENE_FIRST&&on[0][60]==4&&on[1][61]==2&&q.prepared);
    sq_tick(&q,8,emit,0);assert(q.pattern==SQ_SCENE_FIRST+1&&on[0][70]==1&&on[5][71]==1);
    for(unsigned tick=9;tick<=12;tick++)sq_tick(&q,tick,emit,0);
    assert(!q.running);
    /* Empty row is a real finite silent section, with zero pattern reads. */
    sm_row empty;sm_row_init(&empty,3);empty.repeat=2;
    assert(!sm_stage_begin(&stage,&bank,&q,&empty,0)&&!sm_stage_queue(&stage,&q,&empty,0,0));
    for(unsigned tick=13;tick<19;tick++)sq_tick(&q,tick,emit,0);
    assert(q.running&&!q.remaining);sq_tick(&q,19,emit,0);assert(!q.running);
    assert(!sm_stage_begin(&stage,&bank,&q,&r0,0));
    assert(!sm_stage_feed(&stage,&bank,&q,&r0,0,a,na));b[nb-1]^=1;
    assert(sm_stage_feed(&stage,&bank,&q,&r0,1,b,nb)<0&&!stage.valid&&!mp_lane_count(&bank,SQ_SCENE_FIRST,0)&&!q.armed);
    /* Same single-lane source on multiple destinations is loaded only once. */
    sm_row repeat;sm_row_init(&repeat,4);
    assert(!sm_assign(&repeat,1,&ra,1)&&!sm_assign(&repeat,6,&ra,1));
    assert(!sm_stage_begin(&stage,&bank,&q,&repeat,0));
    assert(sm_stage_source_targets(&stage,&repeat,0)==33);
    assert(!sm_stage_feed(&stage,&bank,&q,&repeat,0,a,na)&&stage.ready==33);
    assert(mp_lane_count(&bank,SQ_SCENE_FIRST,0)==1&&mp_lane_count(&bank,SQ_SCENE_FIRST,5)==1);
    sm_stage_discard(&stage,&bank,&q);
    puts("linear matrix stage, exact repeat chain, multi routing, repeated source, blank row and failure atomicity PASS");return 0;
}
