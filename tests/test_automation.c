/* SPDX-License-Identifier: GPL-3.0-only */
#include "sequencer.h"
#include "patterns.h"
#include "seq_edit.h"
#include "macros.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static sq_bank b,copy;
static sq_transport q;
static sqe_work edit;
static uint8_t wire[MP_WIRE_MAX],project[SQ_WIRE_SIZE],midi1[32768],midi2[32768];
static unsigned value[6][SQ_AUTO_TARGETS],resets[6],notes;
static void emit(void *ctx,unsigned kind,unsigned t,unsigned n,unsigned v){
    (void)ctx;
    if(kind==SQ_AUTOMATION){assert(t<6&&n<SQ_AUTO_TARGETS);value[t][n]=v;}
    else if(kind==SQ_AUTO_RESET){resets[t]++;memset(value[t],0,sizeof value[t]);}
    else if(kind==SQ_ON){assert(n<128);if(t==0&&n==60)assert(value[0][CT_VOLUME]==20||!q.auto_enabled);notes++;}
}
/* Test the actual pitch-engine clock callback, with no sample IO. */
static pv_player player;
static void render_motion(void *ctx,unsigned kind,unsigned t,unsigned id,unsigned v){
    pv_player *p=ctx;assert(t<6);
    if(kind==SQ_AUTOMATION)cc_live_set(id,&p->track[t],v);
    else if(kind==SQ_AUTO_RESET)p->track[t].attenuation=30;
}
static int point(unsigned p,unsigned t,unsigned s,unsigned id,unsigned v,unsigned linear){
    return sq_put_timed(&b,p,t,s,SQ_AUTO_FIRST+id,v,1+linear,0);
}
static const unsigned edges[]={3,5,6,24,27,93,94,95,96,150};
static unsigned edge_count,calls,all_ticks,base_tick;
static void sparse_clock(void *ctx,uint32_t now){
    pv_player *p=ctx;calls++;
    if((int32_t)(now-p->motion_deadline)<0)return;
    assert(now==p->motion_deadline);
    unsigned tick=now-base_tick;
    unsigned phase=p->clock_phase/(PV_GRID_DEN/SQ_PHASES);
    assert(p->clock_phase-phase*(PV_GRID_DEN/SQ_PHASES)<4u*p->bpm);
    if(all_ticks){
        edge_count++;if(edge_count==150){p->motion_grid=0;return;}
        p->motion_deadline=now+1u;
    }else{
        assert(tick==edges[edge_count++]);
        if(edge_count==sizeof edges/sizeof edges[0]){p->motion_grid=0;return;}
        p->motion_deadline=base_tick+edges[edge_count];
    }
}
static unsigned clock_check(unsigned bpm,unsigned dense){
    memset(&player,0,sizeof player);player.bpm=player.clock_bpm=(uint8_t)bpm;
    /* Start near 32-bit PPQN wrap; both sides must keep exact sample edges. */
    player.clock_steps=UINT32_MAX/SQ_PHASES;player.clock_phase=0;
    player.motion_grid=1;player.motion_tick=sparse_clock;base_tick=pv_clock_time(&player);
    edge_count=calls=0;all_ticks=dense;
    player.motion_deadline=base_tick+(dense?1u:edges[0]);
    pv_output output={0};int32_t pcm[256];
    for(unsigned j=0;player.motion_grid&&j<5000;j++)pv_render_stereo(&player,pcm,128,&output,0,0,0,0);
    assert(!player.motion_grid&&edge_count==(dense?150u:sizeof edges/sizeof edges[0]));
    return calls;
}
static void relink_check(void){
    sq_init(&b);assert(!sq_length(&b,0,0,SQ_STEPS));unsigned seed=831u;
    for(unsigned i=0;i<1000;i++){
        seed=seed*1664525u+1013904223u;
        unsigned step=(seed>>20)%SQ_STEPS,id=(seed>>12)%SQ_AUTO_TARGETS,n=SQ_AUTO_FIRST+id;
        if(seed&8u)(void)sq_remove(&b,0,0,step,n);
        else {unsigned v=(seed&16u)?0u:SQ_AUTO_RELEASE;assert(sq_put_timed(&b,0,0,step,n,v,v==SQ_AUTO_RELEASE?1u:1u+(seed&1u),0)==1);}
        copy=b;sq_auto_relink(&copy,0,0);
        assert(!memcmp(&b,&copy,sizeof b));
    }
}
int main(void){
    sq_init(&b);sq_bind(&q,&b);sqe_init(&edit);
    assert(!sq_length(&b,0,0,4));
    assert(point(0,0,0,CT_VOLUME,20,1)==1);
    assert(point(0,0,2,CT_VOLUME,80,0)==1);
    assert(point(0,0,1,CT_PAN,200,0)==1);
    assert(point(0,0,3,CT_PAN,0,0)==1);
    assert(point(0,0,3,CT_PAN,0,0)==1&&b.count==4);
    assert(point(0,0,0,CT_PAN,201,0)==-1);
    assert(point(0,0,0,CT_TRANSPOSE,0,0)==-1);
    assert(sq_first_note(&b,0,0,55)==55);
    assert(sq_put(&b,0,0,0,60,100,1)==1);
    sq_request(&q,0,0,0,0);sq_tick(&q,0,emit,0);assert(value[0][CT_VOLUME]==20&&notes==1);
    sq_tick(&q,1,emit,0);assert(value[0][CT_VOLUME]==50&&value[0][CT_PAN]==200);
    sq_tick(&q,2,emit,0);assert(value[0][CT_VOLUME]==80);
    sq_tick(&q,3,emit,0);assert(value[0][CT_PAN]==0);
    sq_tick(&q,4,emit,0);assert(resets[0]==1&&value[0][CT_VOLUME]==20);
    sq_auto_enable(&q,0,emit,0);assert(resets[0]==2);
    sq_tick(&q,5,emit,0);assert(value[0][CT_PAN]==0);
    sq_stop(&q,emit,0);sq_auto_enable(&q,1,emit,0);
    int len=mp_encode(&b,0,wire,sizeof wire);assert(len>0&&!memcmp(wire,"MPT3",4));
    sq_init(&copy);assert(!mp_decode(&copy,0,wire,len));
    assert(sq_get(&copy,0,0,0,SQ_AUTO_FIRST+CT_VOLUME)->phase==80);
    assert(!sq_encode(&b,project)&&!sq_decode(&copy,project));
    assert(sq_get(&copy,0,0,3,SQ_AUTO_FIRST+CT_PAN)->velocity==0);
    assert(!mp_lane_decode(&copy,SQ_SCENE_FIRST,2,wire,len,0));
    assert(sq_get(&copy,SQ_SCENE_FIRST,2,0,SQ_AUTO_FIRST+CT_VOLUME)->velocity==20);
    sq_bind(&q,&copy);uint8_t slots[6]={0},keys[6]={0};
    assert(!sq_scene_request(&q,4,slots,keys,4,0));sq_scene_tick(&q,0,1,emit,0);
    assert(value[2][CT_VOLUME]==20);sq_scene_tick(&q,1,1,emit,0);assert(value[2][CT_VOLUME]==50);
    sq_scene_tick(&q,2,1,emit,0);sq_scene_tick(&q,3,1,emit,0);sq_scene_tick(&q,4,1,emit,0);
    assert(resets[2]==1&&!q.scene_active);
    sq_bind(&q,&b);assert(!sq_prepare_replace(&q,0,0)&&q.replace_count==1);
    sq_request(&q,0,0,0,0);q.replace_armed=1;sq_tick(&q,0,emit,0);
    assert(b.count==4&&!sq_get(&b,0,0,0,60)&&sq_get(&b,0,0,0,SQ_AUTO_FIRST+CT_VOLUME));sq_stop(&q,emit,0);
    assert(sq_put(&b,0,0,0,60,100,1)==1);
    sqe_selection sel={.scope=SQE_TRACK,.track=0,.first=0,.last=63,.note=60};
    assert(sqe_transform(&edit,&b,0,sel,SQE_TRANSPOSE,1)==1);
    assert(sq_get(&b,0,0,0,61)&&sq_get(&b,0,0,0,SQ_AUTO_FIRST+CT_VOLUME));
    assert(sqe_copy(&edit,&b,0,sel)==1&&sqe_paste(&edit,&b,1,3,0)==1);
    assert(sq_get(&b,1,3,0,SQ_AUTO_FIRST+CT_VOLUME)->velocity==20);
    assert(sqe_duplicate(&edit,&b,0,2)==1);
    assert(sq_remove(&b,0,0,2,SQ_AUTO_FIRST+CT_VOLUME)==1);
    assert((sq_get(&b,0,0,0,SQ_AUTO_FIRST+CT_VOLUME)->duration&127)==0);
    uint8_t ch[6]={0};int n=sq_midi_export(&b,0,120,ch,midi1,sizeof midi1);
    assert(n>0);
    assert(sq_remove(&b,0,0,0,SQ_AUTO_FIRST+CT_VOLUME)==1);
    assert(sq_remove(&b,0,0,1,SQ_AUTO_FIRST+CT_PAN)==1);
    assert(sq_remove(&b,0,0,3,SQ_AUTO_FIRST+CT_PAN)==1);
    assert(sq_midi_export(&b,0,120,ch,midi2,sizeof midi2)==n&&!memcmp(midi1,midi2,n));
    pv_track rt={0};cc_live_set(CT_VOLUME,&rt,0);assert(rt.attenuation==100);
    cc_live_set(CT_PAN,&rt,200);assert(rt.pan==100);cc_live_set(CT_FILTER_MIX,&rt,0);assert(cc_live_get(CT_FILTER_MIX,&rt)==0);
    sq_init(&b);sq_bind(&q,&b);assert(!sq_length(&b,0,0,4));assert(point(0,0,0,CT_VOLUME,0,1)==1&&point(0,0,2,CT_VOLUME,100,0)==1);
    player.clock_edge=1;player.bpm=player.clock_bpm=120;player.clock_cycle=128;player.bar_ticks=16;player.beat_ticks=4;
    pv_seq_attach(&player,&q,0);player.automation=render_motion;pv_output output={0};int32_t pcm[256];
    sq_request(&q,0,0,0,0);pv_render_stereo(&player,pcm,1,&output,0,0,0,0);assert(player.track[0].attenuation==100);
    for(unsigned i=0;i<44;i++)pv_render_stereo(&player,pcm,128,&output,0,0,0,0);
    assert(player.track[0].attenuation==50);pv_seq_stop(&player);assert(player.track[0].attenuation==30);
    sq_init(&b);for(unsigned i=0;i<SQ_EVENTS;i++)assert(sq_put(&b,0,0,i/128u,i%128u,100,1)==1);
    assert(point(0,0,0,CT_VOLUME,20,0)==0&&b.used[0]==SQ_EVENTS);
    assert(sq_remove(&b,0,0,0,0)==1&&point(0,0,0,CT_VOLUME,20,0)==1&&point(0,0,0,CT_VOLUME,80,1)==1&&b.used[0]==SQ_EVENTS);
    relink_check();
    for(unsigned bpm=120;bpm<=240;bpm+=120){
        unsigned sparse=clock_check(bpm,0),dense=clock_check(bpm,1);assert(sparse<dense);
        printf("96 PPQN at %u BPM: sparse vs every-tick render callbacks %u vs %u; exact edges PASS\n",bpm,sparse,dense);
    }
    puts("pattern automation: hold/linear, zero/full values, loop/stop/bypass, scene lane remap, MPT3/project, REPLACE, edit/copy/duplicate and MIDI isolation PASS");
}
