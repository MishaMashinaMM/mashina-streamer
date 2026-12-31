/* SPDX-License-Identifier: GPL-3.0-only */
#include "sample_chop.h"
#include <string.h>
void sc_reset(sc_chop *c,uint32_t start,uint32_t end){memset(c,0,sizeof *c);if(start<end){c->count=1;c->edge[0]=start;c->edge[1]=end;}}
int sc_valid(const sc_chop *c,uint32_t start,uint32_t end){
    if(!c||!c->count||c->count>SC_MAX||c->edge[0]<start||c->edge[c->count]>end)return 0;
    for(unsigned i=0;i<c->count;i++)if(c->edge[i]>=c->edge[i+1])return 0;
    return 1;
}
int sc_add(sc_chop *c,uint32_t frame){
    if(!c||!c->count||c->count>=SC_MAX||frame<=c->edge[0]||frame>=c->edge[c->count])return 0;
    unsigned i=1;while(i<c->count&&c->edge[i]<frame)i++;
    if(c->edge[i]==frame)return 0;
    for(unsigned j=c->count+1;j>i;j--)c->edge[j]=c->edge[j-1];
    c->edge[i]=frame;c->count++;return (int)i;
}
int sc_remove(sc_chop *c,unsigned index){
    if(!c||c->count>SC_MAX||!index||index>=c->count)return 0;
    for(unsigned j=index;j<c->count;j++)c->edge[j]=c->edge[j+1];
    c->count--;return 1;
}
int sc_move(sc_chop *c,unsigned index,uint32_t frame){
    if(!c||c->count>SC_MAX||!index||index>=c->count)return 0;
    if(frame<=c->edge[index-1])frame=c->edge[index-1]+1;
    if(frame>=c->edge[index+1])frame=c->edge[index+1]-1;
    if(frame==c->edge[index])return 0;
    c->edge[index]=frame;return 1;
}
int sc_equal(sc_chop *c,unsigned count){
    if(!c||!c->count||c->count>SC_MAX||!count||count>SC_MAX)return -1;
    uint32_t a=c->edge[0],b=c->edge[c->count],n=b-a;if(count>n)return -1;
    c->count=count;for(unsigned i=0;i<=count;i++)c->edge[i]=a+n/count*i+(n%count)*i/count;
    return 0;
}
int sc_detect_gap(sc_chop *c,const se_edit *e,mw_read_at_fn read,void *ctx,unsigned mode,unsigned threshold,unsigned ms){
    if(!c||!e||!e->valid||!read||e->start>=e->end||e->end>e->samples||
       (mode!=SC_SILENCE&&mode!=SC_TRANSIENT)||!threshold||threshold>32768u||ms<5||ms>2000)return -1;
    sc_chop result;sc_reset(&result,e->start,e->end);
    uint8_t buf[512];uint32_t window=e->rate/200u,min_gap=e->rate*ms/1000u;
    if(!window||window>256||!min_gap)return -1;
    uint32_t quiet=min_gap,last=e->start,env=0;unsigned heard=0;
    for(uint32_t at=e->start;at<e->end;){
        uint32_t n=e->end-at;if(n>window)n=window;
        if(read(ctx,e->data_offset+2u*at,buf,2u*n))return -1;
        unsigned peak=0;uint32_t onset=at;unsigned crossed=0;
        for(unsigned j=0;j<n;j++){
            int x=(int)(buf[2*j]|(unsigned)buf[2*j+1]<<8);if(x>=32768)x-=65536;
            unsigned a=(unsigned)(x<0?-x:x);
            if(a>peak)peak=a;
            if(!crossed&&a>=threshold){onset=at+j;crossed=1;}
        }
        if(crossed){
            unsigned trigger=mode==SC_SILENCE?quiet>=min_gap:peak>=2u*env&&peak>env+threshold/2u;
            if(!heard){result.edge[0]=onset;last=onset;heard=1;}
            else if(trigger&&onset-last>=min_gap&&sc_add(&result,onset))last=onset;
            quiet=0;
        }else quiet=quiet>=min_gap?min_gap:quiet+n;
        env=(3u*env+peak)/4u;
        at+=n;
        if(result.count==SC_MAX)break; /* final region still includes all remaining frames */
    }
    if(!heard)return 0;
    *c=result;return 1;
}

int sc_detect(sc_chop *c,const se_edit *e,mw_read_at_fn read,void *ctx,unsigned mode,unsigned threshold){return sc_detect_gap(c,e,read,ctx,mode,threshold,40);}
