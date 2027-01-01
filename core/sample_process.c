/* SPDX-License-Identifier: GPL-3.0-only */
#include "sample_process.h"
#include <string.h>
static uint32_t smaller(uint32_t a,uint32_t b){return a<b?a:b;}
static int32_t sample(const uint8_t *p){uint32_t n=p[0]|(uint32_t)p[1]<<8;return n>=32768u?(int32_t)n-65536:(int32_t)n;}
static void put16(uint8_t *p,uint32_t n){p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8);}
static void put32(uint8_t *p,uint32_t n){put16(p,n);put16(p+2,n>>16);}
#define SE_WAV_HEADER 44u
#define SE_LOOP_HEADER 132u
static void header(uint8_t *p,uint32_t rate,uint32_t bytes,const mw_loop *loop,unsigned h){
    memset(p,0,h);
    memcpy(p,"RIFF",4);put32(p+4,bytes+h-8u);memcpy(p+8,"WAVEfmt ",8);put32(p+16,16);
    put16(p+20,1);put16(p+22,1);put32(p+24,rate);put32(p+28,2u*rate);put16(p+32,2);put16(p+34,16);
    if(h==SE_LOOP_HEADER){
        memcpy(p+36,"smpl",4);put32(p+40,60);
        put32(p+44+8,1000000000u/rate);put32(p+44+12,60);put32(p+44+28,1);
        put32(p+44+44,loop->start);put32(p+44+48,loop->end-1u);
        memcpy(p+104,"msxf",4);put32(p+108,12);put32(p+112,2);put32(p+116,loop->fade);put32(p+120,loop->tail);
    }
    memcpy(p+h-8u,"data",4);put32(p+h-4u,bytes);
}
void se_defaults(se_process *p){*p=(se_process){.gain_step=20};}
static void notify(se_work *w,unsigned phase,uint32_t done,uint32_t total){
    /* Round the divisor up: no multiplication overflow for FAT32-sized files. */
    uint32_t unit=total/100u+!!(total%100u),percent=done>=total?100u:done/unit;
    if(w->phase!=phase||w->percent!=percent){
        w->phase=phase;w->percent=percent;if(w->progress)w->progress(w->progress_ctx,phase,percent);
    }
}
static int scan_peak(se_work *w){
    w->peak=0;notify(w,SE_ANALYZE,0,w->frames);
    for(uint32_t at=0;at<w->frames;){
        uint32_t n=smaller(w->frames-at,SE_WORK_BYTES/2);
        if(mf_read_at(&w->source,w->data_offset+2u*(w->first+at),w->buffer,2u*n))return -1;
        for(uint32_t i=0;i<n;i++){
            int32_t s=sample(w->buffer+2u*i);uint32_t a=s<0?(uint32_t)-s:(uint32_t)s;if(a>w->peak)w->peak=a;
        }
        at+=n;notify(w,SE_ANALYZE,at,w->frames);
    }
    return 0;
}
static int32_t faded(int32_t x,uint32_t pos,uint32_t len){
    if(!len||pos>=len)return x;
    /* len <= 88200 frames, so pos * 32768 fits uint32_t. */
    unsigned q=len>1?pos*32768u/(len-1u):0;
    return x*(int32_t)q/32768;
}
static int load_window(se_work *w,uint32_t out){
    uint32_t n=smaller(w->frames-out,SE_WORK_BYTES/2);
    uint32_t src=w->params.reverse?w->frames-out-n:out;
    if(mf_read_at(&w->source,w->data_offset+2u*(w->first+src),w->buffer,2u*n))return -1;
    if(w->params.reverse)for(uint32_t i=0;i<n/2;i++){
        uint8_t *a=w->buffer+2*i,*b=w->buffer+2*(n-1u-i);
        uint8_t l=a[0],h=a[1];a[0]=b[0];a[1]=b[1];b[0]=l;b[1]=h;
    }
    for(uint32_t i=0;i<n;i++){
        uint8_t *p=w->buffer+2*i;int32_t x=sample(p);
        if(w->params.gain_step==SE_GAIN_NORMALIZE){if(w->peak)x=x*32767/(int32_t)w->peak;}
        else x=x*(int32_t)(5u*w->params.gain_step)/100;
        x=faded(x,out+i,w->fade_in);x=faded(x,w->frames-1u-out-i,w->fade_out);
        if(x>32767)x=32767;
        if(x< -32768)x=-32768;
        put16(p,(uint16_t)x);
    }
    w->window=out;w->window_frames=n;return 0;
}
/* mf_put requests the known-size WAV in increasing byte offsets, writing
   and verifying sectors independently. The cache also amortizes reverse seeks. */
