/* SPDX-License-Identifier: GPL-3.0-only */
#include "sample_edit.h"
#include <string.h>
static uint32_t minimum(uint32_t a,uint32_t b){return a<b?a:b;}
int se_init(se_edit *e,const mw_wav *w){
    memset(e,0,sizeof *e);
    if(!w||!w->data_bytes||(w->data_bytes&1u)||w->data_offset>UINT32_MAX-w->data_bytes||
       w->channels!=1||w->bits!=16||(w->sample_rate!=11025&&w->sample_rate!=22050&&w->sample_rate!=44100))return -1;
    e->samples=e->end=e->span=w->data_bytes/2u;e->rate=w->sample_rate;e->data_offset=w->data_offset;
    e->valid=e->plot_dirty=1;e->drawn_start=e->drawn_end=-2;return 0;
}
static uint32_t moved(uint32_t value,int delta,uint32_t step,uint32_t low,uint32_t high){
    unsigned n=delta<0?0u-(unsigned)delta:(unsigned)delta;
    uint32_t room=delta<0?value-low:high-value;
    if(n>room/step)return delta<0?low:high;
    return delta<0?value-n*step:value+n*step;
}
int se_marker(se_edit *e,unsigned end,int delta){
    if(!e->valid||!delta)return 0;
    uint32_t *p=end?&e->end:&e->start,old=*p;
    uint32_t step=e->span/SE_COLS;if(!step)step=1;
    *p=moved(*p,delta,step,end?e->start+1u:0u,end?e->samples:e->end-1u);
    if(old==*p)return 0;
    uint32_t view=e->view;
    if(*p<view)view=*p;
    else if(*p>view+e->span)view=*p-e->span;
    view=minimum(view,e->samples-e->span);
    if(view!=e->view){e->view=view;e->plot_dirty=1;}
    return 1;
}
int se_zoom(se_edit *e,int delta){
    if(!e->valid||!delta)return 0;
    uint32_t span=e->span,lo=minimum(e->samples,SE_COLS);
    if(delta>0){span=(span+1u)/2u;if(span<lo)span=lo;}
    else span=span>e->samples/2u?e->samples:span*2u;
    if(span==e->span)return 0;
    uint32_t center=e->view+e->span/2u;
    e->view=minimum(center>span/2u?center-span/2u:0,e->samples-span);
    e->span=span;e->plot_dirty=1;return 1;
}
int se_scroll(se_edit *e,int delta){
    if(!e->valid||!delta)return 0;
    uint32_t step=e->span/4u;if(!step)step=1;
    uint32_t v=moved(e->view,delta,step,0,e->samples-e->span);
    if(v==e->view)return 0;
    e->view=v;e->plot_dirty=1;return 1;
}
uint32_t se_bin(const se_edit *e,unsigned col){
    if(col>SE_COLS)col=SE_COLS;
    return e->view+(e->span/SE_COLS)*col+(e->span%SE_COLS)*col/SE_COLS;
}
int se_column(const se_edit *e,uint32_t frame){
    if(frame<e->view)return -1;
    if(frame>e->view+e->span)return SE_COLS;
    if(frame==e->view)return 0;
    if(frame==e->view+e->span)return SE_COLS-1;
    unsigned lo=0,hi=SE_COLS;
    while(hi-lo>1u){unsigned mid=(lo+hi)/2u;if(se_bin(e,mid)<=frame)lo=mid;else hi=mid;}
    return (int)lo;
}
unsigned se_style(unsigned col,int start,int end){
    int c=(int)col;
    if(c==start&&c==end)return 4;
    if(c==start)return 2;
    if(c==end)return 3;
    return c>start&&c<end?1u:0u;
}
static int scan_samples(const se_edit *e,mw_read_at_fn rd,void *ctx,uint32_t a,unsigned n,int *lo,int *hi){
    uint8_t b[512];
    if(!n||n>256u||a>=e->samples||n>e->samples-a||rd(ctx,e->data_offset+2u*a,b,2u*n))return -1;
    for(unsigned i=0;i<n;i++){
        int v=b[i*2u+1u];if(v>=128)v-=256;
        if(v<*lo)*lo=v;
        if(v>*hi)*hi=v;
    }
    return 0;
}
int se_scan(se_edit *e,mw_read_at_fn rd,void *ctx){
    if(!e->valid||!rd)return -1;
    e->approximate=0;
    for(unsigned col=0;col<SE_COLS;col++){
        uint32_t a=se_bin(e,col),b=se_bin(e,col+1u);
        if(a==b)b=a+1u;
        unsigned n=b-a;int lo=127,hi=-128;
        if(n<=256u){
            if(scan_samples(e,rd,ctx,a,n,&lo,&hi))goto fail;
        }else{
            /* Bounded approximate overview: four evenly spaced windows
               per column. At fine zoom all visible frames are read. */
            e->approximate=1;
            for(unsigned j=0;j<4;j++){
                uint32_t d=n-64u,at=a+(d/3u)*j+(d%3u)*j/3u;
                if(scan_samples(e,rd,ctx,at,64u,&lo,&hi))goto fail;
            }
        }
        e->peak[col][0]=(int8_t)lo;e->peak[col][1]=(int8_t)hi;
    }
    e->plot_dirty=1;return 0;
fail:
    e->valid=0;e->plot_dirty=1;return -1;
}
