/* SPDX-License-Identifier: GPL-3.0-only */
#include "sample_chop.h"
#include "browser.h"
#include <stdio.h>
#include <assert.h>
#include <string.h>
static unsigned fail,reads;
static int signal(void *ctx,uint32_t off,uint8_t *b,uint32_t n){
    (void)ctx;if(fail&&++reads==fail)return -1;
    assert(!(off&1u)&&!(n&1u));
    for(unsigned i=0;i<n;i+=2){
        uint32_t f=(off+i)/2u;
        unsigned s=((f>=1000&&f<1800)||(f>=3000&&f<3800)||(f>=6000&&f<6500))?10000:0;
        b[i]=(uint8_t)s;b[i+1]=(uint8_t)(s>>8);
    }
    return 0;
}
int main(void){
    sc_chop c;sc_reset(&c,7,10008);assert(sc_valid(&c,7,10008));
    assert(!sc_equal(&c,32)&&c.count==32&&c.edge[0]==7&&c.edge[32]==10008);
    for(unsigned i=0;i<c.count;i++)assert(c.edge[i+1]>c.edge[i]&&c.edge[i+1]-c.edge[i]>=312&&c.edge[i+1]-c.edge[i]<=313);
    assert(!sc_add(&c,8)&&!sc_remove(&c,0)&&!sc_remove(&c,32));
    assert(sc_remove(&c,1)&&sc_add(&c,8)==1&&!sc_add(&c,8));
    assert(!sc_move(&c,1,7)&&sc_move(&c,1,UINT32_MAX)&&c.edge[1]==c.edge[2]-1);
    sc_reset(&c,0,3);assert(sc_equal(&c,4)<0&&c.count==1);
    mw_wav w={.channels=1,.bits=16,.sample_rate=11025,.data_bytes=16000};se_edit e;assert(!se_init(&e,&w));
    sc_reset(&c,e.start,e.end);assert(sc_detect(&c,&e,signal,0,SC_SILENCE,500)==1);
    assert(c.count==3&&c.edge[0]==1000&&c.edge[1]==3000&&c.edge[2]==6000&&c.edge[3]==8000);
    assert(sc_detect(&c,&e,signal,0,SC_TRANSIENT,500)==1&&c.count==3);
    assert(sc_detect_gap(&c,&e,signal,0,SC_SILENCE,500,250)==1&&c.count==1);
    assert(sc_detect_gap(&c,&e,signal,0,SC_SILENCE,500,40)==1&&c.count==3);
    sc_chop previous=c;assert(sc_detect(&c,&e,signal,0,SC_SILENCE,20000)==0&&!memcmp(&c,&previous,sizeof c));
    fail=3;reads=0;assert(sc_detect(&c,&e,signal,0,SC_SILENCE,500)<0&&!memcmp(&c,&previous,sizeof c));
    st_track t={.mode=ST_MAP};mf_entry files[3]={{.cluster=10,.size=100},{.cluster=11,.size=200},{.cluster=12,.size=300}};
    assert(!st_map_range_free(&t,127,3)&&!st_map_assign_batch(&t,127,8,files,3));
    t.map[37].cluster=99;
    assert(!st_map_assign_batch(&t,36,8,files,3)&&!t.map[36].cluster&&t.map[37].cluster==99);
    t.map[37].cluster=0;files[1].size=0;
    assert(!st_map_assign_batch(&t,36,8,files,3)&&!t.map[36].cluster);
    files[1].size=200;assert(st_map_assign_batch(&t,36,8,files,3));
    for(unsigned i=0;i<3;i++)assert(t.map[36+i].cluster==files[i].cluster&&st_folder(t.map[36+i])==8&&st_category(t.map[36+i])==ST_SAMPLES);
    assert(!t.map[35].cluster&&!t.map[39].cluster);
    puts("Manual/equal/silence/transient chops, exact onset, cap, failure atomicity and consecutive MAP assignment PASS");
}
