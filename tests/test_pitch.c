/* SPDX-License-Identifier: GPL-3.0-only */
#include "pitch.h"
#include "midi.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
enum {BLOCKS=70000,FAT=1,DATA=601,OUT_RATE=44100};
typedef struct {
    pv_player *p;
    uint32_t rate[PV_TRACKS],samples[PV_TRACKS],bytes[PV_TRACKS],clusters[PV_TRACKS];
    uint32_t reads,ticks,frames,fail_after,fat_reads,data_reads;
    unsigned active,stalls,inject,check;
    uint64_t frac,position;
    uint32_t step,steps[PV_TRACKS];
    unsigned expected_count,loop_check;
    mw_loop loop;
    uint32_t tail_at,tail_src,tail_limit;
    unsigned tail_check;
} disk;
static void le(uint8_t *p,uint32_t v,unsigned n){while(n--){*p++=(uint8_t)v;v>>=8;}}
static int16_t sample(unsigned lane,uint32_t i){return (int16_t)(7000+lane*1900+i%4093u);}
static int32_t loop_expected(disk *d,unsigned lane,uint32_t at){
    mw_loop l=d->loop;
    if(d->tail_check&&at>=d->tail_at){
        uint32_t source=d->tail_src+at-d->tail_at;
        return source<d->tail_limit?sample(lane,source):0;
    }
    if(at>=l.end)at=l.start+l.fade+(at-l.end)%(l.end-l.start-l.fade);
    int32_t x=sample(lane,at);
    if(l.fade&&at>=l.end-l.fade){
        unsigned k=at-(l.end-l.fade);
        /* Independent linear reference. */
        unsigned q=l.fade==1?32768u:k*32768u/(l.fade-1u);
        int32_t y=sample(lane,l.start+k);
        x=(x*(int32_t)(32768u-q)+y*(int32_t)q)/32768;
    }
    return x;
}
static int16_t expected(disk *d,unsigned lane,uint64_t pos){
    uint32_t at=(uint32_t)(pos>>16),frac=(uint32_t)pos&65535u;
    if(d->loop_check){
        int32_t x=loop_expected(d,lane,at);
        if(frac&&(!d->tail_check||at+1u<d->tail_at+d->tail_limit-d->tail_src))x+=(loop_expected(d,lane,at+1u)-x)*(int32_t)(frac>>1)/32768;
        return (int16_t)x;
    }
    if(at>=d->samples[lane])return 0;
    int32_t x=sample(lane,at);
    if(frac&&at+1u<d->samples[lane])x+=(sample(lane,at+1u)-x)*(int32_t)(frac>>1)/32768;
    return (int16_t)x;
}
static void advance(disk *d,uint32_t us){
    if(!d->active)return;
    d->frac+=(uint64_t)us*OUT_RATE;
    uint32_t frames=(uint32_t)(d->frac/1000000u);d->frac%=1000000u;
    while(frames){
        int16_t out[256];int32_t mix[128];
        uint32_t n=frames>128?128:frames,reads=d->reads;
        unsigned count=pv_active(d->p);
        pv_render(d->p,out,mix,n);assert(d->reads==reads);
        for(uint32_t i=0;i<n;i++){
            assert(out[i*2]==out[i*2+1]);
            if(d->check){
                int32_t sum=0;
                for(unsigned j=0;j<d->expected_count;j++)sum+=expected(d,j,d->steps[j]?(uint64_t)(d->frames+i)*d->steps[j]:d->position);
                if(out[i*2]!=sum/(int32_t)(count?count:1)){fprintf(stderr,"rate=%u step=%u frame=%u position=%llu got=%d expected=%d count=%u U=%u\n",d->rate[0],d->step,d->frames+i,(unsigned long long)d->position,out[i*2],sum/(int32_t)(count?count:1),count,d->p->track[0].underruns);assert(0);}
                d->position+=d->step;
            }
        }
        d->frames+=n;frames-=n;
    }
}
static void wav_header(disk *d,unsigned lane,uint8_t *h){
    memset(h,0,44);memcpy(h,"RIFF",4);le(h+4,d->bytes[lane]-8,4);
    memcpy(h+8,"WAVEfmt ",8);le(h+16,16,4);le(h+20,1,2);le(h+22,1,2);
    le(h+24,d->rate[lane],4);le(h+28,d->rate[lane]*2,4);le(h+32,2,2);le(h+34,16,2);
    memcpy(h+36,"data",4);le(h+40,d->samples[lane]*2,4);
}
static int read_sector(void *ctx,uint32_t lba,uint8_t *out){
    disk *d=ctx;
    uint32_t us=(++d->reads%173==0&&d->stalls)?18000:920;
    if(d->active&&d->fail_after&&d->reads>=d->fail_after)return -1;
    if(d->active&&d->inject&&lba>DATA){
        unsigned inject=d->inject;d->inject=0;
        pv_event(d->p,PV_EVENT(inject==2?PV_OFF:PV_ON,0,60),0);
    }
    d->ticks+=us;advance(d,us); /* ISR may consume all rings mid-refill */
    memset(out,0,512);
    if(lba==0){
        le(out+11,512,2);out[13]=1;le(out+14,1,2);out[16]=1;
        le(out+32,BLOCKS,4);le(out+36,600,4);le(out+44,2,4);
        out[510]=0x55;out[511]=0xaa;return 0;
    }
    if(lba>=FAT&&lba<DATA){
        d->fat_reads++;
        uint32_t first=(lba-FAT)*128;
        for(unsigned j=0;j<128;j++){
            uint32_t c=first+j,n=0;
            if(c==2)n=0x0fffffff;
            if(c>=3){
                unsigned lane=(c-3)%PV_TRACKS;
                uint32_t i=(c-3)/PV_TRACKS;
                if(i<d->clusters[lane])n=i+1==d->clusters[lane]?0x0fffffff:c+PV_TRACKS;
            }
            le(out+4*j,n,4);
        }
        return 0;
    }
    if(lba==DATA){
        for(unsigned i=0;i<PV_TRACKS;i++){
            uint8_t *e=out+32*i;
            memcpy(e,"TRACKA  WAV",11);e[5]=(uint8_t)('A'+i);e[11]=32;
            le(e+26,3+i,2);le(e+28,d->bytes[i],4);
        }
        return 0;
    }
    if(lba>DATA){
        d->data_reads++;
        uint32_t c=lba-DATA+2;
        unsigned lane=(c-3)%PV_TRACKS;
        uint32_t i=(c-3)/PV_TRACKS;
        if(i>=d->clusters[lane])return -1;
        uint8_t h[44];wav_header(d,lane,h);
        for(unsigned j=0;j<512;j++){
            uint32_t off=i*512u+j;
            if(off<44)out[j]=h[off];
            else if(off<d->bytes[lane]){
                uint32_t p=off-44;
                uint16_t v=(uint16_t)sample(lane,p/2);
                out[j]=(uint8_t)(v>>(8*(p&1u)));
            }
        }
        return 0;
    }
    return -1;
}


