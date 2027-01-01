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
static void put32(uint8_t *b,uint32_t v){for(unsigned i=0;i<4;i++)b[i]=(uint8_t)(v>>(8u*i));}
static int read_mem(void *ctx,uint32_t off,uint8_t *out,uint32_t n){if(off>140||n>140-off)return -1;memcpy(out,(uint8_t *)ctx+off,n);return 0;}
static void trailing_metadata(void){
    /* Conventional external smpl chunk AFTER data; our versioned fade
       extension is optional. Malformed or unsupported loop metadata is off. */
    uint8_t b[140]={0};memcpy(b,"RIFF",4);put32(b+4,128);memcpy(b+8,"WAVEfmt ",8);
    put32(b+16,16);b[20]=1;b[22]=1;put32(b+24,11025);put32(b+28,22050);b[32]=2;b[34]=16;
    memcpy(b+36,"data",4);put32(b+40,8);memcpy(b+52,"smpl",4);put32(b+56,60);
    put32(b+60+28,1);put32(b+60+44,1);put32(b+60+48,3);
    memcpy(b+120,"msxf",4);put32(b+124,8);put32(b+128,1);put32(b+132,1);
    mw_wav w;assert(!mw_parse(read_mem,b,sizeof b,&w)&&w.data_offset==44&&w.loop.start==1&&w.loop.end==4&&w.loop.fade==1&&!w.loop.tail);
    put32(b+4,132);put32(b+124,12);put32(b+128,2);put32(b+136,1);
    assert(!mw_parse(read_mem,b,sizeof b,&w)&&w.loop.fade==1&&w.loop.tail==1);
    put32(b+136,2);assert(!mw_parse(read_mem,b,sizeof b,&w)&&!w.loop.fade&&!w.loop.tail);
    put32(b+136,1);
    put32(b+132,10);assert(!mw_parse(read_mem,b,sizeof b,&w)&&w.loop.end==4&&!w.loop.fade);
    put32(b+60+40,1);assert(!mw_parse(read_mem,b,sizeof b,&w)&&!w.loop.end);
    put32(b+60+40,0);put32(b+60+48,UINT32_MAX);assert(!mw_parse(read_mem,b,sizeof b,&w)&&!w.loop.end);
}
int main(void){
    trailing_metadata();
    se_edit e;mw_wav w={.data_offset=44,.data_bytes=22400,.sample_rate=44100,.channels=1,.bits=16};source s={.samples=w.data_bytes/2};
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
    uint32_t cursor=0;assert(se_cursor_move(&e,&cursor,1)&&cursor==100);
    while(se_zoom(&e,1)){}
    assert(se_cursor_move(&e,&cursor,INT_MAX)&&cursor==e.samples-1&&e.view+e.span==e.samples);
    assert(se_cursor_move(&e,&cursor,INT_MIN)&&!cursor&&!e.view);
    assert(e.start==1&&e.end==11100);
    assert(!se_init(&e,&w)&&!e.loop.tail);
    e.loop_enabled=1;e.loop=(mw_loop){100,800,350,0};
    assert(se_loop_marker(&e,1,-2)&&e.loop.end==600&&e.loop.fade==250);
    e.loop=(mw_loop){100,800,20,0};
    assert(se_snap(&e,1,rd,&s)==1&&(e.loop.start&1u)&&(e.loop.end&1u)&&e.loop.start<e.loop.end);
    mw_loop before=e.loop;s.fail=1;
    assert(se_snap(&e,1,rd,&s)<0&&e.loop.start==before.start&&e.loop.end==before.end);
    s.fail=0;assert(se_marker(&e,0,10)&&e.loop.start>=e.start&&e.loop.end<=e.end);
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
