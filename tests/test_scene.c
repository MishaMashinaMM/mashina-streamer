/* SPDX-License-Identifier: GPL-3.0-only */
#include "scene.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static sl_scene scene,copy;
static sq_bank bank;
static sq_transport q;
static uint8_t wire[SL_WIRE_SIZE],pat[MP_WIRE_MAX],project[SQ_WIRE_SIZE];
static unsigned on[6][128],off[6][128];
static void emit(void *ctx,unsigned kind,unsigned t,unsigned n,unsigned v){
    (void)ctx;(void)v;if(kind==SQ_ON)on[t][n]++;if(kind==SQ_OFF)off[t][n]++;
}
int main(void){
    sl_init(&scene);
    for(unsigned t=0;t<6;t++)for(unsigned k=0;k<16;k++)assert(!sl_assign(&scene,t,k,"BANK001","PAT00001.MPT",t));
    for(unsigned p=0;p<48;p++)for(unsigned t=0;t<6;t++)scene.combo[p][t]=(uint8_t)(SL_PLAY+p%16);
    assert(sl_encode(&scene,wire,sizeof wire)==SL_WIRE_SIZE&&!sl_decode(&copy,wire,sizeof wire));
    assert(!memcmp(&scene,&copy,sizeof scene));wire[19]^=1;assert(sl_decode(&copy,wire,sizeof wire)<0);wire[19]^=1;
    sl_unassign(&copy,5,15);assert(copy.combo[47][5]==SL_KEEP);
    sq_init(&bank);assert(!sq_length(&bank,0,2,3));assert(sq_put(&bank,0,2,0,60,100,3)==1);
    int n=mp_encode(&bank,0,pat,sizeof pat);assert(n>0&&mp_lane_events(pat,n,2)==1);
    assert(!mp_lane_decode(&bank,SQ_SCENE_FIRST,0,pat,n,2));
    assert(bank.length[SQ_SCENE_FIRST][0]==3&&sq_get(&bank,SQ_SCENE_FIRST,0,0,60));
    assert(!sq_length(&bank,SQ_SCENE_FIRST,1,2)&&sq_put(&bank,SQ_SCENE_FIRST,1,0,70,100,2)==1);
    assert(!sq_length(&bank,SQ_SCENE_FIRST+1,0,4)&&sq_put(&bank,SQ_SCENE_FIRST+1,0,0,61,100,2)==1);
    assert(sq_encode_mask(&bank,project,255)>=0);
    sq_bind(&q,&bank);uint8_t slots[6]={0},keys[6]={0,1,255,255,255,255};
    assert(!sq_scene_request(&q,3,slots,keys,0,4));
    sq_scene_tick(&q,0,1,emit,0);assert(q.scene_active==3&&on[0][60]==1&&on[1][70]==1);
    sq_scene_tick(&q,1,1,emit,0);slots[0]=1;keys[0]=2;
    assert(!sq_scene_request(&q,1,slots,keys,1,4));
    sq_scene_tick(&q,2,1,emit,0);sq_scene_tick(&q,3,1,emit,0);assert(q.scene_key[0]==0);
    sq_scene_tick(&q,4,1,emit,0);assert(q.scene_key[0]==2&&q.scene_key[1]==1&&on[0][61]==1&&on[1][70]==3);
    unsigned step=q.next[0];keys[1]=255;assert(!sq_scene_request(&q,2,slots,keys,0,0));sq_scene_tick(&q,4,0,emit,0);
    assert(q.scene_active==1&&q.next[0]==step);
    for(unsigned i=5;i<=8;i++)sq_scene_tick(&q,i,1,emit,0);
    assert(!q.running&&!q.scene_active);sq_stop(&q,emit,0);assert(!q.scene);
    slots[0]=0;keys[0]=0;assert(!sq_scene_request(&q,1,slots,keys,0,14));
    for(unsigned grid=1;grid<14;grid++)sq_scene_tick(&q,grid,1,emit,0);
    assert(!q.scene_active&&q.prepared);sq_scene_tick(&q,14,1,emit,0);assert(q.scene_active==1);
    slots[0]=1;keys[0]=2;assert(!sq_scene_request(&q,1,slots,keys,0,14));
    for(unsigned grid=15;grid<28;grid++)sq_scene_tick(&q,grid,1,emit,0);
    assert(q.scene_key[0]==0&&q.prepared);sq_scene_tick(&q,28,1,emit,0);assert(q.scene_key[0]==2);
    sq_stop(&q,emit,0);
    mp_lane_clear(&bank,SQ_SCENE_FIRST,0);assert(!mp_lane_count(&bank,SQ_SCENE_FIRST,0)&&mp_lane_count(&bank,SQ_SCENE_FIRST,1)==1);
    puts("scene: 96 refs, 48 combos, CRC, isolated lane cache, quantized atomic switching, KEEP, STOP, ONCE PASS");
}