static uint32_t ticks(void *ctx){return ((disk *)ctx)->ticks;}
static pv_memory memory;
static void setup(disk *d,pv_player *p,mf_volume v[PV_TRACKS],mf_entry e[PV_TRACKS],unsigned rate){
    memset(d,0,sizeof *d);memset(p,0,sizeof *p);d->p=p;
    for(unsigned i=0;i<PV_TRACKS;i++){
        d->rate[i]=rate;d->samples[i]=rate*2u;d->bytes[i]=44+2*d->samples[i];
        d->clusters[i]=(d->bytes[i]+511)/512;
    }
    assert(!mf_mount(&v[0],read_sector,ticks,d,BLOCKS));
    mf_dir dir;mf_root(&v[0],&dir);
    for(unsigned i=0;i<PV_TRACKS;i++){assert(mf_next_wav(&dir,&e[i])==1);if(i)v[i]=v[0];}
}
static void until(disk *d,uint32_t end){
    while(d->frames<end){int n=pv_service(d->p);assert(n>=0);if(!n)advance(d,500);}
}
static void exact(unsigned rate,unsigned tracks,unsigned note,uint32_t step){
    disk d;pv_player p;mf_volume v[PV_TRACKS];mf_entry e[PV_TRACKS];
    setup(&d,&p,v,e,rate);
    for(unsigned i=0;i<tracks;i++)assert(!pv_prepare(&p,i,&v[0],&e[i],&memory,60,0));
    pv_arm(&p,&memory);assert(p.capacity==PV_MAX_VOICES);
    uint32_t reads=d.reads;pv_event(&p,PV_EVENT(PV_ON,0,note),0);
    assert(d.reads==reads&&pv_active(&p)==tracks);
    d.active=d.check=1;d.expected_count=tracks;d.step=step;
    advance(&d,5000);until(&d,rate==11025&&note==84?OUT_RATE/4u:OUT_RATE/2u);
    for(unsigned i=0;i<tracks;i++)assert(p.track[i].underruns==0);
    pv_event(&p,PV_EVENT(PV_OFF,0,note),0);assert(pv_active(&p)==tracks);
    pv_event(&p,PV_EVENT(PV_OFF,0,note),1);assert(!pv_active(&p));
}
static void mixed_rates(void){
    disk d;pv_player p;mf_volume v[PV_TRACKS];mf_entry e[PV_TRACKS];
    setup(&d,&p,v,e,44100);
    assert(!pv_track_rate(&p,0)&&!pv_track_rate(&p,PV_TRACKS));
    /* Three source rates coexist, with independent root notes and phase steps. */
    const uint32_t rates[PV_TRACKS]={11025,22050,44100,11025,22050,44100};
    const unsigned roots[PV_TRACKS]={60,60,60,48,67,72};
    const uint32_t steps[PV_TRACKS]={16384,32768,65536,32768,21870,32768};
    for(unsigned i=0;i<PV_TRACKS;i++){
        /* Retain the directory entry sizes and cluster chains from setup,
           so the files are equally long in bytes but have different durations. */
        d.rate[i]=rates[i];
        assert(!pv_prepare(&p,i,&v[0],&e[i],&memory,roots[i],0));
        assert(pv_track_rate(&p,i)==rates[i]);
    }
    pv_arm(&p,&memory);
    uint32_t reads=d.reads;
    pv_event(&p,PV_EVENT(PV_ON,0,60),1);
    assert(d.reads==reads&&pv_active(&p)==PV_TRACKS);
    memcpy(d.steps,steps,sizeof steps);
    d.active=d.check=1;d.expected_count=PV_TRACKS;
    until(&d,OUT_RATE);
    for(unsigned i=0;i<PV_TRACKS;i++)assert(!p.track[i].underruns);
    pv_event(&p,PV_EVENT(PV_OFF,0,60),1);assert(!pv_active(&p));
    assert(!pv_service(&p)&&p.free_count==p.sector_count);
}
static void low_rate_polyphony(void){
    disk d;pv_player p;mf_volume v[PV_TRACKS];mf_entry e[PV_TRACKS];
    setup(&d,&p,v,e,11025);
    assert(!pv_prepare(&p,0,&v[0],&e[0],&memory,60,0));
    pv_arm(&p,&memory);
    uint32_t reads=d.reads;
    for(unsigned n=52;n<=68;n++)pv_event(&p,PV_EVENT(PV_ON,0,n),1);
    assert(pv_active(&p)==17&&d.reads==reads&&!p.steals);
    d.active=1;until(&d,OUT_RATE);
    assert(pv_active(&p)==17&&!p.track[0].underruns&&!p.steals);
    printf("11.025 kHz seventeen voices (notes 52-68): FAT reads=%u, data reads=%u, underruns=%u\n",d.fat_reads,d.data_reads,p.track[0].underruns);
    pv_event(&p,PV_EVENT(PV_PANIC,0,0),1);assert(!pv_active(&p));
    assert(!pv_service(&p)&&p.free_count==p.sector_count);
}
static void poly(void){
    disk d;pv_player p;mf_volume v[PV_TRACKS];mf_entry e[PV_TRACKS];setup(&d,&p,v,e,11025);
    /* Two tracks share one attack, another channel is isolated. */
    assert(!pv_prepare(&p,0,&v[0],&e[0],&memory,60,0));
    assert(!pv_prepare(&p,1,&v[0],&e[0],&memory,60,1));
    pv_arm(&p,&memory);assert(p.samples==1&&p.capacity==17);
    for(unsigned i=48;i<58;i++)pv_event(&p,PV_EVENT(PV_ON,0,i),0);
    assert(pv_active(&p)==10&&pv_track_active(&p,0)==10&&!pv_track_active(&p,1));
    d.active=1;until(&d,OUT_RATE/2);assert(p.track[0].underruns==0&&pv_active(&p)==10);
    pv_event(&p,PV_EVENT(PV_ON,1,60),0);
    assert(pv_active(&p)==11);
    pv_event(&p,PV_EVENT(PV_OFF,0,48),1);assert(pv_active(&p)==10);
    pv_event(&p,PV_EVENT(PV_ON,0,49),0);assert(pv_active(&p)==10);
    for(unsigned i=60;i<72;i++)pv_event(&p,PV_EVENT(PV_ON,0,i),0);
    assert(pv_active(&p)==17&&p.steals>0);
    pv_event(&p,PV_EVENT(PV_PANIC,0,0),0);assert(pv_active(&p)<=1);
    pv_stop(&p);assert(!pv_active(&p));
    pv_event(&p,PV_EVENT(PV_ON,0,100),0);assert(p.rejected==1);
    pv_event(&p,PV_EVENT(PV_ON,0,60),0);
    d.active=1;until(&d,d.frames+OUT_RATE/4);
    d.inject=1;until(&d,d.frames+OUT_RATE/2);assert(!d.inject&&p.track[0].underruns==0);
    pv_event(&p,PV_EVENT(PV_ON,0,60),0);
    d.fail_after=d.reads+1;
    int rc=0;for(unsigned i=0;i<20&&rc>=0;i++)rc=pv_service(&p);assert(rc<0);
}
static void pool_check(const pv_player *p){
    unsigned used=0;uint8_t seen[PV_MAX_SECTORS]={0};
    for(unsigned i=0;i<p->free_count;i++){unsigned id=p->free_ids[i];assert(id<p->sector_count&&!seen[id]);seen[id]=1;}
    for(unsigned i=0;i<p->capacity;i++)for(unsigned j=0;j<PV_BLOCKS;j++){
        unsigned id=p->voice[i].blocks[j];
        if(id!=PV_NO_BLOCK){assert(id<p->sector_count&&!seen[id]);seen[id]=1;used++;}
    }
    assert(used+p->free_count==p->sector_count);
}
static void adaptive(void){
    disk d;pv_player p;mf_volume v[PV_TRACKS];mf_entry e[PV_TRACKS];setup(&d,&p,v,e,44100);
    assert(!pv_prepare(&p,0,&v[0],&e[0],&memory,60,0));
    assert(!((p.sample[0].data_offset+2u*p.sample[0].cached)&511u));
    pv_arm(&p,&memory);pool_check(&p);
    pv_event(&p,PV_EVENT(PV_ON,0,54),0);
    for(unsigned i=0;i<PV_BLOCKS;i++)assert(pv_service(&p)>0);
    assert(p.voice[0].produced==PV_BLOCKS*PV_SECTOR);
    assert(p.sector_count>255&&p.voice[0].blocks[0]>255);pool_check(&p);
    d.active=1;
    for(unsigned n=55;n<60;n++)pv_event(&p,PV_EVENT(PV_ON,0,n),0);
    until(&d,OUT_RATE);assert(pv_active(&p)==6);
    assert(p.track[0].underruns==0);pool_check(&p);
    /* Every stream has a private FAT sector even with shared sample.
       Compare physical cache traffic to PCM reads. */
    assert(d.fat_reads*5u<d.data_reads);
    printf("same-WAV six voices: FAT reads=%u, data reads=%u, underruns=%u\n",d.fat_reads,d.data_reads,p.track[0].underruns);
    pv_stop(&p);assert(!pv_service(&p));assert(p.free_count==p.sector_count);pool_check(&p);
    /* Fill beyond six voices, force shrinking quotas, then reclaim all. */
    for(unsigned n=48;n<58;n++)pv_event(&p,PV_EVENT(PV_ON,0,n),0);
    d.active=0;while(pv_service(&p)>0){}pool_check(&p);
    assert(pv_active(&p)==10);
    for(unsigned i=0;i<10;i++)assert(p.voice[i].produced<=p.sector_count/10u*PV_SECTOR);
    pv_stop(&p);assert(!pv_service(&p));pool_check(&p);
}
static void parser(void){
    stream_midi m={0};
    assert(!midi_pitched_byte(&m,0x92)&&!midi_pitched_byte(&m,60)&&!midi_pitched_byte(&m,0xf8));
    assert(midi_pitched_byte(&m,127)==PV_EVENT(PV_ON,2,60));
    assert(!midi_pitched_byte(&m,64)&&midi_pitched_byte(&m,0)==PV_EVENT(PV_OFF,2,64));
    assert(!midi_pitched_byte(&m,0xb5)&&!midi_pitched_byte(&m,123)&&midi_pitched_byte(&m,0)==PV_EVENT(PV_PANIC,5,0));
}
static void mix_levels(void){
    pv_player p={0};p.memory=&memory;p.samples=1;p.arena_used=PV_PAGE;
    p.sample[0]=(pv_sample){.cached=4,.samples=4,.rate=44100};
    const int16_t wave[4]={10000,-10000,32767,-32768};
    for(unsigned i=0;i<4;i++)le(memory.pages[0]+2u*i,(uint16_t)wave[i],2);
    for(unsigned t=0;t<PV_TRACKS;t++)p.track[t]=(pv_track){.root=60,.min_buffered=UINT32_MAX,.rate=44100};
    pv_arm(&p,&memory);
    int32_t out[8],mix[4];
    p.mask=1;pv_event(&p,PV_EVENT(PV_ON,0,60),0);
    assert(!pv_render_bus(&p,out,mix,4,PV_MIX_SUM,128));
    for(unsigned i=0;i<4;i++)assert(out[2*i]==wave[i]*128&&out[2*i+1]==out[2*i]);
    p.mask=3;pv_event(&p,PV_EVENT(PV_ON,0,60),0);
    assert(!pv_render_bus(&p,out,mix,4,PV_MIX_SUM,128));
    for(unsigned i=0;i<4;i++)assert(out[2*i]==wave[i]*256&&out[2*i+1]==out[2*i]);
    p.mask=63;pv_event(&p,PV_EVENT(PV_ON,0,60),0);
    assert(pv_render_bus(&p,out,mix,4,PV_MIX_SUM,128)==2);
    assert(out[0]==7680000&&out[2]==-7680000&&out[4]==8388607&&out[6]==-8388608);
    for(unsigned i=0;i<4;i++)assert(out[2*i]==out[2*i+1]);
    pv_event(&p,PV_EVENT(PV_ON,0,60),0);
    assert(!pv_render_bus(&p,out,mix,4,PV_MIX_SUM,32));
    for(unsigned i=0;i<4;i++)assert(out[2*i]==wave[i]*6*32);
    pv_event(&p,PV_EVENT(PV_ON,0,60),0);
    assert(!pv_render_bus(&p,out,mix,4,PV_MIX_AVG,128));
    for(unsigned i=0;i<4;i++)assert(out[2*i]==wave[i]*128);
    pv_event(&p,PV_EVENT(PV_ON,0,60),0);
    assert(!pv_render_bus(&p,out,mix,4,PV_MIX_SUM,0));
    for(unsigned i=0;i<8;i++)assert(!out[i]);
    assert(!pv_render_bus(0,out,mix,4,PV_MIX_SUM,128));
    for(unsigned i=0;i<8;i++)assert(!out[i]);
    puts("STREAM SUM fixed voice levels, AVG compatibility, gain-before-clip PASS");
}
static void stereo_controls(void){
    pv_player p={0};pv_output state={0};p.memory=&memory;p.samples=1;p.arena_used=PV_PAGE;
    p.sample[0]=(pv_sample){.cached=128,.samples=128,.rate=44100};
    for(unsigned i=0;i<128;i++)le(memory.pages[0]+2*i,20000,2);
    for(unsigned t=0;t<PV_TRACKS;t++)p.track[t]=(pv_track){.root=60,.min_buffered=UINT32_MAX,.rate=44100};
    pv_arm(&p,&memory);int32_t out[256];
    p.mask=1;p.track[0].pan=-100;p.track[0].attenuation=50;
    pv_event(&p,PV_EVENT(PV_ON,0,60),1);
    assert(!pv_render_stereo(&p,out,4,&state,PV_LIMIT_OFF,0,0,128));
    assert(out[0]==1280000&&out[1]==0);
    pv_event(&p,PV_EVENT(PV_ON,0,60),1);
    assert(!pv_render_stereo(&p,out,4,&state,PV_LIMIT_OFF,1,0,128));
    assert(out[0]==640000&&out[1]==out[0]);
    p.track[0].attenuation=0;p.track[0].pan=100;p.track[0].transpose=12;p.track[0].delay_ms=1;
    pv_event(&p,PV_EVENT(PV_ON,0,60),1);
    assert(p.voice[0].step==131072&&p.voice[0].delay==44);
    assert(!pv_render_stereo(&p,out,48,&state,PV_LIMIT_OFF,0,0,128));
    for(unsigned i=0;i<88;i++)assert(!out[i]);
    assert(out[88]==0&&out[89]==2560000&&p.voice[0].pos==8);
    pv_event(&p,PV_EVENT(PV_OFF,0,60),1);assert(!pv_active(&p));
    pv_event(&p,PV_EVENT(PV_ON,0,60),1);pv_event(&p,PV_EVENT(PV_OFF,0,60),1);
    assert(!pv_active(&p));
    p.track[0].pan=0;p.track[0].transpose=0;p.track[0].delay_ms=0;p.mask=63;
    pv_event(&p,PV_EVENT(PV_ON,0,60),0);
    assert(pv_render_stereo(&p,out,4,&state,PV_LIMIT_OFF,0,0,128)==4&&out[0]==8388607);
    pv_event(&p,PV_EVENT(PV_ON,0,60),0);state=(pv_output){0};
    assert(!pv_render_stereo(&p,out,4,&state,PV_LIMIT_LITE,0,0,128));
    int32_t lite=out[0];assert(lite>6000000&&lite<8388607&&out[1]==lite);
    pv_event(&p,PV_EVENT(PV_ON,0,60),0);state=(pv_output){0};
    assert(!pv_render_stereo(&p,out,4,&state,PV_LIMIT_FULL,0,0,128));
    assert(out[0]>2000000&&out[0]<lite&&out[0]==out[1]);
    pv_event(&p,PV_EVENT(PV_ON,0,60),0);
    assert(!pv_render_stereo(&p,out,4,&state,PV_LIMIT_FULL,0,0,0)&&!out[0]&&!out[1]);
    pv_stop(&p);p.mask=1;p.track[0].attenuation=100;pv_event(&p,PV_EVENT(PV_ON,0,60),0);
    assert(!pv_render_stereo(&p,out,4,&state,PV_LIMIT_OFF,0,0,128)&&!out[0]&&!out[1]);
    static fx_state fx;fx_eq eq={0};
    pv_stop(&p);p.track[0].attenuation=0;p.track[0].pan=-100;
    pv_event(&p,PV_EVENT(PV_ON,0,60),1);state=(pv_output){0};
    assert(!pv_render_fx(&p,out,4,&state,&fx,&eq,0,0,0,128));
    assert(out[0]==2560000&&out[1]==0);
    p.track[0].fx.crush=15;
    pv_event(&p,PV_EVENT(PV_ON,0,60),1);
    assert(!pv_render_fx(&p,out,4,&state,&fx,&eq,0,0,0,128));
    assert(out[0]==16384*128&&out[1]==0&&p.voice[0].pos==4);
    puts("STREAMER stereo, mixer, limiter and integrated per-track FX PASS");
}
static void preview_region(void){
    disk d;pv_player p;mf_volume v[PV_TRACKS];mf_entry e[PV_TRACKS];
    setup(&d,&p,v,e,44100);
    assert(pv_prepare_region(&p,&v[0],&e[0],&memory,20,20)<0);
    assert(pv_prepare_region(&p,&v[0],&e[0],&memory,0,d.samples[0]+1)<0);
    const unsigned start=3907,end=14001;
    assert(!pv_prepare_region(&p,&v[0],&e[0],&memory,start,end));
    assert(p.sample[0].data_offset==44+2u*start&&p.sample[0].samples==end-start);
    pv_arm(&p,&memory);pv_event(&p,PV_EVENT(PV_ON,0,60),0);
    for(unsigned pos=0;pos<end-start+128;pos+=128){
        while(pv_service(&p)>0){}
        int16_t out[256];int32_t mix[128];unsigned before=d.reads;
        pv_render(&p,out,mix,128);assert(d.reads==before);
        for(unsigned i=0;i<128;i++){
            int16_t v=pos+i<end-start?sample(0,start+pos+i):0;
            assert(out[2*i]==v&&out[2*i+1]==v);
        }
    }
    assert(!pv_active(&p)&&!p.track[0].underruns);
    puts("trim preview: exact unaligned start, streamed body, exclusive end PASS");
}
static void loop_case(unsigned rate,unsigned note,uint32_t step,mw_loop l,unsigned cached){
    disk d;pv_player p;mf_volume v[PV_TRACKS];mf_entry e[PV_TRACKS];
    setup(&d,&p,v,e,rate);d.loop=l;
    assert(!pv_prepare_loop_region(&p,&v[0],&e[0],&memory,0,d.samples[0],&l));
    pv_arm(&p,&memory);uint32_t rd=d.reads;
    pv_event(&p,PV_EVENT(PV_ON,0,note),1);
    assert(d.reads==rd&&p.voice[0].loop_mode==(cached?2u:1u));
    d.active=d.check=d.loop_check=1;d.expected_count=1;d.step=step;
    until(&d,OUT_RATE*2u);assert(pv_active(&p)==1&&!p.track[0].underruns);
    if(cached)assert(d.reads==rd);
    else{
        /* Offset the logical ring by a full-ring multiple, crossing uint32
           wrap without needing to render several hours of audio. */
        pv_voice *a=&p.voice[0];assert(a->loop_streaming);
        uint32_t shift=(0u-a->produced)&~(PV_BLOCKS*PV_SECTOR-1u);
        a->produced+=shift;a->consumed+=shift;a->released+=shift;a->loop_read+=shift;
        until(&d,d.frames+OUT_RATE);assert(pv_active(&p)==1&&!p.track[0].underruns);
    }
    pv_event(&p,PV_EVENT(PV_OFF,0,note),1);assert(!pv_active(&p));d.active=0;
    assert(!pv_service(&p)&&p.free_count==p.sector_count);
    /* A one-shot using the same loop-bearing WAV still plays all PCM. */
    pv_event(&p,PV_EVENT(PV_ON,0,note),0);assert(!p.voice[0].loop_mode);
    d.frames=d.position=d.frac=0;d.loop_check=0;d.active=1;
    until(&d,OUT_RATE/2u);assert(!p.track[0].underruns);
    pv_stop(&p);d.active=0;assert(!pv_service(&p)&&p.free_count==p.sector_count);
}
static void tail_case(unsigned rate,unsigned note,uint32_t step,mw_loop l,unsigned cached,unsigned wraps,unsigned release_at){
    disk d;pv_player p;mf_volume v[PV_TRACKS];mf_entry e[PV_TRACKS];
    setup(&d,&p,v,e,rate);d.loop=l;
    uint32_t limit=cached?1800u:d.samples[0];
    assert(!pv_prepare_loop_region(&p,&v[0],&e[0],&memory,0,limit,&l));
    pv_arm(&p,&memory);pv_event(&p,PV_EVENT(PV_ON,0,note),1);
    pv_voice *a=&p.voice[0];assert(a->loop_mode==(cached?2u:1u));
    d.active=d.check=d.loop_check=1;d.expected_count=1;d.step=step;
    uint32_t held_reads=d.reads;
    until(&d,release_at);
    if(l.end<=a->source->cached)assert(d.reads==held_reads);
    if(wraps){
        assert(a->loop_streaming);
        uint32_t shift=(0u-a->produced)&~(PV_BLOCKS*PV_SECTOR-1u);
        a->produced+=shift;a->consumed+=shift;a->released+=shift;a->loop_read+=shift;
        until(&d,d.frames+1000);
    }
    uint32_t absolute=(uint32_t)(d.position>>16),pos=a->pos;
    uint32_t blend=l.end-l.fade,base=l.start+l.fade,period=l.end-base;
    uint32_t distance=pos<=blend?blend-pos:l.end-pos+blend-base;
    if(!cached){
        uint32_t guard=(a->step*265u+65535u)>>16;
        while(distance<guard)distance+=period;
    }
    d.tail_check=1;d.tail_at=absolute+distance;d.tail_src=blend;d.tail_limit=limit;
    uint32_t reads=d.reads;
    pv_event(&p,PV_EVENT(PV_OFF,0,note),0);assert(a->active&&a->loop_release&&d.reads==reads);
    pv_event(&p,PV_EVENT(PV_OFF,0,note),1); /* duplicate release is harmless */
    uint32_t end=d.frames+(uint32_t)(((uint64_t)(distance+limit-blend+2u)<<16)/step)+512u;
    until(&d,end);assert(!pv_active(&p)&&!p.track[0].underruns);
    d.active=0;assert(!pv_service(&p)&&p.free_count==p.sector_count);
    if(cached)assert(d.reads==reads);
}
static void tail_simultaneous(void){
    disk d;pv_player p;mf_volume v[PV_TRACKS];mf_entry e[PV_TRACKS];
    setup(&d,&p,v,e,22050);d.loop=(mw_loop){1234,9001,220,1};
    for(unsigned t=0;t<PV_TRACKS;t++){assert(!pv_prepare(&p,t,&v[0],&e[t],&memory,60,0));p.sample[t].loop=d.loop;}
    pv_arm(&p,&memory);pv_event(&p,PV_EVENT(PV_ON,0,60),1);
    d.active=d.check=d.loop_check=1;d.expected_count=PV_TRACKS;d.step=32768;
    until(&d,44100);
    uint32_t absolute=(uint32_t)(d.position>>16),pos=p.voice[0].pos;
    uint32_t blend=d.loop.end-d.loop.fade,base=d.loop.start+d.loop.fade,period=d.loop.end-base;
    uint32_t distance=pos<=blend?blend-pos:d.loop.end-pos+blend-base;
    while(distance<(32768u*(265u+90u*(PV_TRACKS-1u))+65535u)/65536u)distance+=period;
    d.tail_check=1;d.tail_at=absolute+distance;d.tail_src=blend;d.tail_limit=d.samples[0];
    pv_event(&p,PV_EVENT(PV_OFF,0,60),1);
    until(&d,d.frames+2u*(distance+d.samples[0]-blend)+512u);
    assert(!pv_active(&p));for(unsigned t=0;t<PV_TRACKS;t++)assert(!p.track[t].underruns);
    d.active=0;assert(!pv_service(&p)&&p.free_count==p.sector_count);
    /* A release during a foreground read must not play the old queued seam.
       A second trigger and both track/global panic hard-stop pending tails. */
    setup(&d,&p,v,e,44100);mw_loop l={3000,9000,100,1};
    assert(!pv_prepare_loop_region(&p,&v[0],&e[0],&memory,0,d.samples[0],&l));
    pv_arm(&p,&memory);pv_event(&p,PV_EVENT(PV_ON,0,60),1);
    d.active=1;d.inject=2;assert(pv_service(&p)>=0&&!d.inject&&p.voice[0].loop_release);
    until(&d,OUT_RATE*3u);assert(!pv_active(&p)&&!p.track[0].underruns);
    pv_event(&p,PV_EVENT(PV_ON,0,60),1);pv_event(&p,PV_EVENT(PV_OFF,0,60),1);
    pv_event(&p,PV_EVENT(PV_ON,0,60),1);assert(!p.voice[0].loop_release&&pv_active(&p)==1);
    pv_event(&p,PV_EVENT(PV_OFF,0,60),1);pv_event(&p,PV_EVENT(PV_PANIC,0,0),1);assert(!pv_active(&p));
    pv_event(&p,PV_EVENT(PV_LOCAL_ON,0,60),1);pv_event(&p,PV_EVENT(PV_LOCAL_OFF,0,60),0);
    assert(p.voice[0].loop_release);pv_stop_track(&p,0);assert(!pv_active(&p));
    d.active=0;assert(!pv_service(&p)&&p.free_count==p.sector_count);
}
static void looping(void){
    tail_case(44100,60,65536,(mw_loop){100,800,90,1},1,0,500);
    tail_case(22050,67,49096,(mw_loop){31,600,50,1},1,0,770);
    tail_case(44100,60,65536,(mw_loop){100,800,90,1},0,0,4000);
    tail_case(44100,60,65536,(mw_loop){8001,15991,1600,1},0,0,12000);
    tail_case(22050,67,49096,(mw_loop){511,13003,1000,1},0,1,50000);
    tail_case(11025,72,32768,(mw_loop){2013,4104,0,1},0,0,12000);
    tail_case(44100,60,65536,(mw_loop){3049,3055,2,1},0,0,10000);
    tail_simultaneous();
    puts("optional tail: cached and streamed raw exits, interpolation, short loops and ring wrap PASS");
    loop_case(44100,60,65536,(mw_loop){100,800,90,0},1);
    loop_case(22050,67,49096,(mw_loop){31,600,0,0},1);
    loop_case(44100,60,65536,(mw_loop){8001,15991,1600,0},0);
    loop_case(44100,60,65536,(mw_loop){3049,3055,2,0},0);
    loop_case(22050,67,49096,(mw_loop){511,13003,1000,0},0);
    loop_case(11025,72,32768,(mw_loop){2013,4104,0,0},0);
    /* Six independent loops at 22.05 kHz, simultaneous seams. The simulated
       disk advances the audio ISR during every sector fetch. */
    disk d;pv_player p;mf_volume v[PV_TRACKS];mf_entry e[PV_TRACKS];
    setup(&d,&p,v,e,22050);d.loop=(mw_loop){1234,9001,220,0};
    for(unsigned t=0;t<PV_TRACKS;t++){assert(!pv_prepare(&p,t,&v[0],&e[t],&memory,60,0));p.sample[t].loop=d.loop;}
    pv_arm(&p,&memory);pv_event(&p,PV_EVENT(PV_ON,0,60),1);
    d.active=d.check=d.loop_check=1;d.expected_count=PV_TRACKS;d.step=32768;
    until(&d,OUT_RATE*2u);
    for(unsigned t=0;t<PV_TRACKS;t++)assert(!p.track[t].underruns);
    pv_stop(&p);d.active=0;assert(!pv_service(&p)&&p.free_count==p.sector_count);
    /* A same-note retrigger during USB read replaces the loop generation;
       the late block is inaccessible and the finite trigger starts clean. */
    setup(&d,&p,v,e,44100);
    mw_loop l={3000,9000,100,0};assert(!pv_prepare_loop_region(&p,&v[0],&e[0],&memory,0,d.samples[0],&l));
    pv_arm(&p,&memory);pv_event(&p,PV_EVENT(PV_ON,0,60),1);
    d.active=d.inject=1;assert(pv_service(&p)>=0&&!d.inject&&!p.voice[0].loop_mode);
    until(&d,OUT_RATE/2u);assert(!p.track[0].underruns);
    pv_stop(&p);d.active=0;assert(!pv_service(&p)&&p.free_count==p.sector_count);
    puts("cached and streamed loops: crossfade, fractional seams, wrap-safe counters, note-off, one-shot and six-voice timing PASS");
}
/* Musical clock independent reference: first output sample at/after an
   exact rational grid division, not rounded audio blocks. */
