/* SPDX-License-Identifier: GPL-3.0-only */
#include "song_store.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint8_t data[12288],scratch[12288],copy[12288],wire[32768];
static sq_bank bank,other;
static sg_motion motion,other_motion;
static sm_ref ref(const char *name,unsigned mask){sm_ref r={0};strcpy(r.bank,"BANK");strcpy(r.name,name);r.mask=(uint8_t)mask;return r;}
static uint32_t crc(const uint8_t *p,unsigned n){uint32_t c=~0u;while(n--){c^=*p++;for(unsigned j=0;j<8;j++)c=(c>>1)^(0xedb88320u&(0u-(c&1u)));}return ~c;}
static void fix_crc(uint8_t *p,unsigned n){uint32_t c=crc(p,n-4);for(unsigned i=0;i<4;i++)p[n-4+i]=(uint8_t)(c>>(8*i));}
int main(void){
    sm_db d,e;sm_db_init(&d,data,sizeof data);sm_db_init(&e,copy,sizeof copy);
    sm_row r;sm_row_init(&r,32);sm_ref a=ref("DR01",1),b=ref("BS01",4);
    assert(!sm_assign(&r,1,&a,0)&&!sm_assign(&r,2,&b,0)&&!sm_assign(&r,3,&b,0));
    r.repeat=3;r.layer=SM_LAYER;r.once=2;
    for(unsigned i=0;i<SG_ROWS;i++)assert(!sm_db_add(&d,&r));
    assert(d.rows==256&&d.refs==2&&d.row_bytes==2816&&sm_db_size(&d)==2854);
    sm_row p;assert(!sm_db_row(&d,255,&p)&&!memcmp(&r,&p,sizeof r));
    assert(!sm_db_settings(&d,255,99,255,SM_REPLACE,127));
    assert(!sm_db_row(&d,255,&p)&&p.repeat==99&&p.steps==255&&p.layer==SM_REPLACE&&p.once==127&&!memcmp(p.cell,r.cell,sizeof p.cell));
    assert(sm_db_settings(&d,255,0,255,SM_REPLACE,127)==SM_INVALID);
    assert(!sm_db_settings(&d,255,r.repeat,r.steps,r.layer,r.once));
    for(unsigned i=0;i<16;i++)for(unsigned t=0;t<=3;t++){
        sm_binding m={(uint8_t)i,(uint8_t)t,SM_LAUNCH,SM_CC,15,24,(uint8_t)(i*4+t+1)};
        assert(!sm_db_learn(&d,&m,0));
    }
    sm_binding k={0,2,SM_STOP,SM_LOCAL,2,8,0},out;
    assert(!sm_db_learn(&d,&k,0)&&sm_db_lookup(&d,SM_LOCAL,2,8,0,&out)==1&&out.target==2);
    sm_binding dup=k;dup.row=1;assert(sm_db_learn(&d,&dup,0)==SM_CONFLICT);
    assert(!sm_db_edit(&d,scratch,sizeof scratch,SM_DB_MOVE,0,255,0));
    assert(sm_db_lookup(&d,SM_LOCAL,2,8,0,&out)==0);
    assert(!sm_db_edit(&d,scratch,sizeof scratch,SM_DB_MOVE,255,0,0));
    assert(sm_db_lookup(&d,SM_LOCAL,2,8,0,&out)==1&&out.row==0);
    assert(!sm_db_edit(&d,scratch,sizeof scratch,SM_DB_DELETE,0,0,0)&&d.rows==255&&d.bindings==60);
    assert(!sm_db_edit(&d,scratch,sizeof scratch,SM_DB_DUP,1,0,0)&&d.rows==256&&d.bindings==60);
    assert(sm_db_lookup(&d,SM_CC,15,24,9,&out)==1&&out.row==2);
    sm_ref m=ref("MULTI",11);assert(!sm_assign(&r,5,&m,1));
    assert(!sm_db_edit(&d,scratch,sizeof scratch,SM_DB_SET,0,0,&r)&&d.refs==3&&d.bindings==57);
    assert(!sm_db_row(&d,0,&p)&&sm_is_multi(&p));
    sm_active active;sm_active_init(&active);sm_plan plan;
    assert(!sm_db_plan(&d,&active,0,0,SM_LAUNCH,&plan)&&plan.launch==11&&plan.row==0&&!plan.stop);
    sm_commit(&active,&plan);assert(active.origin[3]==0);assert(!sm_db_plan(&d,&active,0,0,SM_STOP,&plan)&&plan.stop==11);
    unsigned old_n=sm_db_size(&d);memcpy(copy,data,old_n);
    assert(sm_db_edit(&d,scratch,32,SM_DB_SET,1,0,&r)==SM_FULL&&old_n==sm_db_size(&d)&&!memcmp(copy,data,old_n));
    sq_init(&bank);sq_init(&other);
    assert(sg_motion_put(&motion,&bank,0,5,10,1)==1);
    assert(sg_motion_put(&motion,&bank,0,10,SG_AUTO_RELEASE,0)==1);
    assert(sg_motion_put(&motion,&bank,25,48,10,0)==1);
    d.quant=4;int n=sm_doc_encode(&d,&motion,&bank,wire,sizeof wire);assert(n>0);
    assert(!sm_doc_decode(&e,&other_motion,&other,wire,n));
    assert(e.quant==4&&d.rows==e.rows&&d.refs==e.refs&&d.bindings==e.bindings&&
       sm_db_size(&d)==sm_db_size(&e)&&!memcmp(d.data,e.data,sm_db_size(&d)));
    const sq_note *point=sg_motion_get(&other_motion,&other,0,5);assert(point&&point->velocity==10&&(point->phase>>7));
    assert(other_motion.count==3&&sg_motion_get(&other_motion,&other,0,10)->velocity==SG_AUTO_RELEASE);
    wire[n-1]^=1;assert(sm_doc_decode(&e,&other_motion,&other,wire,n)<0&&e.rows==256&&other_motion.count==3);wire[n-1]^=1;
    /* Forged CRC with invalid row dictionary ID must still be rejected. */
    uint8_t lo=wire[SM_DOC_HEADER+5],hi=wire[SM_DOC_HEADER+6];
    wire[SM_DOC_HEADER+5]=255;wire[SM_DOC_HEADER+6]=255;fix_crc(wire,n);
    assert(sm_doc_decode(&e,&other_motion,&other,wire,n)<0&&e.rows==256&&other_motion.count==3);
    wire[SM_DOC_HEADER+5]=lo;wire[SM_DOC_HEADER+6]=hi;fix_crc(wire,n);
    assert(!sm_doc_decode(&e,&other_motion,&other,wire,n));
    /* One former row per distinct pattern still fits with additional
       destination cells, without reserving dense 30KB rows. */
    sm_db_init(&d,data,sizeof data);
    for(unsigned i=0;i<SG_ROWS;i++){
        char name[9];snprintf(name,sizeof name,"P%07u",i);
        a=ref(name,1);sm_row_init(&r,16);assert(!sm_assign(&r,1,&a,0)&&!sm_assign(&r,2,&b,0));
        assert(!sm_db_add(&d,&r));
    }
    assert(d.refs==257&&sm_db_size(&d)<7500);
    assert(sm_doc_encode(&d,&motion,&bank,wire,16)==SM_FULL); /* short output rejected */
    /* Full LIVE matrix: 96 distinct references and exact CC values, plus
       freely assigned local combinations and 16 whole-row mappings. */
    sm_db_init(&d,data,11200);d.index_reserve=SM_INDEX_REF_SIZE;
    for(unsigned row=0;row<SM_LIVE_ROWS;row++){
        sm_row_init(&r,16);
        for(unsigned t=0;t<6;t++){char name[9];snprintf(name,sizeof name,"P%07u",row*6+t);a=ref(name,1u<<t);assert(!sm_assign(&r,t+1,&a,0));}
        assert(!sm_db_add(&d,&r));
        for(unsigned t=0;t<6;t++){
            sm_binding cc={(uint8_t)row,(uint8_t)(t+1),SM_LAUNCH,SM_CC,0,24,(uint8_t)(row*6+t+1)};
            sm_binding key={(uint8_t)row,(uint8_t)(t+1),SM_LAUNCH,SM_LOCAL,(uint8_t)t,(uint8_t)row,0};
            assert(!sm_db_learn(&d,&cc,0)&&!sm_db_learn(&d,&key,0));
        }
        sm_binding cc={(uint8_t)row,0,SM_LAUNCH,SM_CC,0,24,(uint8_t)(97+row)};
        assert(!sm_db_learn(&d,&cc,0));
    }
    assert(d.refs==96&&d.bindings==208&&sm_db_lookup(&d,SM_CC,0,24,96,&out)==1&&out.row==15&&out.target==6);
    assert(sm_doc_encode(&d,&motion,&bank,wire,sizeof wire)>0);
    /* Physical index reserve is never consumed by packed row edits or trigger learning. */
    sm_db_init(&d,data,45);d.index_reserve=SM_INDEX_REF_SIZE;
    sm_row_init(&r,16);a=ref("ONE",1);assert(!sm_assign(&r,1,&a,0)&&!sm_db_add(&d,&r));
    assert(d.refs==1&&sm_db_size(&d)==26);
    assert(!sm_db_add(&d,&r)&&sm_db_size(&d)==33);
    assert(sm_db_add(&d,&r)==SM_FULL&&d.rows==2);
    puts("packed SONG/LIVE store, dedup, edit transactions, MSG4 motion and triggers PASS");return 0;
}