static int output_read(void *ctx,uint32_t off,uint8_t *dst,uint32_t n){
    se_work *w=ctx;uint32_t total=w->header_bytes+2u*w->frames;
    if(off!=w->next||off>total||n>total-off)return -1;
    w->next+=n;
    if(off<w->header_bytes){
        uint8_t h[SE_LOOP_HEADER];header(h,w->rate,2u*w->frames,&w->loop,w->header_bytes);
        unsigned k=smaller(w->header_bytes-off,n);memcpy(dst,h+off,k);off+=k;dst+=k;n-=k;
    }
    if((off&1u)||(n&1u))return -1;
    while(n){
        uint32_t frame=(off-w->header_bytes)/2u;
        if(frame<w->window||frame-w->window>=w->window_frames)if(load_window(w,frame))return -1;
        uint32_t rel=frame-w->window,k=smaller(n,2u*(w->window_frames-rel));
        memcpy(dst,w->buffer+2u*rel,k);dst+=k;off+=k;n-=k;
    }
    notify(w,SE_WRITE,w->next,total);return 0;
}
static unsigned lower(unsigned c){return c>='A'&&c<='Z'?c+32u:c;}
static unsigned edit_number(const char *s,const char prefix[5]){
    unsigned len=0;while(s[len])len++;
    if(len<11||len>18||lower(s[0])!=(unsigned)prefix[0]||lower(s[1])!=(unsigned)prefix[1]||lower(s[2])!=(unsigned)prefix[2]||lower(s[3])!=(unsigned)prefix[3]||
       s[len-4]!='.'||lower(s[len-3])!='w'||lower(s[len-2])!='a'||lower(s[len-1])!='v')return 0;
    unsigned n=0;
    for(unsigned i=4;i<len-4;i++){if(s[i]<'0'||s[i]>'9')return 0;unsigned digit=(unsigned)(s[i]-'0');if(n>(UINT32_MAX-digit)/10u)return 0;n=10u*n+digit;}
    return n;
}
static int destination(mf_volume *v,uint32_t root,uint32_t *samples,uint32_t *dir,const char *folder,const char prefix[5],unsigned *next){
    mf_entry e;
    if(!v->writing||mf_find_dir(v,v->root,"STREAMER",&e)!=1||e.cluster!=root)return -1;
    if(mf_mkdir(v,root,"SAMPLES",&e))return -1;
    *samples=e.cluster;if(mf_mkdir(v,*samples,folder,&e))return -1;*dir=e.cluster;
    unsigned max=0;
    for(unsigned dirs=0;dirs<2;dirs++){
        mf_dir d;if(mf_open_dir(v,*dir,&d))return -1;
        int rc;while((rc=dirs?mf_next_dir(&d,&e):mf_next_file(&d,&e))==1){
            unsigned n=edit_number(e.name,prefix);if(n>max)max=n;
        }
        if(rc<0)return -1;
    }
    if(max==UINT32_MAX||(max>=9999u&&memcmp(prefix,"chop",4)))return -1;
    *next=max+1u;return 0;
}
static void make_name(char *name,const char prefix[5],unsigned n){
    unsigned digits=3;for(unsigned q=n/1000u;q;q/=10u)digits++;memcpy(name,prefix,4);
    for(unsigned i=digits;i;i--){name[3u+i]=(char)('0'+n%10u);n/=10u;}
    memcpy(name+4u+digits,".wav",5);
}
int se_save_wav(mf_volume *v,uint32_t root,uint32_t *samples,const mf_entry *source,
                const se_edit *edit,const se_process *params,se_work *w,
                mf_sector_fn write,int (*sync)(void *),se_progress progress,void *ctx,mf_entry *out){
    if(!v||!samples||!source||!edit||!params||!w||!out||v->writing||v->write_failed||
       !edit->valid||edit->start>=edit->end||edit->end>edit->samples||
       params->gain_step>SE_GAIN_NORMALIZE||params->reverse>1||
       params->fade_in_ms>SE_FADE_MAX_MS||params->fade_out_ms>SE_FADE_MAX_MS)return -1;
    /* Revalidate the selected WAV and destination before creating anything. */
    mw_wav wav;mf_entry e;
    if(mf_find_dir(v,v->root,"STREAMER",&e)!=1||e.cluster!=root||
       mf_open(v,&w->source,source)||mw_parse(mf_read_at,&w->source,source->size,&wav)||
       wav.data_offset!=edit->data_offset||wav.data_bytes/2u!=edit->samples||wav.sample_rate!=edit->rate)return -1;
    w->frames=edit->end-edit->start;w->loop=(mw_loop){0};w->header_bytes=SE_WAV_HEADER;
    if(edit->loop_enabled){
        if(!mw_loop_valid(&edit->loop,edit->samples)||edit->loop.start<edit->start||edit->loop.end>edit->end||
           edit->loop.fade>edit->rate*MW_FADE_MAX_MS/1000u)return -1;
        w->loop=(mw_loop){edit->loop.start-edit->start,edit->loop.end-edit->start,edit->loop.fade,edit->loop.tail};
        if(params->reverse)w->loop=(mw_loop){w->frames-w->loop.end,w->frames-w->loop.start,w->loop.fade,w->loop.tail};
        w->header_bytes=SE_LOOP_HEADER;
    }
    if(w->frames>(UINT32_MAX-w->header_bytes)/2u)return -1;
    w->rate=wav.sample_rate;w->first=edit->start;w->data_offset=wav.data_offset;w->params=*params;
    w->fade_in=smaller(w->frames,w->rate*params->fade_in_ms/1000u);
    w->fade_out=smaller(w->frames,w->rate*params->fade_out_ms/1000u);
    w->window=w->window_frames=w->next=w->peak=0;w->phase=w->percent=UINT32_MAX;
    w->progress=progress;w->progress_ctx=ctx;
    w->fat.lba=UINT32_MAX;w->source.cache=&w->fat;
    if(params->gain_step==SE_GAIN_NORMALIZE&&scan_peak(w))return -1;
    /* No output directory/file is created until normalization analysis succeeds. */
    if(mf_write_begin(v,write,sync))return -1;
    char name[13];uint32_t dir;unsigned next;
    notify(w,SE_WRITE,0,w->frames);
    int rc=destination(v,root,samples,&dir,"EDITED","edit",&next);
    if(!rc){make_name(name,"edit",next);rc=mf_put(v,dir,name,w->header_bytes+2u*w->frames,output_read,w,0,&e);}
    if(!rc)notify(w,SE_FINALIZE,100,100);
    if(mf_write_end(v))rc=-1;
    if(rc)return -1;
    *out=e;notify(w,SE_COMPLETE,100,100);return 0;
}