static uint32_t grid_frame(unsigned tick,unsigned bpm){return (uint32_t)(((uint64_t)tick*PV_GRID_DEN+4u*bpm-1u)/(4u*bpm));}
static void render_silent(pv_player *p,uint32_t count){
    while(count){
        unsigned n=count>128u?128u:count;int16_t out[256];int32_t mix[128];
        pv_render(p,out,mix,n);for(unsigned i=0;i<2u*n;i++)assert(!out[i]);count-=n;
    }
}
static void refill(pv_player *p){int rc;while((rc=pv_service(p))>0){}assert(!rc);}
static void quantize(void){
    disk d;pv_player p;mf_volume v[PV_TRACKS];mf_entry e[PV_TRACKS];
    setup(&d,&p,v,e,44100);
    assert(!pv_prepare(&p,0,&v[0],&e[0],&memory,60,0));
    assert(!pv_prepare(&p,1,&v[0],&e[1],&memory,60,0));
    pv_arm(&p,&memory);pv_set_bpm(&p,137);pv_set_timing(&p,0,1,0);pv_set_timing(&p,1,3,0);
    render_silent(&p,100);
    pv_event(&p,PV_EVENT(PV_ON,0,60),0);assert(pv_pending(&p)==2);
    pv_event(&p,PV_EVENT(PV_OFF,0,60),0);assert(pv_pending(&p)==2); /* SHOT survives release */
    uint32_t first=grid_frame(1,137),second=grid_frame(4,137);
    pv_output output={0};fx_state fx={0};fx_eq eq={0};
    for(uint32_t at=100;at<second+500;){
        refill(&p);int32_t out[256];unsigned n=128;
        uint32_t reads=d.reads;pv_render_fx(&p,out,n,&output,&fx,&eq,PV_LIMIT_OFF,0,0,1);assert(d.reads==reads);
        for(unsigned j=0;j<n;j++){
            uint32_t f=at+j;int32_t x=f>=first?sample(0,f-first):0;
            if(f>=second)x+=sample(1,f-second);
            assert(out[2*j]==x&&out[2*j+1]==x);
        }
        at+=n;
    }
    assert(!pv_pending(&p)&&p.track[0].triggers==1&&p.track[1].triggers==1);
    assert(!p.track[0].underruns&&!p.track[1].underruns);
    pv_stop(&p);refill(&p);assert(p.free_count==p.sector_count);
    /* Distinct local/TRS ownership: cancel GATE before its boundary,
       panic external only, then clear all on track disable. */
    assert(pv_reset_grid(&p));render_silent(&p,10);
    pv_event_mask(&p,PV_EVENT(PV_ON,0,60),3);pv_event_mask(&p,PV_EVENT(PV_LOCAL_ON,0,60),3);
    assert(pv_pending(&p)==3);pv_event_mask(&p,PV_EVENT(PV_LOCAL_OFF,0,60),3);assert(pv_pending(&p)==2);
    pv_event_mask(&p,PV_EVENT(PV_PANIC,0,0),3);assert(!pv_pending(&p)&&!pv_active(&p));
    pv_event(&p,PV_EVENT(PV_LOCAL_ON,0,60),1);assert(pv_pending(&p)==1);
    pv_stop_track(&p,0);assert(!pv_pending(&p)&&!pv_active(&p));render_silent(&p,10000);
    /* Same note repeats collapse into the latest pending trigger. Overflow
       is explicit and a panic cannot replay stale pending notes later. */
    pv_set_timing(&p,0,8,0);
    for(unsigned local=0,n=0;n<PV_PENDING_MAX+1u;n++){
        unsigned note=36+n%49;local=n>=49;
        pv_event(&p,PV_EVENT(local?PV_LOCAL_ON:PV_ON,0,note),0);
        if(!local)pv_stop_track(&p,1);
    }
    assert(pv_pending(&p)==PV_PENDING_MAX&&p.quant_drops);
    pv_stop(&p);refill(&p);assert(p.free_count==p.sector_count);
    /* Quantizing a retrigger does not cut its already-sounding voice. */
    assert(pv_reset_grid(&p));pv_set_timing(&p,0,0,0);p.mask=1;
    pv_event(&p,PV_EVENT(PV_ON,0,60),0);refill(&p);
    int16_t pcmout[256];int32_t mix[128];
    pv_render(&p,pcmout,mix,128);
    pv_set_timing(&p,0,1,0);pv_event(&p,PV_EVENT(PV_ON,0,60),0);assert(pv_pending(&p)==1&&pv_active(&p)==2);
    for(uint32_t at=128;at<first+128;at+=128){
        refill(&p);pv_render(&p,pcmout,mix,128);
        for(unsigned j=0;j<128;j++){uint32_t f=at+j;assert(pcmout[2*j]==sample(0,f<first?f:f-first));}
    }
    assert(pv_active(&p)==1&&!pv_pending(&p));
    pv_stop(&p);refill(&p);
    /* Changing tempo while a hit is queued preserves elapsed beat phase. */
    assert(pv_reset_grid(&p));pv_set_bpm(&p,137);pv_set_timing(&p,0,3,0);
    render_silent(&p,1000);pv_event(&p,PV_EVENT(PV_ON,0,60),0);
    assert(!pv_reset_grid(&p));pv_set_bpm(&p,119);
    uint32_t remain=(4u*PV_GRID_DEN-1000u*4u*137u+4u*119u-1u)/(4u*119u);
    refill(&p);render_silent(&p,remain);assert(pv_pending(&p)==1);
    pv_render(&p,pcmout,mix,1);assert(pcmout[0]==sample(0,0)&&!pv_pending(&p));
    pv_stop(&p);refill(&p);
    puts("sample-accurate grid, independent divisions, queued release, panic, overflow and quantized retrigger PASS");
}
static int32_t synced_pcm(mw_loop l,uint64_t phase){
    uint32_t base=l.start+l.fade,period=l.end-base;
    uint32_t at=base+(uint32_t)((phase>>16)%period),next=at+1u==l.end?base:at+1u;
    int32_t x=sample(0,at),y=sample(0,next);
    if(l.fade&&at>=l.end-l.fade)x=mw_loop_mix(x,sample(0,l.start+at-(l.end-l.fade)),at-(l.end-l.fade),l.fade);
    if(l.fade&&next>=l.end-l.fade)y=mw_loop_mix(y,sample(0,l.start+next-(l.end-l.fade)),next-(l.end-l.fade),l.fade);
    return x+(y-x)*(int32_t)((phase&65535u)>>1)/32768;
}
static void sync_case(unsigned rate,mw_loop l,unsigned limit,unsigned setting,unsigned bpm,unsigned quant,unsigned beats,unsigned unit){
    disk d;pv_player p;mf_volume v[PV_TRACKS];mf_entry e[PV_TRACKS];
    setup(&d,&p,v,e,rate);
    assert(!pv_prepare_loop_region(&p,&v[0],&e[0],&memory,0,limit,&l));
    pv_arm(&p,&memory);pv_set_bpm(&p,bpm);assert(pv_set_meter(&p,beats,unit));pv_set_timing(&p,0,quant,setting);
    pv_event(&p,PV_EVENT(PV_ON,0,60),1);
    pv_voice *a=&p.voice[0];assert(a->sync_units==pv_meter_division(&p,setting));
    uint32_t begin=0;
    if(quant){
        /* At downbeat, too-late long/uncached start must wait an entire
           grid division, never emit a late partial kick or loop. */
        render_silent(&p,1);assert(p.quant_waits==1&&pv_pending(&p)==1);
        begin=grid_frame(pv_meter_division(&p,quant),bpm);refill(&p);
        render_silent(&p,begin-1u);assert(pv_pending(&p)==1);
    }else refill(&p);
    uint32_t den=PV_GRID_DEN*pv_meter_division(&p,setting);
    uint64_t numerator=0,period=l.end-l.start-l.fade;
    uint64_t delta=period*65536u*4u*bpm;
    uint32_t total=begin+44100u*3u;
    for(uint32_t at=begin;at<total;){
        if(at>=begin+44100u&&bpm!=113){
            bpm=113;pv_set_bpm(&p,bpm);delta=period*65536u*4u*bpm;
        }
        refill(&p);int16_t out[256];int32_t mix[128];unsigned n=128;
        uint32_t reads=d.reads;pv_render(&p,out,mix,n);assert(d.reads==reads);
        for(unsigned j=0;j<n;j++){
            int32_t x=synced_pcm(l,numerator/den);
            if(out[2*j]!=x){fprintf(stderr,"SYNC frame %u pos %u phase %llu got %d expected %d U %u\n",at+j,a->pos,(unsigned long long)(numerator/den),out[2*j],x,p.track[0].underruns);assert(0);}
            numerator+=delta;
        }
        at+=n;
    }
    assert(!pv_pending(&p)&&pv_active(&p)==1&&!p.track[0].underruns);
    assert(a->pos==l.start+l.fade+((numerator/den)>>16)%period&&a->frac==(numerator/den&65535u));
    pv_event(&p,PV_EVENT(PV_OFF,0,60),1);
    if(l.tail){
        for(unsigned i=0;i<4000&&pv_active(&p);i++){int16_t out[256];int32_t mix[128];refill(&p);pv_render(&p,out,mix,128);}
    }
    assert(!pv_active(&p)&&!p.track[0].underruns);refill(&p);assert(p.free_count==p.sector_count);
}
static void synced_loops(void){
    sync_case(44100,(mw_loop){10,1500,200,1},1800,1,137,0,4,4);
    sync_case(22050,(mw_loop){5000,16000,100,1},44100,3,120,3,4,4);
    sync_case(44100,(mw_loop){100,1100,0,1},8000,1,240,0,4,4);
    sync_case(11025,(mw_loop){10,1200,60,0},1500,3,173,0,4,4);
    sync_case(22050,(mw_loop){5000,16000,100,1},44100,5,120,5,7,8);
    /* Impossible speed is explicitly rejected, never silently played
       off-tempo. The same WAV still plays one-shot at its normal rate. */
    disk bad;pv_player bp;mf_volume bv[PV_TRACKS];mf_entry be[PV_TRACKS];
    setup(&bad,&bp,bv,be,44100);mw_loop bl={0,100,0,0};
    assert(!pv_prepare_loop_region(&bp,&bv[0],&be[0],&memory,0,1800,&bl));
    pv_arm(&bp,&memory);pv_set_timing(&bp,0,0,8);
    pv_event(&bp,PV_EVENT(PV_ON,0,60),1);assert(!pv_active(&bp)&&bp.sync_rejects==1);
    pv_event(&bp,PV_EVENT(PV_ON,0,60),0);assert(pv_active(&bp)==1&&!bp.voice[0].sync_units&&!bp.voice[0].loop_mode);
    pv_stop(&bp);refill(&bp); /* cached loop, uncached tail */
    /* Simulated USB reads interrupt rendering at 920 us per sector;
       six long synced clips seek/refill concurrently before their boundary. */
    disk d;pv_player p;mf_volume v[PV_TRACKS];mf_entry e[PV_TRACKS];
    setup(&d,&p,v,e,22050);
    for(unsigned t=0;t<PV_TRACKS;t++){
        assert(!pv_prepare(&p,t,&v[0],&e[t],&memory,60,0));
        p.sample[t].loop=(mw_loop){8001,15991,220,1};
    }
    pv_arm(&p,&memory);pv_set_bpm(&p,120);
    for(unsigned t=0;t<PV_TRACKS;t++)pv_set_timing(&p,t,3,3);
    render_silent(&p,128);pv_event(&p,PV_EVENT(PV_ON,0,60),1);assert(pv_pending(&p)==PV_TRACKS);
    d.active=1;until(&d,OUT_RATE);assert(!pv_pending(&p)&&pv_active(&p)==PV_TRACKS);
    pv_set_bpm(&p,150);until(&d,OUT_RATE*2u);
    for(unsigned t=0;t<PV_TRACKS;t++)assert(!p.track[t].underruns&&p.track[t].triggers==1);
    pv_event(&p,PV_EVENT(PV_OFF,0,60),1);until(&d,OUT_RATE*5u);assert(!pv_active(&p));
    for(unsigned t=0;t<PV_TRACKS;t++)assert(!p.track[t].underruns);
    d.active=0;refill(&p);assert(p.free_count==p.sector_count);
    puts("rational synced periods, phase-continuous BPM change, crossfades, long starts, deferred boundary and natural tails PASS");
}
static void sequence_clock(void){
    disk d;pv_player p;mf_volume v[PV_TRACKS];mf_entry e[PV_TRACKS];setup(&d,&p,v,e,44100);
    assert(!pv_prepare_region(&p,&v[0],&e[0],&memory,0,1800));
    pv_arm(&p,&memory);pv_set_bpm(&p,120);
    static sq_bank bank;sq_init(&bank);sq_transport seq;sq_bind(&seq,&bank);
    assert(sq_put(&bank,0,0,1,60,64,1)==1);pv_seq_attach(&p,&seq,1);
    /* Live keyboard event has its own identity and is not stopped by seq. */
    sq_start(&seq,0);int16_t out[4];int32_t mix[2];
    pv_render(&p,out,mix,1);assert(!out[0]&&seq.running);
    assert(p.voice[0].active==3u&&p.voice[0].note==316u);
    uint32_t boundary=grid_frame(1,120);
    render_silent(&p,boundary-1u);assert(p.track[0].triggers==0);
    uint32_t reads=d.reads;pv_render(&p,out,mix,1);
    assert(d.reads==reads&&p.track[0].triggers==1&&out[0]==sample(0,0)*64/128);
    pv_event(&p,PV_EVENT(PV_LOCAL_ON,0,60),1);
    assert(pv_active(&p)==2);
    pv_seq_mixer(&p,1,0);assert(seq.running&&seq.mute_mask==1&&pv_active(&p)==1);
    pv_seq_stop(&p);assert(!seq.running&&pv_active(&p)==1);
    pv_event(&p,PV_EVENT(PV_LOCAL_OFF,0,60),1);assert(!pv_active(&p));
    puts("sequencer: sample-exact clock onset, staged lookahead, velocity and independent live notes PASS");
}
static void sequence_microtiming(void){
    disk d;pv_player p;mf_volume v[PV_TRACKS];mf_entry e[PV_TRACKS];setup(&d,&p,v,e,44100);
    assert(!pv_prepare_region(&p,&v[0],&e[0],&memory,0,1800));
    pv_arm(&p,&memory);pv_set_bpm(&p,120);
    static sq_bank b;sq_init(&b);b.swing=6;sq_transport q;sq_bind(&q,&b);
    assert(sq_put_timed(&b,0,0,1,60,64,1,5)==1);
    assert(sq_put_timed(&b,0,0,2,60,100,1,3)==1);
    pv_seq_attach(&p,&q,1);sq_start(&q,0);
    render_silent(&p,grid_frame(1,120));
    int16_t out[2];int32_t mix[1];pv_render(&p,out,mix,1);assert(!out[0]);
    /* One current held stage, one next-step stage, same pitch. */
    unsigned held=0,stage=0;
    for(unsigned i=0;i<p.capacity;i++)if(p.voice[i].active==3){held+=p.voice[i].note==828u;stage+=p.voice[i].note==316u;}
    assert(held==1&&stage==1);
    uint32_t first=(uint32_t)(((uint64_t)PV_GRID_DEN*35u+120u*4u*24u-1u)/(120u*4u*24u));
    render_silent(&p,first-grid_frame(1,120)-1u);assert(p.track[0].triggers==0);
    pv_render(&p,out,mix,1);assert(p.track[0].triggers==1&&out[0]==sample(0,0)*64/128);
    uint32_t second=(uint32_t)(((uint64_t)PV_GRID_DEN*51u+120u*4u*24u-1u)/(120u*4u*24u));
    for(uint32_t at=first+1u;at<second;at++)pv_render(&p,out,mix,1);
    assert(p.track[0].triggers==1);
    pv_render(&p,out,mix,1);assert(p.track[0].triggers==2&&out[0]==sample(0,0)*100/128);
    pv_seq_stop(&p);assert(!pv_active(&p));
    puts("sample-exact substep/swing onset and same-pitch dual lookahead PASS");
}
static void timed_take(void){
    disk d;pv_player p;mf_volume v[PV_TRACKS];mf_entry e[PV_TRACKS];setup(&d,&p,v,e,44100);
    assert(!pv_prepare_region(&p,&v[0],&e[0],&memory,0,1800));
    pv_arm(&p,&memory);pv_set_bpm(&p,120);
    static sq_bank b;sq_init(&b);sq_transport q;sq_bind(&q,&b);
    assert(sq_put(&b,0,0,0,60,100,4)==1);
    pv_seq_attach(&p,&q,1);sq_request(&q,0,0,0,0);sq_timed(&q,35,0);
    uint32_t start=(uint32_t)(((uint64_t)PV_GRID_DEN*35u+120u*4u*24u-1u)/(120u*4u*24u));
    render_silent(&p,start);assert(q.launch_serial==0);
    int16_t out[2];int32_t mix[1];pv_render(&p,out,mix,1);
    assert(q.launch_serial==1&&q.launch_time==35&&q.running&&!q.timed);
    sq_timed(&q,59,1);
    uint32_t stop=(uint32_t)(((uint64_t)PV_GRID_DEN*59u+120u*4u*24u-1u)/(120u*4u*24u));
    for(uint32_t i=start+1u;i<stop;i++){pv_render(&p,out,mix,1);}
    assert(q.running);pv_render(&p,out,mix,1);assert(!q.running&&!q.timed);
    puts("timed live take launch/stop PASS");
}
static void sequence_streamed(void){
    disk d;pv_player p;mf_volume v[PV_TRACKS];mf_entry e[PV_TRACKS];setup(&d,&p,v,e,22050);
    static sq_bank b;sq_init(&b);sq_transport q;sq_bind(&q,&b);
    for(unsigned t=0;t<PV_TRACKS;t++){
        assert(!pv_prepare(&p,t,&v[0],&e[t],&memory,60,0));p.sample[t].loop=(mw_loop){8001,15991,220,1};
        assert(sq_put(&b,0,t,0,60,127,8)==1);
    }
    pv_arm(&p,&memory);pv_set_bpm(&p,120);
    for(unsigned t=0;t<PV_TRACKS;t++)pv_set_timing(&p,t,8,3);
    pv_seq_attach(&p,&q,63u);
    d.active=1;until(&d,128u);sq_start(&q,0);
    until(&d,OUT_RATE*3u);
    assert(q.running&&!p.sequence_misses);
    for(unsigned t=0;t<PV_TRACKS;t++)assert(p.track[t].triggers==1&&!p.track[t].underruns);
    until(&d,OUT_RATE*4u+128u);
    for(unsigned t=0;t<PV_TRACKS;t++)assert(p.track[t].triggers==2&&!p.track[t].underruns);
    pv_seq_stop(&p);d.active=0;refill(&p);assert(!pv_active(&p)&&p.free_count==p.sector_count);
    puts("sequencer six synced USB streams, lookahead, independent live quantization and clean stop PASS");
}
static void metronome_test(void){
    static pv_player p;pv_output state={0};static fx_state fx;fx_eq eq={0};
    pv_set_bpm(&p,137);assert(pv_set_meter(&p,7,8));
    assert(pv_bar(&p)==14&&pv_beat(&p)==2&&p.clock_cycle==112);
    assert(pv_meter_division(&p,5)==14&&pv_meter_division(&p,8)==112);
    assert(!pv_set_meter(&p,7,3));
    pv_set_metronome(&p,100,1);unsigned beat=0,within=0;
    uint32_t next=0,total=grid_frame(126u,137);
    for(uint32_t at=0;at<total;){
        unsigned n=total-at<127u?total-at:127u;int32_t pcm[254];
        assert(!pv_render_stereo(&p,pcm,n,&state,PV_LIMIT_OFF,0,0,128));
        for(unsigned j=0;j<n;j++){
            if(at+j==next){within=384;beat++;next=grid_frame(beat*2u,137);}
            unsigned accented=(beat-1u)%7u==0,level=accented?100u:50u;
            int32_t x=(int32_t)((within*level*6u)>>2)*128;
            if(within&(accented?8u:16u))x=-x;
            assert(pcm[2u*j]==x&&pcm[2u*j+1u]==x);if(within)within--;
        }
        at+=n;
    }
    assert(beat==63&&p.clock_tick==14&&!pv_active(&p)&&!pv_pending(&p));
    int32_t buf[256];pv_set_metronome(&p,0,1);assert(!pv_render_stereo(&p,buf,128,&state,PV_LIMIT_OFF,0,0,128));
    for(unsigned j=0;j<256;j++)assert(!buf[j]);
    assert(pv_set_meter(&p,5,4)&&pv_bar(&p)==20&&p.clock_tick==0);
    pv_set_metronome(&p,100,1);fx.bpm=137;
    assert(!pv_render_fx(&p,buf,128,&state,&fx,&eq,PV_LIMIT_OFF,0,0,128)&&buf[0]!=0&&buf[0]==buf[1]);
    pv_set_metronome(&p,100,0);assert(!pv_render_fx(&p,buf,128,&state,&fx,&eq,PV_LIMIT_OFF,0,0,128));
    for(unsigned j=0;j<256;j++)assert(!buf[j]);
    /* Count-in through the real frame clock, not a manually called tick. */
    static sq_bank b;static sq_transport q;sq_init(&b);sq_bind(&q,&b);pv_seq_attach(&p,&q,0);
    assert(pv_set_meter(&p,7,8)&&pv_reset_grid(&p));sq_start_counted(&q,0,14,1);
    render_silent(&p,grid_frame(14,137));assert(q.count_in==1&&q.armed&&!q.running&&q.prepared);
    assert(!pv_set_meter(&p,5,4));render_silent(&p,1);assert(q.running&&!q.count_in&&q.step[0]==0);
    pv_seq_stop(&p);assert(pv_set_meter(&p,5,4));
    puts("sample-accurate accented 7/8 click across clock wrap, 5/4, FX output, mute and counted recording start PASS");
}
static void rate_headroom_test(void){
    static pv_player p;static pv_sample sample;
    memset(&p,0,sizeof p);sample.samples=65536;sample.rate=44100;p.capacity=1;
    pv_voice *v=&p.voice[0];v->active=1;v->source=&sample;v->step=65536;v->produced=2048;
    assert(pv_headroom(&p)&&pv_headroom_frames(&p,256));
    v->step=8u*65536u;assert(pv_headroom(&p)&&!pv_headroom_frames(&p,256));
    v->produced=8192;assert(pv_headroom_frames(&p,256));
    v->produced=0;sample.cached=0;assert(!pv_headroom_frames(&p,256));
    v->active=0;assert(pv_headroom_frames(&p,256));
    puts("pitch-aware optional foreground service headroom PASS");
}
int main(void){
    rate_headroom_test();metronome_test();sequence_clock();sequence_microtiming();timed_take();sequence_streamed();
    preview_region();looping();quantize();synced_loops();
    stereo_controls();mix_levels();parser();exact(44100,6,60,65536);exact(22050,6,72,65536);
    exact(44100,1,72,131072);exact(44100,1,48,32768);
    exact(22050,1,67,49096);
    exact(11025,6,60,16384);exact(11025,1,48,8192);
    exact(11025,1,67,24548);exact(11025,1,84,65536);
    mixed_rates();low_rate_polyphony();poly();adaptive();
    puts("STREAM pitched layer, interpolation, shared cache, polyphony and MIDI tests PASS");
}
