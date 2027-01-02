/* SPDX-License-Identifier: GPL-3.0-only */
#include "crc32.h"
#include "song_store.h"
#include "sample_chop.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static sq_bank b;
static uint8_t wire[MP_WIRE_MAX],data[12000];
int main(void){
    static const uint8_t known[]="123456789";
    assert(stream_crc32(known,9)==0xcbf43926u);
    assert(stream_crc32(known,0)==0u);
    assert(~stream_crc32_update(stream_crc32_update(~0u,known,4),known+4,5)==0xcbf43926u);
    sq_init(&b);
    for(unsigned t=0;t<6;t++){
        assert(!sq_length(&b,7,t,64));
        assert(sq_put_timed(&b,7,t,63,127,100,64,23)==1);
        assert(sq_put(&b,7,t,0,0,127,1)==1);
    }
    int n=mp_encode(&b,7,wire,sizeof wire);mp_view v;
    assert(n>0&&mp_inspect(wire,n,&v)==12&&v.mask==63);
    for(unsigned t=0;t<6;t++){
        assert(v.first[t]==2*t&&v.count[t]==2);
        assert(!mp_lane_decode_view(&b,SQ_SCENE_FIRST,5-t,&v,t));
        const sq_note *a=sq_get(&b,SQ_SCENE_FIRST,5-t,63,127);
        assert(a&&a->duration==64&&a->phase==23);
    }
    wire[n-1]^=1;assert(mp_inspect(wire,n,&v)<0);wire[n-1]^=1;
    sm_ref r;assert(!sm_ref_from_pattern(&r,"BANK","MULTI",wire,n));
    sm_db d;sm_db_init(&d,data,sizeof data);
    for(unsigned i=0;i<256;i++){
        sm_row row;sm_row_init(&row,i+1>255?255:i+1);
        if(i%2==0)assert(!sm_assign(&row,6,&r,1));
        assert(!sm_db_add(&d,&row));
    }
    unsigned cursor;assert(!sm_db_row_offset(&d,250,&cursor));
    for(unsigned i=250;i<256;i++){
        sm_row sequential,random;
        assert(!sm_db_next_row(&d,&cursor,&sequential)&&!sm_db_row(&d,i,&random));
        assert(!memcmp(&sequential,&random,sizeof random));
    }
    assert(cursor==d.row_bytes&&sm_db_next_row(&d,&cursor,&(sm_row){0})<0);
    uint32_t edges[202];sc_chop chop;edges[201]=0x12345678u;
    sc_bind(&chop,edges,201);sc_reset(&chop,0,2000);
    assert(sc_capacity(&chop)==200&&!sc_equal(&chop,200)&&chop.count==200);
    assert(sc_equal(&chop,201)<0&&!sc_add(&chop,1)&&edges[201]==0x12345678u);
    sq_transport q;sq_capture cap={0};sq_bind(&q,&b);q.running=1;q.pattern=7;q.serial=0xfffffffeu;
    q.step[5]=63;assert(sq_record_on(&b,&q,&cap,1,5,126,127,0)==1);
    sq_capture_note note=sq_capture_get(&cap,1,126);
    assert(note.active&&note.pattern==7&&note.track==5&&note.step==63&&note.serial==0xfffffffeu);
    q.serial=1;sq_record_off(&b,&q,&cap,1,126,0);
    assert(!sq_capture_active(&cap,1,126)&&sq_get(&b,7,5,63,126)->duration==3);
    puts("CRC vector/incremental, six validated lanes, 256-row cursor, 200 CHOP cap and packed capture wrap PASS");
    return 0;
}