typedef struct {se_progress progress;void *ctx;unsigned index,count;} slice_progress;
static void slice_notify(void *ctx,unsigned phase,unsigned percent){
    slice_progress *p=ctx;
    if(p->progress&&phase==SE_WRITE)p->progress(p->ctx,SE_WRITE,(p->index*100u+percent)/p->count);
}
static int save_slices(mf_volume *v,uint32_t root,uint32_t *samples,const mf_entry *source,
                   const se_edit *edit,const sc_chop *chop,se_work *w,
                   mf_sector_fn write,int (*sync)(void *),se_progress progress,void *ctx,
                   uint32_t *folder,mf_entry *out,unsigned *completed,unsigned multi,unsigned base,unsigned threshold){
    if(!completed)return -1;
    *completed=0;
    if(multi&&(base>=128||!chop||chop->count>128-base||!threshold||threshold>32768))return -1;
    if(!v||!samples||!source||!edit||!w||!folder||v->writing||v->write_failed||
       !edit->valid||!sc_valid(chop,edit->start,edit->end))return -1;
    if(out&&chop->count>SC_MIDI_NOTES)return -1;
    for(unsigned i=0;i<chop->count;i++)if(chop->edge[i+1]-chop->edge[i]>(UINT32_MAX-44u)/2u)return -1;
    mw_wav wav;mf_entry e;
    if(mf_find_dir(v,v->root,"STREAMER",&e)!=1||e.cluster!=root||
       mf_open(v,&w->source,source)||mw_parse(mf_read_at,&w->source,source->size,&wav)||
       wav.data_offset!=edit->data_offset||wav.data_bytes/2u!=edit->samples||wav.sample_rate!=edit->rate)return -1;
    w->rate=wav.sample_rate;w->data_offset=wav.data_offset;se_defaults(&w->params);w->loop=(mw_loop){0};w->header_bytes=SE_WAV_HEADER;
    w->fade_in=w->fade_out=0;w->fat.lba=UINT32_MAX;w->source.cache=&w->fat;
    slice_progress sp={progress,ctx,0,chop->count};
    if(mf_write_begin(v,write,sync))return -1;
    w->progress=slice_notify;w->progress_ctx=&sp;
    unsigned next=0;int rc=0;
    if(multi){
        /* One new instrument per export, never append into an existing kit. */
        mf_entry d;
        if(mf_mkdir(v,root,"INSTRUMENTS",&d))rc=-1;
        else{
            *samples=d.cluster; /* category output for caller */
            for(next=1;next<=9999u;next++){
                char name[13];make_name(name,"take",next);name[next>=1000u?8:7]=0;
                int a=mf_find_dir(v,*samples,name,&d),b=mf_find_file(v,*samples,name,&d);
                if(a<0||b<0){rc=-1;break;}
                if(!a&&!b){if(mf_mkdir(v,*samples,name,&d))rc=-1;else *folder=d.cluster;break;}
            }
            if(next>9999u)rc=-1;
        }
    }else{
        rc=destination(v,root,samples,folder,"CHOPS","chop",&next);
        if(!rc&&chop->count-1u>UINT32_MAX-next)rc=-1;
    }
    if(progress)progress(ctx,SE_WRITE,0);
    for(unsigned i=0;!rc&&i<chop->count;i++){
        sp.index=i;w->first=chop->edge[i];w->frames=chop->edge[i+1]-w->first;
        w->window=w->window_frames=w->next=w->peak=0;w->phase=w->percent=UINT32_MAX;
        char name[23];
        if(multi){
            /* Scan each slice for first/last above-threshold PCM sample.
               Keep 5 ms of attack/tail padding, never cross its boundaries. */
            uint32_t first=w->frames,last=0;
            for(uint32_t at=0;at<w->frames;){
                uint32_t n=smaller(w->frames-at,SE_WORK_BYTES/2);
                if(mf_read_at(&w->source,w->data_offset+2u*(w->first+at),w->buffer,2u*n)){rc=-1;break;}
                for(uint32_t j=0;j<n;j++){
                    int32_t x=sample(w->buffer+2*j);
                    if((unsigned)(x<0?-x:x)>=threshold){if(first==w->frames)first=at+j;last=at+j+1u;}
                }
                at+=n;
            }
            if(rc||!last){rc=-1;break;}
            uint32_t pad=w->rate/200u;
            first=first>pad?first-pad:0;last+=smaller(pad,w->frames-last);
            w->first+=first;w->frames=last-first;
            make_name(name,"note",base+i);
        }else make_name(name,"chop",next+i);
        rc=mf_put(v,*folder,name,44u+2u*w->frames,output_read,w,0,out?&out[i]:&e);
        if(!rc){*completed=i+1; if(progress)progress(ctx,SE_WRITE,*completed*100u/chop->count);}
    }
    w->progress=0;w->progress_ctx=0;
    if(!rc&&progress)progress(ctx,SE_FINALIZE,100);
    if(mf_write_end(v))rc=-1;
    if(!rc&&progress)progress(ctx,SE_COMPLETE,100);
    return rc;
}

int se_save_slices(mf_volume *v,uint32_t root,uint32_t *samples,const mf_entry *source,
                   const se_edit *edit,const sc_chop *chop,se_work *w,
                   mf_sector_fn write,int (*sync)(void *),se_progress progress,void *ctx,
                   uint32_t *folder,mf_entry *out,unsigned *completed){
    return save_slices(v,root,samples,source,edit,chop,w,write,sync,progress,ctx,folder,out,completed,0,0,0);
}
int se_save_multisamples(mf_volume *v,uint32_t root,uint32_t *inst,const mf_entry *source,
                   const se_edit *edit,const sc_chop *chop,se_work *w,
                   mf_sector_fn write,int (*sync)(void *),se_progress progress,void *ctx,
                   uint32_t *folder,mf_entry *out,unsigned *completed,unsigned base,unsigned threshold){
    return save_slices(v,root,inst,source,edit,chop,w,write,sync,progress,ctx,folder,out,completed,1,base,threshold);
}
