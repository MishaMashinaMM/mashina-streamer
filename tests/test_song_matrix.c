/* SPDX-License-Identifier: GPL-3.0-only */
#include "song_matrix.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static sm_row rows[SG_ROWS];
static sm_binding bindings[256];
static sq_bank bank;
static sq_transport transport;
static unsigned on[SQ_TRACKS][128];
static void emit(void *ctx,unsigned kind,unsigned track,unsigned note,unsigned velocity){
    (void)ctx;(void)velocity;if(kind==SQ_ON)on[track][note]++;
}
static uint8_t wire[MP_WIRE_MAX];
static sm_ref ref(unsigned mask,const char *name){
    sm_ref r={0};strcpy(r.bank,"BANK");strcpy(r.name,name);r.mask=(uint8_t)mask;return r;
}
int main(void){
    sm_song s={.row=rows,.binding=bindings,.capacity=SG_ROWS,.binding_capacity=256};
    sm_ref drum=ref(1,"DR01"),bass=ref(8,"BS01"),multi=ref(11,"VERSE070");
    assert(!sm_insert(&s,0,0)&&!sm_insert(&s,1,0));
    assert(rows[0].repeat==1&&rows[0].steps==16);
    assert(!sm_assign(&rows[0],1,&drum,0)&&!sm_assign(&rows[0],2,&bass,0));
    unsigned lane=99;assert(sm_source(&rows[0],1,&lane)==&rows[0].cell[1]&&lane==3);
    sm_row before=rows[0];assert(sm_assign(&rows[0],3,&multi,0)==SM_CONFLICT&&!memcmp(&rows[0],&before,sizeof before));
    assert(!sm_assign(&rows[1],4,&multi,0)&&sm_is_multi(&rows[1]));
    assert(sm_assign(&rows[1],3,&drum,0)==SM_CONFLICT);
    assert(sm_source(&rows[1],3,&lane)&&lane==3&&!sm_source(&rows[1],2,&lane));
    assert(!sm_assign(&rows[1],3,&drum,1)&&!sm_is_multi(&rows[1])&&rows[1].cell[2].mask==1);
    assert(!sm_assign(&rows[1],4,&multi,1)&&sm_is_multi(&rows[1]));
    sm_binding a={0,1,SM_LAUNCH,SM_CC,15,24,1},b={0,2,SM_LAUNCH,SM_LOCAL,3,7,0};
    assert(!sm_learn(&s,&a,0)&&!sm_learn(&s,&b,0));
    sm_binding conflicting=a;conflicting.target=2;
    assert(sm_learn(&s,&conflicting,0)==SM_CONFLICT&&s.bindings==2);
    assert(!sm_learn(&s,&conflicting,1)&&sm_lookup(&s,SM_CC,15,24,1)->target==2);
    sm_binding full={1,4,SM_TOGGLE,SM_CC,15,24,2};assert(!sm_learn(&s,&full,0)&&sm_lookup(&s,SM_CC,15,24,2)->target==0);
    sm_binding all={0,0,SM_STOP_ALL,SM_CC,15,24,127};assert(!sm_learn(&s,&all,0));
    assert(!sm_insert(&s,1,1)&&s.bindings==4&&!memcmp(&rows[0],&rows[1],sizeof(sm_row)));
    assert(sm_lookup(&s,SM_CC,15,24,2)->row==2);
    assert(!sm_move(&s,2,0)&&sm_lookup(&s,SM_CC,15,24,2)->row==0&&sm_lookup(&s,SM_CC,15,24,1)->row==1);
    assert(!sm_delete(&s,2)&&s.count==2&&s.bindings==4);
    sm_active active;sm_active_init(&active);sm_plan p;
    assert(!sm_make_plan(&s,&active,0,0,SM_LAUNCH,&p)&&p.launch==11&&p.stop==(63^11));
    assert(active.origin[0]==SM_INACTIVE);sm_commit(&active,&p);assert(active.origin[0]==0&&active.origin[3]==0);
    rows[1].layer=SM_LAYER;rows[1].once=2;
    assert(!sm_make_plan(&s,&active,1,1,SM_LAUNCH,&p)&&p.launch==1&&p.once==1&&!p.stop);sm_commit(&active,&p);
    assert(!sm_make_plan(&s,&active,1,0,SM_LAUNCH,&p)&&p.launch==3&&!p.stop&&!p.once);sm_commit(&active,&p);
    assert(active.origin[0]==1&&active.origin[3]==0);
    assert(!sm_make_plan(&s,&active,0,0,SM_STOP,&p)&&p.stop==8);sm_commit(&active,&p);
    assert(active.origin[0]==1&&active.origin[1]==1&&active.origin[3]==SM_INACTIVE);
    assert(!sm_make_plan(&s,&active,1,0,SM_TOGGLE,&p)&&p.stop==3);sm_commit(&active,&p);
    assert(!sm_make_plan(&s,&active,1,0,SM_TOGGLE,&p)&&p.launch==3);sm_commit(&active,&p);
    sm_finished(&active,0,0);assert(active.origin[0]==1);
    sm_finished(&active,0,1);assert(active.origin[0]==SM_INACTIVE);
    assert(!sm_make_plan(&s,&active,0,2,SM_STOP_TRACK,&p)&&p.stop==2);sm_commit(&active,&p);
    assert(!sm_make_plan(&s,&active,0,0,SM_STOP_ALL,&p)&&p.stop==63);sm_commit(&active,&p);
    /* A checked row wire round trip, malformed rows do not overwrite destination. */
    uint8_t rowwire[SM_ROW_WIRE_MAX];sm_row decoded;
    int n=sm_row_encode(&rows[0],rowwire,sizeof rowwire);assert(n==24&&!sm_row_decode(&decoded,rowwire,n)&&!memcmp(&decoded,&rows[0],sizeof decoded));
    rowwire[5]=64;before=decoded;assert(sm_row_decode(&decoded,rowwire,n)<0&&!memcmp(&decoded,&before,sizeof before));
    n=sm_row_encode(&rows[1],rowwire,sizeof rowwire);assert(n==44&&!sm_row_decode(&decoded,rowwire,n)&&!memcmp(&decoded,&rows[1],sizeof decoded));
    rowwire[24]=0;assert(sm_row_decode(&decoded,rowwire,n)<0); /* duplicate cell */
    uint8_t trigger[SM_BIND_WIRE_SIZE];sm_binding out;
    assert(sm_binding_encode(&a,trigger,sizeof trigger)==7&&!sm_binding_decode(&out,trigger,7)&&!memcmp(&out,&a,sizeof a));
    trigger[6]=128;assert(sm_binding_decode(&out,trigger,7)<0);
    /* Checked pattern classification: source lane != destination, motion-only lanes count. */
    sq_init(&bank);assert(sq_put(&bank,0,3,0,60,100,1)==1);
    n=mp_encode(&bank,0,wire,sizeof wire);assert(n>0);
    sm_ref actual;assert(!sm_ref_from_pattern(&actual,"BANK","BASS",wire,n)&&actual.mask==8);
    assert(sq_put(&bank,0,0,0,61,100,1)==1);n=mp_encode(&bank,0,wire,sizeof wire);
    assert(!sm_ref_from_pattern(&actual,"BANK","MULTI",wire,n)&&actual.mask==9);
    wire[n-1]^=1;assert(sm_ref_from_pattern(&actual,"BANK","MULTI",wire,n)<0);
    assert(sq_put_timed(&bank,0,4,0,SQ_AUTO_FIRST,10,1,0)==1);
    n=mp_encode(&bank,0,wire,sizeof wire);
    assert(!sm_ref_from_pattern(&actual,"BANK","MOTION",wire,n)&&actual.mask==25);
    n=mp_encode(&bank,7,wire,sizeof wire);
    assert(n>0&&sm_ref_from_pattern(&actual,"BANK","EMPTY",wire,n)<0);
    /* Bridge the new plans to real independent-lane transport, not a
       simulated playback engine. Stage source files in inactive slots. */
    sq_init(&bank);
    assert(sq_put(&bank,0,3,0,60,100,1)==1);
    assert(!sq_length(&bank,0,3,4));n=mp_encode(&bank,0,wire,sizeof wire);
    assert(!mp_lane_decode(&bank,SQ_SCENE_FIRST,0,wire,n,3));
    assert(!mp_lane_decode(&bank,SQ_SCENE_FIRST,1,wire,n,3));
    assert(sq_put(&bank,1,0,0,61,100,1)==1);
    n=mp_encode(&bank,1,wire,sizeof wire);
    assert(!mp_lane_decode(&bank,SQ_SCENE_FIRST+1,0,wire,n,0));
    sq_bind(&transport,&bank);sm_active_from_transport(&active,&transport);
    uint8_t slots[6]={0};
    p=(sm_plan){.launch=3,.row=0};
    assert(!sm_queue_plan(&transport,&p,slots,4));
    sq_scene_tick(&transport,0,1,emit,0);
    sm_active_from_transport(&active,&transport);
    assert(active.origin[0]==0&&active.origin[1]==0&&on[0][60]==1&&on[1][60]==1);
    p=(sm_plan){.launch=1,.row=1};slots[0]=1;
    assert(!sm_queue_plan(&transport,&p,slots,4));
    for(unsigned tick=1;tick<4;tick++)sq_scene_tick(&transport,tick,1,emit,0);
    sm_active_from_transport(&active,&transport);assert(active.origin[0]==0); /* not committed early */
    sq_scene_tick(&transport,4,1,emit,0);
    sm_active_from_transport(&active,&transport);assert(active.origin[0]==1&&active.origin[1]==0&&on[0][61]==1);
    assert(!sm_make_plan(&s,&active,0,0,SM_STOP,&p)&&p.stop==2);
    assert(!sm_queue_plan(&transport,&p,slots,0));
    sq_scene_tick(&transport,4,0,emit,0);sm_active_from_transport(&active,&transport);
    assert(active.origin[0]==1&&active.origin[1]==SM_INACTIVE);
    /* Moving the mapped row beyond first 16 retains its identity but disarms it. */
    while(s.count<SG_ROWS)assert(!sm_insert(&s,s.count,0));
    assert(sm_insert(&s,SG_ROWS,0)<0&&!sm_move(&s,0,255)&&!sm_lookup(&s,SM_CC,15,24,2));
    assert(!sm_move(&s,255,0)&&sm_lookup(&s,SM_CC,15,24,2)->row==0);
    assert(!sm_delete(&s,0)&&!sm_lookup(&s,SM_CC,15,24,2)&&sm_lookup(&s,SM_CC,15,24,127));
    /* All 96 cells and 16 rows can independently learn one CC value. */
    s.count=s.bindings=0;
    for(unsigned r=0;r<SM_LIVE_ROWS;r++){assert(!sm_insert(&s,r,0));
        for(unsigned t=1;t<=SQ_TRACKS;t++)assert(!sm_assign(&rows[r],t,&drum,0));}
    for(unsigned r=0;r<SM_LIVE_ROWS;r++)for(unsigned t=0;t<=SQ_TRACKS;t++){
        sm_binding m={(uint8_t)r,(uint8_t)t,SM_LAUNCH,SM_CC,15,24,(uint8_t)(r*7+t+1)};
        assert(!sm_learn(&s,&m,0));
    }
    assert(s.bindings==112&&sm_lookup(&s,SM_CC,15,24,112)->target==6);
    puts("song matrix row, trigger and live planning tests passed");return 0;
}
