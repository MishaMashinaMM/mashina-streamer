/* SPDX-License-Identifier: GPL-3.0-only */
#include "sample_edit.h"
#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
typedef struct {uint32_t samples,reads,bytes;int fail;} source;
static int rd(void *ctx,uint32_t off,uint8_t *b,uint32_t n){
    source *s=ctx;
    assert(off>=44&&!(off&1u)&&!(n&1u)&&n<=512&&off-44<=2u*s->samples&&n<=2u*s->samples-(off-44));
    s->reads++;s->bytes+=n;if(s->fail)return -1;
    for(unsigned i=0;i<n;i+=2){uint32_t f=(off-44+i)/2u;b[i]=0;b[i+1]=(uint8_t)((f&1)?127:-128);}
    return 0;
}
int main(void){
    se_edit e;mw_wav w={44,22400,44100,1,16};source s={.samples=w.data_bytes/2};
    assert(!se_init(&e,&w)&&e.end==11200&&e.span==11200);
    assert(!se_scan(&e,rd,&s)&&!e.approximate&&s.bytes==22400);
    for(unsigned i=0;i<SE_COLS;i++)assert(e.peak[i][0]==-128&&e.peak[i][1]==127);
    assert(se_marker(&e,0,1)&&e.start==100);
    assert(se_marker(&e,1,-1)&&e.end==11100);
    assert(se_marker(&e,0,INT_MAX)&&e.start==e.end-1);
    assert(!se_marker(&e,0,1)&&!se_marker(&e,1,-1));
    assert(se_marker(&e,0,INT_MIN)&&e.start==0);
    while(se_zoom(&e,1)){}
    assert(e.span==SE_COLS);
    uint32_t old=e.start;assert(se_marker(&e,0,1)&&e.start==old+1);
    assert(se_scroll(&e,INT_MAX)&&e.view+e.span==e.samples);
    assert(!se_scroll(&e,1));
    assert(se_scroll(&e,INT_MIN)&&e.view==0);
    while(se_zoom(&e,-1)){}
    assert(e.span==e.samples&&e.view==0);
    w.data_bytes=400000000u;s=(source){.samples=w.data_bytes/2};
    assert(!se_init(&e,&w)&&!se_scan(&e,rd,&s)&&e.approximate);
    assert(s.reads==4u*SE_COLS&&s.bytes==512u*SE_COLS);
    assert(se_bin(&e,SE_COLS)==e.samples&&se_column(&e,0)==0&&se_column(&e,e.samples)==SE_COLS-1);
    s.fail=1;assert(se_scan(&e,rd,&s)<0&&!e.valid);
    w.data_bytes=2;s=(source){.samples=1};
    assert(!se_init(&e,&w)&&!se_scan(&e,rd,&s)&&!e.approximate);
    assert(!se_zoom(&e,1)&&!se_marker(&e,0,1)&&!se_marker(&e,1,-1));
    assert(se_column(&e,0)==0&&se_column(&e,1)==SE_COLS-1);
    w.data_bytes=3;assert(se_init(&e,&w)<0&&!e.valid);
    puts("sample editor: exact/overview peaks, bounded IO, zoom/scroll, frame bounds and errors PASS");
    return 0;
}
