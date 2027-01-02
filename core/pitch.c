/* SPDX-License-Identifier: GPL-3.0-only */
#include "pitch.h"
#include <string.h>
#define BARRIER() __asm__ volatile("" ::: "memory")
_Static_assert(PV_MAX_SECTORS<PV_NO_BLOCK,"sector IDs must not collide with sentinel");
_Static_assert((PV_BLOCKS&(PV_BLOCKS-1u))==0,"voice ring must be a power of two");
_Static_assert(PV_MULTI_LIMIT>=PV_TRACKS*PV_PAGE,"classic attacks must fit");
static const uint32_t ratios[49]={16384u, 17358u, 18390u, 19484u, 20643u, 21870u, 23170u, 24548u, 26008u, 27554u, 29193u, 30929u, 32768u, 34716u, 36781u, 38968u, 41285u, 43740u, 46341u, 49097u, 52016u, 55109u, 58386u, 61858u, 65536u, 69433u, 73562u, 77936u, 82570u, 87480u, 92682u, 98193u, 104032u, 110218u, 116772u, 123715u, 131072u, 138866u, 147123u, 155872u, 165140u, 174960u, 185364u, 196386u, 208064u, 220436u, 233544u, 247431u, 262144u};
static const pv_sample *sample_of(const pv_player *p,const pv_voice *a){(void)p;return a->source;}
static int16_t pcm(const uint8_t *p){return (int16_t)((uint16_t)p[0]|(uint16_t)p[1]<<8);}
static uint32_t body_start(const pv_sample *s){return (s->data_offset+2u*s->cached)&~(PV_SECTOR-1u);}
static uint32_t body_size(const pv_sample *s){return s->data_offset+2u*s->samples-body_start(s);}
static uint8_t *arena(pv_player *p){return (uint8_t *)p->memory;}
static int bind(pv_player *p,mf_volume *v,pv_memory *memory){
    if(p->memory&&(p->memory!=memory||p->volume!=v))return -1;
    p->memory=memory;p->volume=v;return 0;
}
static int read_source(pv_sample *s,mf_volume *v,const mf_entry *e){
    mf_file f;mw_wav w;
    if(mf_open(v,&f,e)||mw_parse(mf_read_at,&f,e->size,&w))return -1;
    *s=(pv_sample){.cluster=e->cluster,.size=e->size,.data_offset=w.data_offset,
                   .rate=(uint16_t)w.sample_rate,.samples=w.data_bytes/2u,.loop=w.loop};return 0;
}
static int source_open(const pv_player *p,const pv_sample *s,mf_file *f){
    mf_entry e={.cluster=s->cluster,.size=s->size};
    return mf_open(p->volume,f,&e);
}
static uint32_t attack_min(const pv_sample *s){return 2u*((s->rate*6u+999u)/1000u);}
static int cache_source(pv_player *p,pv_sample *s,unsigned at,uint32_t budget,unsigned single){
    uint32_t bytes=s->samples*2u;
    if(bytes>budget){
        bytes=budget&~1u;
        /* Prefer a body that starts on a sector boundary when possible. */
        uint32_t aligned=(s->data_offset+bytes)&~(PV_SECTOR-1u);
        if(aligned>s->data_offset&&(single||aligned-s->data_offset>=attack_min(s)))bytes=aligned-s->data_offset;
    }
    if(at>PV_MULTI_LIMIT||bytes>PV_MULTI_LIMIT-at||bytes/2u>UINT16_MAX)return -1;
    s->attack_offset=at;s->cached=(uint16_t)(bytes/2u);
    mf_file f;
    return bytes&&(source_open(p,s,&f)||mf_read_at(&f,s->data_offset,arena(p)+at,bytes))?-1:0;
}
int pv_prepare(pv_player *p,unsigned t,mf_volume *v,const mf_entry *e,
               pv_memory *memory,unsigned root,unsigned channel){
    if(t>=PV_TRACKS||root>127||channel>15||p->multi_samples||bind(p,v,memory))return -1;
    unsigned i=0;
    for(;i<p->samples;i++)if(p->sample[i].cluster==e->cluster&&p->sample[i].size==e->size)break;
    if(i==p->samples){
        if(i>=PV_TRACKS)return -1;
        pv_sample *s=&p->sample[i];
        if(read_source(s,v,e)||cache_source(p,s,i*PV_PAGE,PV_PAGE,1))return -1;
        p->samples++;p->arena_used=p->samples*PV_PAGE;
    }
    p->track[t]=(pv_track){.sample=i,.root=root,.channel=channel,.rate=p->sample[i].rate,.min_buffered=UINT32_MAX};
    p->mask|=1u<<t;return 0;
}
int pv_prepare_region(pv_player *p,mf_volume *v,const mf_entry *e,pv_memory *memory,uint32_t start,uint32_t end){
    if(p->samples||p->multi_samples||p->mask||bind(p,v,memory))return -1;
    pv_sample *s=&p->sample[0];
    if(read_source(s,v,e)||start>=end||end>s->samples)return -1;
    s->data_offset+=2u*start;s->samples=end-start;s->loop=(mw_loop){0};
    if(cache_source(p,s,0,PV_PAGE,1))return -1;
    p->samples=1;p->arena_used=PV_PAGE;
    p->track[0]=(pv_track){.sample=0,.root=60,.channel=0,.rate=s->rate,.min_buffered=UINT32_MAX};
    p->mask=1;return 0;
}
int pv_prepare_loop_region(pv_player *p,mf_volume *v,const mf_entry *e,pv_memory *memory,uint32_t start,uint32_t end,const mw_loop *loop){
    if(!loop||!mw_loop_valid(loop,end)||loop->start<start||pv_prepare_region(p,v,e,memory,start,end))return -1;
    pv_sample *s=&p->sample[0];
    if(loop->fade>s->rate*MW_FADE_MAX_MS/1000u)return -1;
    s->loop=(mw_loop){loop->start-start,loop->end-start,loop->fade,loop->tail};return 0;
}
int pv_prepare_loop_file(pv_player *p,mf_volume *v,const mf_entry *e,pv_memory *memory){
    mf_file f;mw_wav w;
    if(mf_open(v,&f,e)||mw_parse(mf_read_at,&f,e->size,&w))return -1;
    if(!mw_loop_valid(&w.loop,w.data_bytes/2u))return pv_prepare_region(p,v,e,memory,0,w.data_bytes/2u);
    return pv_prepare_loop_region(p,v,e,memory,w.loop.start,w.loop.end,&w.loop);
}
int pv_note_number(const char *name){
    unsigned n=0;while(name[n])n++;
    if(n<7||name[n-4]!='.'||(name[n-3]!='W'&&name[n-3]!='w')||
       (name[n-2]!='A'&&name[n-2]!='a')||(name[n-1]!='V'&&name[n-1]!='v'))return -1;
    unsigned note=0;
    for(unsigned i=n-7;i<n-4;i++){
        if(name[i]<'0'||name[i]>'9')return -1;
        note=note*10u+(unsigned)(name[i]-'0');
    }
    return note<=127u?(int)note:-1;
}
int pv_prepare_multi(pv_player *p,unsigned t,mf_volume *v,uint32_t instrument,
                     pv_memory *memory,unsigned channel){
    if(t>=PV_TRACKS||channel>15||!instrument||bind(p,v,memory))return -1;
    pv_track tr={.instrument=instrument,.channel=channel,.min_buffered=UINT32_MAX};
    for(unsigned i=0;i<PV_TRACKS;i++)if((p->mask&(1u<<i))&&p->track[i].instrument==instrument){
        tr.record=p->track[i].record;tr.count=p->track[i].count;tr.rate=p->track[i].rate;
        p->track[t]=tr;p->mask|=1u<<t;return 0;
    }
    unsigned first=(p->arena_used+sizeof(pv_sample)-1u)/sizeof(pv_sample);
    mf_dir dir;if(mf_open_dir(v,instrument,&dir))return -1;
    mf_entry e;int rc;unsigned count=0,common=0;
    while((rc=mf_next_wav(&dir,&e))==1){
        int note=pv_note_number(e.name);if(note<0)continue;
        if(count>=128u||(first+count+1u)*sizeof(pv_sample)>PV_MULTI_LIMIT)return -2;
        pv_sample *records=memory->records+first;
        unsigned j=0;while(j<count&&records[j].note<(unsigned)note)j++;
        if(j<count&&records[j].note==(unsigned)note)return -3;
        pv_sample s;if(read_source(&s,v,&e))return -1;
        s.note=(uint8_t)note;
        if(!count)common=s.rate;else if(common!=s.rate)common=0;
        for(unsigned k=count;k>j;k--)records[k]=records[k-1u];
        records[j]=s;count++;
    }
    if(rc<0)return -1;
    if(!count)return -4;
    tr.record=(uint16_t)first;tr.count=(uint16_t)count;tr.rate=(uint16_t)common;
    p->arena_used=(first+count)*sizeof(pv_sample);p->multi_samples+=count;
    p->track[t]=tr;p->mask|=1u<<t;return 0;
}
int pv_prepare_map(pv_player *p,unsigned t,mf_volume *v,const pv_map_ref notes[128],
                   pv_memory *memory,unsigned channel){
    if(t>=PV_TRACKS||channel>15||bind(p,v,memory))return -1;
    /* Sentinel outside the FAT32 cluster range: unique per MAP track. */
    pv_track tr={.instrument=UINT32_MAX-t,.channel=channel,.min_buffered=UINT32_MAX};
    unsigned first=(p->arena_used+sizeof(pv_sample)-1u)/sizeof(pv_sample);
    unsigned count=0,common=0;
    for(unsigned note=0;note<128;note++){
        if(!notes[note].cluster)continue;
        if((first+count+1u)*sizeof(pv_sample)>PV_MULTI_LIMIT)return -2;
        mf_entry e={.cluster=notes[note].cluster,.size=notes[note].size};
        pv_sample *s=memory->records+first+count;
        if(read_source(s,v,&e))return -1;
        s->note=(uint8_t)note;
        if(!count)common=s->rate;else if(common!=s->rate)common=0;
        count++;
    }
    if(!count)return -4;
    tr.record=(uint16_t)first;tr.count=(uint16_t)count;tr.rate=(uint16_t)common;
    p->arena_used=(first+count)*sizeof(pv_sample);p->multi_samples+=count;
    p->track[t]=tr;p->mask|=1u<<t;return 0;
}
int pv_cache_multi(pv_player *p){
    if(!p->multi_samples)return 0;
    unsigned at=p->arena_used;
    uint32_t sum_rate=0,space=PV_MULTI_LIMIT-at;
    for(unsigned t=0;t<PV_TRACKS;t++){
        pv_track *tr=&p->track[t];if(!tr->instrument)continue;
        unsigned shared=0;for(unsigned j=0;j<t;j++)if(p->track[j].instrument==tr->instrument)shared=1;
        if(!shared)for(unsigned j=0;j<tr->count;j++)sum_rate+=p->memory->records[tr->record+j].rate/11025u;
    }
    if(!sum_rate)return -1;
    for(unsigned t=0;t<PV_TRACKS;t++){
        pv_track *tr=&p->track[t];if(!tr->instrument)continue;
        unsigned shared=0;for(unsigned j=0;j<t;j++)if(p->track[j].instrument==tr->instrument)shared=1;
        if(shared)continue;
        for(unsigned j=0;j<tr->count;j++){
            pv_sample *s=p->memory->records+tr->record+j;
            /* Supported rates are 1, 2 or 4 times 11025 Hz. Use these
               exact integer weights to avoid overflowing a 32-bit product. */
            uint32_t budget=space*(s->rate/11025u)/sum_rate;
            if(budget>PV_PAGE)budget=PV_PAGE;
            if(cache_source(p,s,at,budget,0))return -1;
            at+=2u*s->cached;
        }
    }
    p->arena_used=at;return 0;
}
void pv_arm(pv_player *p,pv_memory *memory){
    unsigned reserved=(p->arena_used+PV_PAGE-1u)/PV_PAGE;
    unsigned pool_pages=PV_PAGES-reserved;
    p->capacity=(p->samples||p->multi_samples)?PV_MAX_VOICES:0;
    p->bpm=p->clock_bpm=120;p->clock_phase=p->clock_steps=p->clock_tick=0;p->clock_edge=1;p->pending_count=0;
    p->bar_ticks=SQ_BAR;p->beat_ticks=4;p->clock_cycle=8u*SQ_BAR;p->metro_volume=p->metro_enabled=p->metro_left=0;
    p->pool=memory->pages+reserved;p->sector_count=p->capacity?pool_pages*8u:0;p->free_count=p->sector_count;
    for(unsigned i=0;i<p->free_count;i++)p->free_ids[i]=(uint16_t)i;
    for(unsigned i=0;i<p->capacity;i++){
        memset(p->voice[i].blocks,0xff,sizeof p->voice[i].blocks);
        p->voice[i].fat.lba=UINT32_MAX;
    }
}
static uint8_t *block_ptr(const pv_player *p,unsigned id){
    return p->pool[id>>3]+(id&7u)*PV_SECTOR;
}
static void release_block(pv_player *p,pv_voice *a,unsigned i){
    unsigned id=a->blocks[i];
    if(id!=PV_NO_BLOCK){a->blocks[i]=PV_NO_BLOCK;p->free_ids[p->free_count++]=(uint16_t)id;}
}
static void release_all(pv_player *p,pv_voice *a){
    a->epoch=0;BARRIER();
    for(unsigned i=0;i<PV_BLOCKS;i++)release_block(p,a,i);
}
static void stop(pv_voice *a){a->active=0;if(++a->generation==0)a->generation=1;}
/* State 3 reserves a voice for a future grid boundary. Its stream can
   refill in foreground but neither sound nor choke another voice yet. */
static void pending_remove(pv_player *p,unsigned at){
    for(unsigned j=at+1;j<p->pending_count;j++)p->pending[j-1]=p->pending[j];
    p->pending_count--;
}
static void cancel_pending(pv_player *p,unsigned t,unsigned identity,unsigned gate_only){
    for(unsigned i=0;i<p->pending_count;){
        const pv_pending_note *q=&p->pending[i];
        if(q->track==t&&(identity>=256u||q->note==identity)&&(!gate_only||q->gate)){
            for(unsigned j=0;j<p->capacity;j++){
                pv_voice *v=&p->voice[j];
                if(v->active==3&&v->track==t&&v->note==q->note)stop(v);
            }
            pending_remove(p,i);
        }else i++;
    }
}
void pv_stop(pv_player *p){pv_seq_stop(p);p->pending_count=0;for(unsigned i=0;i<p->capacity;i++)stop(&p->voice[i]);}
void pv_stop_track(pv_player *p,unsigned t){
    cancel_pending(p,t,256u,0);
    for(unsigned i=0;i<p->capacity;i++)if(p->voice[i].active&&p->voice[i].track==t)stop(&p->voice[i]);
}
unsigned pv_active(const pv_player *p){unsigned n=0;for(unsigned i=0;i<p->capacity;i++)n+=!!p->voice[i].active;return n;}
unsigned pv_pending(const pv_player *p){return p->pending_count;}
unsigned pv_track_active(const pv_player *p,unsigned t){unsigned n=0;for(unsigned i=0;i<p->capacity;i++)if(p->voice[i].active&&p->voice[i].track==t)n++;return n;}
void pv_set_bpm(pv_player *p,unsigned bpm){p->bpm=(uint8_t)(bpm<40u?40u:bpm>240u?240u:bpm);}
int pv_set_meter(pv_player *p,unsigned beats,unsigned unit){
    if(!sq_meter_valid(beats,unit))return 0;
    unsigned bar=sq_bar_ticks(beats,unit),beat=sq_beat_ticks(unit);
    if(bar==pv_bar(p)&&beat==pv_beat(p))return 1;
    if(!pv_reset_grid(p))return 0;
    p->bar_ticks=(uint16_t)bar;p->beat_ticks=(uint8_t)beat;p->clock_cycle=(uint16_t)(8u*bar);return 1;
}
void pv_set_metronome(pv_player *p,unsigned volume,unsigned enabled){
    p->metro_volume=(uint8_t)(volume>100u?100u:volume);p->metro_enabled=(uint8_t)(volume&&enabled);
    if(!p->metro_enabled)p->metro_left=0;
}
void pv_set_timing(pv_player *p,unsigned track,unsigned quantize,unsigned sync){
    if(track>=PV_TRACKS||quantize>PV_TIMING_MAX||sync>PV_TIMING_MAX)return;
    pv_track *t=&p->track[track];
    if(t->quantize!=quantize||t->sync!=sync){
        cancel_pending(p,track,256u,0);
        for(unsigned i=0;i<p->capacity;i++)if(p->voice[i].active==3u&&p->voice[i].track==track&&p->voice[i].note>=256u)stop(&p->voice[i]);
    }
    t->quantize=(uint8_t)quantize;t->sync=(uint8_t)sync;
}
int pv_reset_grid(pv_player *p){
    if(pv_active(p)||pv_pending(p)||(p->sequence&&(p->sequence->armed||p->sequence->running||p->sequence->timed)))return 0;
    p->clock_phase=p->clock_steps=p->clock_tick=0;p->clock_edge=1;p->metro_left=0;return 1;
}
uint32_t pv_track_rate(const pv_player *p,unsigned t){
    if(t>=PV_TRACKS||!(p->mask&(1u<<t)))return 0;
    return p->track[t].rate;
}
static uint32_t available(const pv_voice *,const pv_sample *);
static int all_read(const pv_voice *,const pv_sample *);
/* Exact rational Q16 increment for the repeated (overlapped) source period.
   The quotient is bounded by the existing pitch engine range; binary
   division avoids requiring a target 64-bit division runtime. */
static int sync_rate(const pv_sample *s,unsigned units,unsigned bpm,uint32_t *step,uint32_t *rem,uint32_t *den){
    uint32_t period=s->loop.end-s->loop.start-s->loop.fade,d=PV_GRID_DEN*units;
    uint64_t num=((uint64_t)period<<16)*(4u*bpm);
    uint32_t native=s->rate==11025?16384u:s->rate==22050?32768u:65536u;
    if(num<(uint64_t)d*(native/8u)||num>(uint64_t)d*(native*8u))return 0;
    uint32_t q=0;
    for(unsigned bit=524288u;bit;bit>>=1){
        uint64_t k=(uint64_t)d*bit;if(num>=k){num-=k;q|=bit;}
    }
    *step=q;*rem=(uint32_t)num;*den=d;return 1;
}
static unsigned gate_for(const pv_track *t,unsigned note,unsigned gate){
    return t->notes?!!(t->notes[note].flags&PV_NOTE_GATE):!!gate;
}
static uint32_t onset_need(const pv_voice *a,const pv_sample *s){
    uint32_t n=attack_min(s);
    if(a->sync_units||a->active==3u){
        uint32_t at=2u*((a->step*265u+65535u)>>16);if(at>n)n=at;
    }
    return n;
}
static unsigned onset_ready(const pv_voice *a,const pv_sample *s){
    return all_read(a,s)||available(a,s)>=onset_need(a,s);
}
/* Chokes and same-note replacement are committed at the audible boundary,
   not when a scheduled voice is reserving/refilling its RAM ring. */
static void activate_voice(pv_player *p,pv_voice *a,unsigned state){
    unsigned group=a->note_flags>>1;
    for(unsigned i=0;i<p->capacity;i++){
        pv_voice *b=&p->voice[i];
        if(b!=a&&b->active&&b->active!=3u&&b->track==a->track&&
           (b->note==a->note||(group&&(b->note_flags>>1)==group)))stop(b);
    }
    a->age=++p->age;p->track[a->track].triggers++;BARRIER();a->active=state;
}
/* Return voice index, -1 for an invalid source/rate, -2 if every slot is
   occupied and this early preparation must not steal a sounding voice. */
static int prepare_note(pv_player *p,unsigned t,unsigned note,unsigned local,unsigned gate,unsigned stage,unsigned steal){
    unsigned identity=note|(local<<7);
    pv_track *tr=&p->track[t];const pv_sample *s;
    int diff=0;
    if(tr->instrument){
        const pv_sample *records=p->memory->records+tr->record;
        int target=(int)note;
        if(tr->instrument<UINT32_MAX-PV_TRACKS)target+=tr->transpose;
        else diff=tr->transpose;
        if(target<0||target>127){p->rejected++;return -1;}
        unsigned lookup=(unsigned)target,lo=0,hi=tr->count;
        while(lo<hi){unsigned m=(lo+hi)/2u;if(records[m].note<lookup)lo=m+1u;else hi=m;}
        if(lo==tr->count||records[lo].note!=lookup){p->rejected++;return -1;}
        s=&records[lo];
    }else{s=&p->sample[tr->sample];diff=(int)note-(int)tr->root;}
    unsigned looping=gate&&mw_loop_valid(&s->loop,s->samples);
    unsigned units=looping?pv_meter_division(p,tr->sync):0;
    if(!tr->instrument){
        if(!units&&(diff< -24||diff>24)){p->rejected++;return -1;}
        diff+=tr->transpose;
    }
    const pv_note_params *np=tr->notes?&tr->notes[note]:0;
    unsigned flags=(np?(np->flags&~PV_NOTE_GATE):0u)|(gate?PV_NOTE_GATE:0u);
    if(np)diff+=np->transpose;
    uint32_t step,rem=0,den=0;
    unsigned bpm=p->bpm?p->bpm:120u;
    if(units){
        if(!sync_rate(s,units,bpm,&step,&rem,&den)){p->rejected++;p->sync_rejects++;return -1;}
    }else{
        unsigned up=0,down=0;
        if(diff>24){diff-=12;up=1;}else if(diff< -24){diff+=12;down=1;}
        step=(ratios[diff+24]<<up)>>(down+(s->rate==11025?2u:s->rate==22050?1u:0u));
    }
    unsigned pick=p->capacity,idle=p->capacity,old=p->capacity,reserved=p->capacity,choked=p->capacity;
    uint32_t oldest=0;
    for(unsigned i=0;i<p->capacity;i++){
        pv_voice *a=&p->voice[i];
        if(a->active){
            if(a->track==t&&a->note==identity&&(steal||a->active==3u)){pick=i;break;}
            if(a->active==3u){if(reserved==p->capacity)reserved=i;continue;}
            if(steal&&a->track==t&&(flags>>1)&&(a->note_flags>>1)==(flags>>1))choked=i;
            uint32_t age=p->age-a->age;
            if(old==p->capacity||age>oldest){old=i;oldest=age;}
        }else if(idle==p->capacity)idle=i;
    }
    if(pick==p->capacity){
        if(idle!=p->capacity)pick=idle;
        else if(steal&&choked!=p->capacity)pick=choked;
        else if(steal&&reserved!=p->capacity)pick=reserved;
        else if(steal&&old!=p->capacity){pick=old;p->steals++;}
        else return -2;
    }
    pv_voice *a=&p->voice[pick];
    stop(a);a->track=t;a->note=identity;a->source=s;a->pos=0;a->frac=0;
    a->step=step;a->sync_units=(uint16_t)units;a->sync_bpm=(uint8_t)bpm;
    a->sync_den=den;a->sync_rem=rem;a->sync_err=0;
    a->note_flags=(uint8_t)flags;a->velocity=127;
    a->loop_mode=0;a->loop_streaming=0;a->loop_read=0;
    a->loop_release=a->loop_tail=a->loop_done=a->loop_exiting=0;
    if(looping){
        a->loop_mode=(s->loop.end<=s->cached&&(!s->loop.tail||s->samples<=s->cached))?2u:1u;
        a->loop_prefix=s->cached<s->loop.end-s->loop.fade?s->cached:s->loop.end-s->loop.fade;
        /* Sync starts at the repeated region, after the overlapped head,
           rather than letting the one-time attack offset the beat phase. */
        if(units)a->pos=s->loop.start+s->loop.fade;
        if(a->loop_mode==1u&&a->loop_prefix==s->loop.end)a->loop_prefix--;
        if(a->loop_prefix<a->pos)a->loop_prefix=a->pos;
        a->loop_streaming=a->pos>=a->loop_prefix;
    }
    a->delay=(((uint32_t)tr->delay_ms+(np?np->delay_ms:0u))*44100u+500u)/1000u;
    unsigned wait=a->loop_mode==1u?2u*(a->loop_prefix-a->pos)<onset_need(a,s):
        !a->loop_mode&&tr->instrument&&s->cached<s->samples&&2u*s->cached<attack_min(s);
    if(stage){a->age=++p->age;BARRIER();a->active=3;return (int)pick;}
    if(wait)p->waits++;
    activate_voice(p,a,wait?2u:1u);return (int)pick;
}
static int staged_voice(const pv_player *p,unsigned track,unsigned note){
    for(unsigned i=0;i<p->capacity;i++)if(p->voice[i].active==3u&&p->voice[i].track==track&&p->voice[i].note==note)return (int)i;
    return -1;
}
static void trigger_note(pv_player *p,unsigned t,unsigned note,unsigned local,unsigned gate){
    gate=gate_for(&p->track[t],note,gate);
    if(!p->track[t].quantize){(void)prepare_note(p,t,note,local,gate,0,1);return;}
    unsigned identity=note|(local?128u:0u);
    /* Latest trigger for the same note wins, retaining arrival order for
       choke groups. Early preparation never interrupts sounding voices. */
    cancel_pending(p,t,identity,0);
    if(p->pending_count>=PV_PENDING_MAX){p->quant_drops++;p->rejected++;return;}
    int v=prepare_note(p,t,note,local,gate,1,0);
    if(v==-1)return;
    p->pending[p->pending_count]=(pv_pending_note){(uint8_t)t,(uint8_t)identity,(uint8_t)gate};
    BARRIER();p->pending_count++;
}
/* Choose the current iteration's unblended exit, or the next clean one
   if overlap has already started. Streamed voices need enough source
   frames for a foreground refill; very short loops may need extra turns. */
static void note_release(pv_player *p,pv_voice *a){
    const pv_sample *s=a->source;
    if(!a->loop_mode||!s->loop.tail||a->delay||a->active==2u){stop(a);return;}
    if(a->loop_release)return;
    const mw_loop *l=&s->loop;
    uint32_t blend=l->end-l->fade,base=l->start+l->fade,period=l->end-base;
    uint32_t pos=a->pos,distance=pos<=blend?blend-pos:l->end-pos+blend-base;
    if(a->loop_mode==1u){
        /* Allow ~6 ms plus ~2 ms per competing active voice for
           foreground service, scaled to this voice's pitch. */
        unsigned frames=265u+90u*(pv_active(p)-1u);
        uint32_t guard=(a->step*frames+65535u)>>16;
        if(distance<guard){
            uint32_t extra=((guard-distance+period-1u)/period)*period;
            if(extra<=UINT32_MAX/2u-distance)distance+=extra;
        }
    }
    uint32_t logical=a->loop_streaming?a->loop_read:2u*(pos-a->loop_prefix);
    a->loop_cut=logical+2u*distance;
    BARRIER();a->loop_release=1;
}
static void sequence_emit(void *ctx,unsigned kind,unsigned t,unsigned note,unsigned velocity){
    pv_player *p=ctx;
    if(kind==SQ_AUTOMATION||kind==SQ_AUTO_RESET){if(p->automation)p->automation(p,kind,t,note,velocity);return;}
    if(kind==SQ_STOP||kind==SQ_CLEAR_STAGE||kind==SQ_CLEAR_TRACK||kind==SQ_MUTE_TRACK){
        for(unsigned i=0;i<p->capacity;i++){
            pv_voice *a=&p->voice[i];
            if(a->active&&a->note>=256u&&(kind==SQ_STOP||(kind==SQ_MUTE_TRACK&&a->track==t)||(kind!=SQ_MUTE_TRACK&&a->active==3u&&((kind==SQ_CLEAR_STAGE&&!(a->note&512u))||(kind==SQ_CLEAR_TRACK&&a->track==t)))))stop(a);
        }return;
    }
    if(t>=PV_TRACKS||note>127u)return;
    unsigned identity=note|256u;
    if(kind==SQ_OFF){
        for(unsigned i=0;i<p->capacity;i++){
            pv_voice *a=&p->voice[i];
            if(a->active&&a->active!=3u&&a->track==t&&a->note==identity&&(a->note_flags&PV_NOTE_GATE))note_release(p,a);
        }return;
    }
    if(!(p->mask&(1u<<t)))return;
    unsigned gate=gate_for(&p->track[t],note,p->sequence_gate&(1u<<t));
    /* A staged onset delayed within the current step gets a distinct
       temporary identity, preserving full next-step USB lookahead. */
    int i=kind==SQ_ON?staged_voice(p,t,identity|512u):-1;
    if(i<0)i=staged_voice(p,t,identity);
    if(i>=0&&!!(p->voice[i].note_flags&PV_NOTE_GATE)!=gate){stop(&p->voice[i]);i=-1;}
    if(i<0)i=prepare_note(p,t,note,2,gate,1,kind==SQ_ON);
    if(i<0){if(kind==SQ_ON)p->sequence_misses++;return;}
    pv_voice *a=&p->voice[i];a->velocity=(uint8_t)velocity;
    if(kind==SQ_PREPARE_DELAY)a->note=identity|512u;
    if(kind==SQ_ON){
        a->note=identity;
        if(onset_ready(a,a->source))activate_voice(p,a,1);
        else {stop(a);p->sequence_misses++;}
    }
}
void pv_seq_attach(pv_player *p,sq_transport *q,unsigned gate_mask){
    p->sequence=q;p->sequence_gate=gate_mask;
}
void pv_seq_auto_enable(pv_player *p,unsigned enabled){if(p->sequence)sq_auto_enable(p->sequence,enabled,sequence_emit,p);}
void pv_seq_stop(pv_player *p){if(p->sequence)sq_stop(p->sequence,sequence_emit,p);}
void pv_seq_mixer(pv_player *p,unsigned mute,unsigned solo){if(p->sequence)sq_mixer(p->sequence,mute,solo,sequence_emit,p);}
void pv_event_mask(pv_player *p,unsigned e,unsigned gate_mask){
    unsigned type=e>>11,ch=(e>>7)&15u,note=e&127u;
    if(type==PV_ON){for(unsigned t=0;t<PV_TRACKS;t++)if((p->mask&(1u<<t))&&p->track[t].channel==ch)trigger_note(p,t,note,0,gate_mask&(1u<<t));}
    else if(type==PV_LOCAL_ON){if(ch<PV_TRACKS&&(p->mask&(1u<<ch)))trigger_note(p,ch,note,1,gate_mask&(1u<<ch));}
    else if(type==PV_LOCAL_OFF){
        if(ch<PV_TRACKS){
            cancel_pending(p,ch,note|128u,1);
            for(unsigned i=0;i<p->capacity;i++){
                pv_voice *a=&p->voice[i];
                if(a->active&&a->active!=3u&&a->track==ch&&a->note==(note|128u)&&(a->loop_mode||(p->track[ch].notes?(a->note_flags&PV_NOTE_GATE):(gate_mask&(1u<<ch)))))note_release(p,a);
            }
        }
    }else if(type==PV_PANIC||type==PV_OFF){
        for(unsigned t=0;t<PV_TRACKS;t++)if(p->track[t].channel==ch){
            /* TRS panic must not clear the independently routed local keys. */
            if(type==PV_PANIC){
                for(unsigned j=0;j<p->pending_count;){
                    if(p->pending[j].track==t&&p->pending[j].note<128u)cancel_pending(p,t,p->pending[j].note,0);else j++;
                }
            }else cancel_pending(p,t,note,1);
        }
        for(unsigned i=0;i<p->capacity;i++){
            pv_voice *a=&p->voice[i];
            if(a->active&&a->active!=3u&&a->note<128u&&p->track[a->track].channel==ch&&
               (type==PV_PANIC||((a->loop_mode||(p->track[a->track].notes?(a->note_flags&PV_NOTE_GATE):(gate_mask&(1u<<a->track))))&&a->note==note))){
                if(type==PV_PANIC)stop(a);else note_release(p,a);
            }
        }
    }
}
void pv_event(pv_player *p,unsigned e,unsigned gate){
    pv_event_mask(p,e,gate?((1u<<PV_TRACKS)-1u):0u);
}
static uint32_t available(const pv_voice *a,const pv_sample *s){
    uint32_t pos=a->pos;
    if(a->loop_mode==2u)return PV_PAGE;
    if(a->loop_mode==1u){
        uint32_t prefix=!a->loop_streaming&&pos<a->loop_prefix?2u*(a->loop_prefix-pos):0;
        return prefix+(a->epoch==a->generation?a->produced-a->consumed:0u);
    }
    uint32_t prefix=pos<s->cached?(s->cached-pos)*2u:0;
    uint32_t body=0;
    if(a->epoch==a->generation){
        uint32_t prod=a->produced,cons=a->consumed;
        if(prod>=cons)body=prod-cons;
    }
    return prefix+body;
}
static int all_read(const pv_voice *a,const pv_sample *s){
    if(a->loop_mode)return a->loop_mode==2u||(a->epoch==a->generation&&a->loop_done);
    return s->cached==s->samples||(a->epoch==a->generation&&a->produced==body_size(s));
}
int pv_headroom(const pv_player *p){
    for(unsigned i=0;i<p->capacity;i++){
        const pv_voice *a=&p->voice[i];if(!a->active)continue;
        const pv_sample *s=sample_of(p,a);
        if(!all_read(a,s)&&available(a,s)<PV_PAGE/2u)return 0;
    }return 1;
}
/* Loop positions remain in source coordinates. The logical ring already
   includes blended overlap frames, so its reader never seeks or requests USB.
   Snapshot the FAT cursor at the loop start on the first pass, including
   its cycle guard; every subsequent wrap resumes from that checkpoint. */
static int loop_raw(pv_player *p,const pv_sample *s,mf_file *f,uint32_t pos,uint8_t *dst,uint32_t n){
    if(pos<s->cached){
        uint32_t k=s->cached-pos;if(k>n)k=n;
        memcpy(dst,arena(p)+s->attack_offset+2u*pos,2u*k);
        pos+=k;dst+=2u*k;n-=k;
    }
    return n?mf_read_at(f,s->data_offset+2u*pos,dst,2u*n):0;
}
static int loop_fill(pv_player *p,pv_voice *a,const pv_sample *s,uint8_t *dst,uint32_t remaining){
    const mw_loop *l=&s->loop;uint32_t pos=a->loop_write_pos;
    uint8_t head[PV_SECTOR],*cycle=0;
    while(remaining){
        if(!a->loop_bookmarked&&pos>=l->start){
            uint8_t first[2];if(l->end>s->cached&&mf_read_at(&a->file,s->data_offset+2u*l->start,first,2))return -1;
            a->loop_bookmark=a->loop_head=a->file;a->loop_bookmarked=1;
        }
        uint32_t stop_at=l->end,blend_at=l->end-l->fade;
        if(pos<l->start)stop_at=l->start;
        else if(pos<blend_at)stop_at=blend_at;
        uint32_t n=stop_at-pos;if(n>remaining)n=remaining;
        if(pos==blend_at&&!a->loop_exit_bookmarked){
            a->loop_exit_file=a->file;a->loop_exit_bookmarked=1;
        }
        if(!n||loop_raw(p,s,&a->file,pos,dst,n))return -1;
        if(l->fade&&pos>=blend_at){
            uint32_t at=pos-blend_at;
            if(loop_raw(p,s,&a->loop_head,l->start+at,head,n))return -1;
            for(uint32_t j=0;j<n;j++){
                uint16_t val=(uint16_t)mw_loop_mix(pcm(dst+2u*j),pcm(head+2u*j),at+j,l->fade);
                dst[2u*j]=(uint8_t)val;dst[2u*j+1u]=(uint8_t)(val>>8);
            }
        }
        dst+=2u*n;remaining-=n;pos+=n;
        if(pos==l->end){
            if(!a->loop_exit_bookmarked){a->loop_exit_file=a->file;a->loop_exit_bookmarked=1;}
            pos=l->start+l->fade;
            a->file=l->fade?a->loop_head:a->loop_bookmark;
            a->loop_head=a->loop_bookmark;
            /* If a tiny streamed loop repeats inside this sector, reuse the
               already generated full period instead of repeatedly reading
               the same USB sectors. Cursor remains at the seam checkpoint. */
            if(cycle){
                uint32_t period=(uint32_t)(dst-cycle)/2u;
                while(remaining){
                    uint32_t n=remaining<period?remaining:period;
                    memcpy(dst,cycle,2u*n);dst+=2u*n;remaining-=n;
                    pos=l->start+l->fade+(n==period?0u:n);
                }
            }else cycle=dst;
        }
    }
    a->loop_write_pos=pos;return 0;
}
/* Only foreground owns blocks and file cursors. NOTE OFF publishes a
   cut; the IRQ never reads the obsolete bytes at/after it until the
   producer has discarded them. A partial block keeps its valid prefix. */
static void loop_commit_exit(pv_player *p,pv_voice *a,const pv_sample *s){
    if(!a->loop_release||a->loop_tail)return;
    uint32_t cut=a->loop_cut,prod=a->produced;
    /* The cut can be nearly 4 GiB ahead in an enormous WAV. Do not
       mistake a wrapped distance from the oldest ring block for a nearby
       cut. The IRQ's logical position is authoritative once streaming. */
    if(a->loop_streaming&&!a->loop_exiting&&cut-a->loop_read>PV_BLOCKS*PV_SECTOR)return;
    if(cut-a->released>prod-a->released)return; /* still ahead of writer */
    a->produced=cut;BARRIER();
    uint32_t first=cut+((0u-cut)&(PV_SECTOR-1u));
    for(uint32_t off=first;prod-off&&prod-off<=PV_BLOCKS*PV_SECTOR;off+=PV_SECTOR)
        release_block(p,a,(off/PV_SECTOR)&(PV_BLOCKS-1u));
    /* The loop may already have wrapped many times. The checkpoint keeps
       the release seek local, including on fragmented FAT chains. */
    if(a->loop_exit_bookmarked)a->file=a->loop_exit_file;
    a->loop_write_pos=s->loop.end-s->loop.fade;
    a->loop_done=a->loop_write_pos==s->samples;
    BARRIER();a->loop_tail=1;
}
int pv_service(pv_player *p){
    unsigned pick=p->capacity,live=0;uint32_t best=0,rate=0,chosen_gen=0;unsigned urgent=0,pick_staged=0;
    /* Reclaim only fully consumed blocks. Old generations are inaccessible
       to the IRQ even if a note interrupts this foreground cleanup. */
    for(unsigned i=0;i<p->capacity;i++){
        pv_voice *a=&p->voice[i];
        if(!a->active){if(a->epoch)release_all(p,a);continue;}
        uint32_t gen=a->generation;const pv_sample *s=sample_of(p,a);
        if(a->loop_mode==2u){if(a->epoch)release_all(p,a);continue;}
        if(a->epoch!=gen){
            release_all(p,a);
            if(source_open(p,s,&a->file))return -1;
            a->file.cache=&a->fat;a->offset=body_start(s);
            a->produced=a->released=0;
            a->consumed=s->data_offset+2u*s->cached-a->offset;
            if(a->loop_mode==1u){
                a->loop_write_pos=a->loop_prefix;a->loop_bookmarked=a->loop_exit_bookmarked=0;a->consumed=0;
                a->loop_tail=a->loop_done=0;
            }
            BARRIER();a->epoch=gen;
        }
        if(a->generation!=gen||!a->active)continue;
        if(a->loop_mode==1u){
            /* Unsigned byte difference remains bounded by the ring capacity,
               including wrap at 4 GiB of logical stream output. */
            loop_commit_exit(p,a,s);
            uint32_t end=a->consumed;
            while(end-a->released>=PV_SECTOR){release_block(p,a,(a->released/PV_SECTOR)&(PV_BLOCKS-1u));a->released+=PV_SECTOR;}
        }else{
            uint32_t end=a->consumed/PV_SECTOR;
            while(a->released<end){release_block(p,a,a->released&(PV_BLOCKS-1u));a->released++;}
        }
        if(!all_read(a,s))live++;
    }
    if(!live)return 0;
    unsigned quota=p->sector_count/live;
    if(quota>PV_BLOCKS)quota=PV_BLOCKS;
    if(!quota)quota=1;
    for(unsigned j=0;j<p->capacity;j++){
        unsigned i=(p->next+j)%p->capacity;pv_voice *a=&p->voice[i];
        if(!a->active)continue;
        uint32_t gen=a->generation;const pv_sample *s=sample_of(p,a);
        if(a->epoch!=gen||all_read(a,s))continue;
        uint32_t blocks=a->loop_mode==1u?(a->produced-a->released)/PV_SECTOR:
            (a->produced/PV_SECTOR+!!(a->produced&(PV_SECTOR-1u)))-a->released;
        unsigned partial=a->loop_mode==1u&&(a->produced&(PV_SECTOR-1u));
        if(!partial&&(blocks>=quota||!p->free_count))continue;
        uint32_t fill=available(a,s),r=a->step;
        unsigned staged=a->active==3u,need=!staged&&fill<PV_PAGE;
        if(pick==p->capacity||(need&&pick_staged)||(!(urgent&&staged)&&fill*(rate>>4)<best*(r>>4))){
            pick=i;best=fill;rate=r;chosen_gen=gen;urgent=need;pick_staged=staged;
        }
    }
    if(pick==p->capacity)return 0;
    pv_voice *a=&p->voice[pick];p->next=(pick+1u)%p->capacity;
    if(!a->active||a->generation!=chosen_gen||a->epoch!=chosen_gen)return 0;
    const pv_sample *s=sample_of(p,a);
    unsigned looping=a->loop_mode==1u;
    if(looping)loop_commit_exit(p,a,s);
    if(looping&&a->sync_units&&!a->loop_tail&&s->loop.end>s->cached){
        /* A synced clip can start far from the WAV attack. Advance the
           checked FAT cursor in small batches so other voices still refill. */
        if(!a->loop_bookmarked&&a->loop_write_pos>=s->loop.start){
            int rc=mf_seek_step(&a->file,s->data_offset+2u*s->loop.start,4);
            if(rc)return rc;
            if(a->generation!=chosen_gen||!a->active)return 0;
            a->loop_bookmark=a->loop_head=a->file;a->loop_bookmarked=1;
        }
        if(a->loop_write_pos>=s->cached){
            int rc=mf_seek_step(&a->file,s->data_offset+2u*a->loop_write_pos,4);
            if(rc)return rc;
        }
    }
    uint32_t prod=a->produced,off=a->offset,total=body_size(s);
    if(a->generation!=chosen_gen||(!looping&&prod>=total)||(looping&&a->loop_done))return 0;
    unsigned slot=(prod/PV_SECTOR)&(PV_BLOCKS-1u),at=looping?prod&(PV_SECTOR-1u):0;
    uint32_t n=PV_SECTOR-at;
    if(looping){
        if(a->loop_tail){
            uint32_t left=2u*(s->samples-a->loop_write_pos);if(n>left)n=left;
        }else if(a->loop_release&&a->loop_cut-prod<n)n=a->loop_cut-prod;
    }else if(n>total-prod)n=total-prod;
    if(!n)return 0;
    unsigned id=a->blocks[slot];
    if(at){if(id==PV_NO_BLOCK)return -1;}
    else{
        if(id!=PV_NO_BLOCK||!p->free_count)return 0;
        id=p->free_ids[--p->free_count];a->blocks[slot]=(uint16_t)id;
    }
    uint8_t *dst=block_ptr(p,id)+at;
    if(looping){
        if(a->loop_tail){
            if(loop_raw(p,s,&a->file,a->loop_write_pos,dst,n/2u))return -1;
            a->loop_write_pos+=n/2u;
        }else if(loop_fill(p,a,s,dst,n/2u))return -1;
    }else if(mf_read_at(&a->file,off,dst,n))return -1;
    /* A retrigger can interrupt USB reads; old generations stay invisible. */
    if(a->generation!=chosen_gen||!a->active)return 0;
    if(!looping)a->offset=off+n;
    BARRIER();a->produced=prod+n;
    if(looping&&a->loop_tail&&a->loop_write_pos==s->samples)a->loop_done=1;
    return (int)n;
}

static const uint8_t *span(const pv_player *p,const pv_voice *a,const pv_sample *s,uint32_t i,uint32_t *count){
    if(i<s->cached){*count=s->cached-i;return (const uint8_t *)p->memory+s->attack_offset+2u*i;}
    uint32_t off=s->data_offset+2u*i-body_start(s);
    if(a->epoch!=a->generation||off<a->consumed||off+2u>a->produced)return 0;
    unsigned id=a->blocks[(off/PV_SECTOR)&(PV_BLOCKS-1u)];
    if(id==PV_NO_BLOCK)return 0;
    uint32_t n=PV_SECTOR-(off&(PV_SECTOR-1u));
    if(n>a->produced-off)n=a->produced-off;
    *count=n/2u;BARRIER();return block_ptr(p,id)+(off&(PV_SECTOR-1u));
}
typedef struct {const uint8_t *ptr;uint32_t first,end;} pv_cursor;
static inline int peek(const pv_player *p,const pv_voice *a,const pv_sample *s,
                       pv_cursor *c,uint32_t i,int16_t *out){
    if(i<c->first||i>=c->end){
        uint32_t n;const uint8_t *q=span(p,a,s,i,&n);
        if(!q)return 0;
        c->ptr=q;c->first=i;c->end=i+n;
    }
    *out=pcm(c->ptr+2u*(i-c->first));return 1;
}
static uint32_t loop_advance(const mw_loop *l,uint32_t pos,uint32_t n){
    pos+=n;
    if(pos>=l->end){
        uint32_t base=l->start+l->fade,len=l->end-base;
        pos=base+(pos-l->end)%len;
    }
    return pos;
}
static int loop_ring_peek(const pv_player *p,const pv_voice *a,uint32_t off,int32_t *val){
    if(a->epoch!=a->generation||off-a->consumed>=a->produced-a->consumed)return 0;
    if(a->loop_release&&!a->loop_tail&&off-a->consumed>=a->loop_cut-a->consumed)return 0;
    unsigned id=a->blocks[(off/PV_SECTOR)&(PV_BLOCKS-1u)];
    if(id==PV_NO_BLOCK)return 0;
    BARRIER();*val=pcm(block_ptr(p,id)+(off&(PV_SECTOR-1u)));return 1;
}
static int loop_peek(const pv_player *p,const pv_voice *a,const pv_sample *s,uint32_t pos,uint32_t logical,unsigned streaming,unsigned exiting,unsigned next,int32_t *val){
    uint32_t current=streaming?logical:2u*(pos-a->loop_prefix);
    unsigned raw=exiting||(a->loop_release&&a->loop_cut-current<=2u*next);
    if(raw){
        uint32_t source=exiting?pos+next:s->loop.end-s->loop.fade+next-(a->loop_cut-current)/2u;
        if(source>=s->samples){ /* finite interpolation holds final sample */
            if(!next)return 0;
            return loop_peek(p,a,s,pos,logical,streaming,exiting,0,val);
        }
        if(a->loop_mode==2u){*val=pcm((const uint8_t *)p->memory+s->attack_offset+2u*source);return 1;}
    }
    if(a->loop_mode==2u){
        const uint8_t *raw_pcm=(const uint8_t *)p->memory+s->attack_offset;
        pos=loop_advance(&s->loop,pos,next);*val=pcm(raw_pcm+2u*pos);
        if(s->loop.fade&&pos>=s->loop.end-s->loop.fade){
            uint32_t k=pos-(s->loop.end-s->loop.fade);
            *val=mw_loop_mix(*val,pcm(raw_pcm+2u*(s->loop.start+k)),k,s->loop.fade);
        }
        return 1;
    }
    if(!streaming&&pos+next<a->loop_prefix){
        *val=pcm((const uint8_t *)p->memory+s->attack_offset+2u*(pos+next));return 1;
    }
    return loop_ring_peek(p,a,current+2u*next,val);
}
static void render_loop(pv_player *p,pv_voice *a,const pv_sample *s,pv_track *t,int32_t *mix,uint32_t start,uint32_t frames,unsigned stereo,int32_t l,int32_t r){
    uint32_t pos=a->pos,frac=a->frac,logical=a->loop_read;
    unsigned streaming=a->loop_streaming,exiting=a->loop_exiting;
    for(uint32_t j=start;j<frames;j++){
        uint32_t current=streaming?logical:2u*(pos-a->loop_prefix);
        if(a->loop_release&&!exiting&&current==a->loop_cut){exiting=1;pos=s->loop.end-s->loop.fade;}
        if(exiting&&pos>=s->samples){a->active=0;break;}
        int32_t val,y;
        if(!loop_peek(p,a,s,pos,logical,streaming,exiting,0,&val)){t->underruns+=frames-j;if(a->sync_units)stop(a);break;}
        if(frac){
            if(!loop_peek(p,a,s,pos,logical,streaming,exiting,1,&y)){t->underruns+=frames-j;if(a->sync_units)stop(a);break;}
            val+=(y-val)*(int32_t)(frac>>1)/32768;
        }
        if(!stereo)mix[j]+=l==128?val:val*l/128;else{mix[2*j]+=val*l/128;mix[2*j+1]+=val*r/128;}
        uint32_t f=frac+a->step;
        if(a->sync_units){
            /* Avoid overflow for long meters (up to 1024 sixteenths). */
            if(a->sync_err>=a->sync_den-a->sync_rem){a->sync_err-=a->sync_den-a->sync_rem;f++;}
            else a->sync_err+=a->sync_rem;
        }
        uint32_t n=f>>16;frac=f&65535u;
        if(streaming)logical+=2u*n;
        else if(pos+n>=a->loop_prefix){streaming=1;logical=current+2u*n;}
        if(exiting)pos+=n;
        else if(a->loop_release&&a->loop_cut-current<=2u*n){
            exiting=1;pos=s->loop.end-s->loop.fade+n-(a->loop_cut-current)/2u;
        }else pos=loop_advance(&s->loop,pos,n);
    }
    a->pos=pos;a->frac=frac;a->loop_read=logical;a->loop_streaming=(uint8_t)streaming;a->loop_exiting=(uint8_t)exiting;
    if(exiting&&pos>=s->samples)a->active=0;
    if(a->loop_mode==1u&&streaming&&a->epoch==a->generation){
        uint32_t n=logical-a->consumed,available=a->produced-a->consumed;
        if(a->loop_release&&!a->loop_tail&&available>a->loop_cut-a->consumed)available=a->loop_cut-a->consumed;
        a->consumed+=n<available?n:available;
    }
    if(a->active&&!all_read(a,s)){uint32_t fill=available(a,s);if(fill<t->min_buffered)t->min_buffered=fill;}
}
static unsigned collect_mix(pv_player *p,int32_t *mix,uint32_t frames,unsigned stereo,const uint8_t *slots,unsigned slots_count){
    unsigned stride=stereo?2u:1u;
    for(uint32_t j=0;j<frames*stride;j++)mix[j]=0;
    if(!p)return 1;
    unsigned count=0;
    unsigned limit=slots?slots_count:p->capacity;
    for(unsigned i=0;i<limit;i++){
        pv_voice *a=&p->voice[slots?slots[i]:i];if(!a->active||a->active==3u)continue;
        const pv_sample *s=sample_of(p,a);pv_track *t=&p->track[a->track];
        uint32_t start=a->delay<frames?a->delay:frames;
        a->delay-=start;
        if(start==frames)continue;
        if(a->active==2u){
            if(!onset_ready(a,s))continue;
            a->active=1;
        }
        count++;
        uint32_t pos=a->pos,frac=a->frac;
        int32_t l=128,r=128;
        if(stereo==1u){
            int32_t vol=(100-t->attenuation)*128/100;
            l=t->pan>0?vol*(100-t->pan)/100:vol;
            r=t->pan<0?vol*(100+t->pan)/100:vol;
        }
        if(stereo&&t->notes){
            const pv_note_params *np=&t->notes[a->note&127u];
            if(np->attenuation){l=l*(100-np->attenuation)/100;r=r*(100-np->attenuation)/100;}
            if(np->pan>0)l=l*(100-np->pan)/100;
            if(np->pan<0)r=r*(100+np->pan)/100;
        }
        if(a->velocity!=127u){l=l*a->velocity/127;r=r*a->velocity/127;}
        if(a->loop_mode){render_loop(p,a,s,t,mix,start,frames,stereo,l,r);continue;}
        /* Original 44.1 kHz pitch: mix contiguous PCM spans instead of
           performing per-frame cache lookups and phase calculations. */
        if(a->step==65536u&&!frac){
            uint32_t j=start;
            while(j<frames&&pos<s->samples){
                uint32_t n;const uint8_t *q=span(p,a,s,pos,&n);
                if(!q){t->underruns+=frames-j;break;}
                if(n>frames-j)n=frames-j;
                if(!stereo){if(l==128){for(uint32_t k=0;k<n;k++)mix[j+k]+=pcm(q+2u*k);}else for(uint32_t k=0;k<n;k++)mix[j+k]+=pcm(q+2u*k)*l/128;}
                else if(l==128&&r==128){
                    for(uint32_t k=0;k<n;k++){int32_t x=pcm(q+2u*k);mix[2*(j+k)]+=x;mix[2*(j+k)+1]+=x;}
                }else{
                    for(uint32_t k=0;k<n;k++){int32_t x=pcm(q+2u*k);mix[2*(j+k)]+=x*l/128;mix[2*(j+k)+1]+=x*r/128;}
                }
                pos+=n;j+=n;
            }
        }else{
          pv_cursor cursor={0};
          for(uint32_t j=start;j<frames;j++){
            if(pos>=s->samples)break;
            int16_t x,y;
            if(!peek(p,a,s,&cursor,pos,&x)){t->underruns+=frames-j;break;}
            int32_t val=x;
            if(frac&&pos+1u<s->samples){
                if(!peek(p,a,s,&cursor,pos+1u,&y)){t->underruns+=frames-j;break;}
                val+=((int32_t)y-x)*(int32_t)(frac>>1)/32768;
            }
            if(!stereo)mix[j]+=l==128?val:val*l/128;
            else{mix[2*j]+=val*l/128;mix[2*j+1]+=val*r/128;}
            uint32_t f=frac+a->step;pos+=f>>16;frac=f&65535u;
          }
        }
        if(pos>=s->cached&&a->epoch==a->generation){
            uint32_t c=s->data_offset+2u*(pos>s->samples?s->samples:pos)-body_start(s);
            if(c>a->produced)c=a->produced;
            if(c>a->consumed)a->consumed=c;
        }
        a->pos=pos;a->frac=frac;
        if(pos>=s->samples)a->active=0;
        if(a->active&&!all_read(a,s)){uint32_t fill=available(a,s);if(fill<t->min_buffered)t->min_buffered=fill;}
    }
    return count?count:1u;
}
/* Clock phase is measured in exact BPM*4 units per output frame.
   No accumulated rounded beat lengths; a tick occurs on the first sample
   at or after its rational boundary. All divisions share the same downbeat. */
static unsigned clock_rate(const pv_player *p){return 4u*(p->bpm?p->bpm:120u);}
static void sync_refresh(pv_player *p){
    unsigned bpm=p->bpm?p->bpm:120u;
    if(p->clock_bpm==bpm)return;
    p->clock_bpm=(uint8_t)bpm;
    for(unsigned i=0;i<p->capacity;i++){
        pv_voice *a=&p->voice[i];if(!a->active||!a->sync_units||a->sync_bpm==bpm)continue;
        uint32_t step,rem,den;
        if(!sync_rate(a->source,a->sync_units,bpm,&step,&rem,&den)){
            if(a->active==3u&&a->note<256u)cancel_pending(p,a->track,a->note,0);
            else stop(a);
            p->rejected++;p->sync_rejects++;continue;
        }
        a->step=step;a->sync_rem=rem;a->sync_bpm=(uint8_t)bpm;
    }
}
static void grid_dispatch(pv_player *p){
    if(!p->clock_edge)return;
    for(unsigned i=0;i<p->pending_count;){
        pv_pending_note q=p->pending[i];
        unsigned div=pv_meter_division(p,p->track[q.track].quantize);
        if(!div||!(p->mask&(1u<<q.track))){
            cancel_pending(p,q.track,q.note,0);continue;
        }
        if(p->clock_tick%div){i++;continue;}
        int v=staged_voice(p,q.track,q.note);
        if(v<0)v=prepare_note(p,q.track,q.note&127u,q.note>>7,q.gate,1,1);
        if(v<0){pending_remove(p,i);p->quant_drops++;continue;}
        pv_voice *a=&p->voice[v];
        if(!onset_ready(a,a->source)){p->quant_waits++;i++;continue;}
        pending_remove(p,i);activate_voice(p,a,1);
    }
}
/* 96 PPQN modulo 2^32, with an exact integer subdivision of the rational
 * sample clock. A take is far shorter than the signed comparison half-range. */
uint32_t pv_clock_time(const pv_player *p){return p->clock_steps*SQ_PHASES+p->clock_phase/(PV_GRID_DEN/SQ_PHASES);}
static uint32_t clock_slice(pv_player *p,uint32_t frames){
    if(!p||!frames)return frames;
    sync_refresh(p);
    sq_transport *q=p->sequence;
    unsigned seq=q&&(q->running||q->armed||q->timed);
    if(!p->pending_count&&!seq&&!p->metro_enabled&&!p->motion_grid)return frames;
    uint32_t now=pv_clock_time(p);
    if(q&&q->timed){
        int32_t left=(int32_t)(q->deadline-now);
        q->timed_due=(uint8_t)(left<=0);
        /* At an edge, stage a launch after this edge or at the following
           edge. Earlier steps retain their own lookahead. */
        q->timed_prep=(uint8_t)(left>0&&left<=(int32_t)SQ_PHASES);
        if(q->timed_due&&q->timed_stop){pv_seq_stop(p);seq=0;}
    }
    if(seq&&(p->clock_edge||(q->armed&&!q->division&&!q->chain&&(!q->timed||q->timed_due)))){
        uint32_t serial=q->launch_serial;
        if(q->scene)sq_scene_tick(q,p->clock_tick,p->clock_edge,sequence_emit,p);
        else sq_tick(q,p->clock_tick,sequence_emit,p);
        if(serial!=q->launch_serial)q->launch_time=now;
    }
    if(seq){
        unsigned phase;
        while((phase=sq_next_phase(q))<SQ_PHASES&&p->clock_phase>=PV_GRID_DEN*phase/SQ_PHASES)
            sq_phase(q,phase,sequence_emit,p);
    }
    if(p->motion_tick&&(seq||p->motion_grid))p->motion_tick(p,now);
    grid_dispatch(p);
    if(p->metro_enabled&&p->clock_edge&&p->clock_tick%pv_beat(p)==0){
        p->metro_left=384;p->metro_accent=(uint8_t)(p->clock_tick%pv_bar(p)==0);
    }
    if(!p->pending_count&&!seq&&!p->metro_enabled&&!p->motion_grid)return frames;
    unsigned rate=clock_rate(p);
    uint32_t n=(PV_GRID_DEN-p->clock_phase+rate-1u)/rate;
    if(seq){
        unsigned phase=sq_next_phase(q);
        if(q->timed){
            int32_t left=(int32_t)(q->deadline-now);
            unsigned phase_now=p->clock_phase/(PV_GRID_DEN/SQ_PHASES);
            if(left>0&&left<(int32_t)(SQ_PHASES-phase_now)&&phase_now+(unsigned)left<phase)phase=phase_now+(unsigned)left;
        }
        if(phase<SQ_PHASES){
            uint32_t boundary=PV_GRID_DEN*phase/SQ_PHASES;
            if(boundary>p->clock_phase){uint32_t sub=(boundary-p->clock_phase+rate-1u)/rate;if(sub<n)n=sub;}
        }
    }
    if(p->motion_grid){
        int32_t left=(int32_t)(p->motion_deadline-now);
        unsigned phase=p->clock_phase/(PV_GRID_DEN/SQ_PHASES);
        /* Sparse holds need no subdivisions until the next required edge.
           A live ramp requests the very next tick. Never round to block
           boundaries; retain the same integer sample-clock edge. */
        if(left>0&&left<(int32_t)(SQ_PHASES-phase)){
            uint32_t boundary=PV_GRID_DEN*(phase+(unsigned)left)/SQ_PHASES;
            uint32_t sub=(boundary-p->clock_phase+rate-1u)/rate;if(sub<n)n=sub;
        }
    }
    return n<frames?n:frames;
}
static void clock_advance(pv_player *p,uint32_t frames){
    if(!p||!frames)return;
    unsigned rate=clock_rate(p),edge=0;
    uint32_t phase=p->clock_phase;
    /* Normal DMA halves are only 128 frames. Bound the arithmetic even
       for larger native calls without adding a 64-bit multiply per IRQ. */
    while(frames){
        unsigned n=frames>1000000u?1000000u:frames;frames-=n;
        phase+=n*rate;edge=0;
        while(phase>=PV_GRID_DEN){phase-=PV_GRID_DEN;p->clock_steps++;if(++p->clock_tick>=(p->clock_cycle?p->clock_cycle:128u))p->clock_tick=0;edge=1;}
    }
    p->clock_phase=phase;p->clock_edge=(uint8_t)(edge&&phase<rate);
}
void pv_render(pv_player *p,int16_t *out,int32_t *mix,uint32_t frames){
    while(frames){
        uint32_t n=clock_slice(p,frames);
        int32_t count=(int32_t)collect_mix(p,mix,n,0,0,0);
        for(uint32_t j=0;j<n;j++)out[2u*j]=out[2u*j+1u]=(int16_t)(mix[j]/count);
        clock_advance(p,n);out+=2u*n;mix+=n;frames-=n;
    }
}
static uint32_t render_bus_block(pv_player *p,int32_t *out,int32_t *mix,uint32_t frames,
                       unsigned mode,unsigned gain){
    int32_t count=(int32_t)collect_mix(p,mix,frames,0,0,0);
    int32_t g=(int32_t)(gain>128u?128u:gain);
    if(mode==PV_MIX_AVG){
        /* Preserve the previous PCM16 average and codec scale exactly.
           Average is already bounded; no limiter or clipping is needed. */
        for(uint32_t j=0;j<frames;j++)out[2u*j]=out[2u*j+1u]=(mix[j]/count)*g;
        return 0;
    }
    uint32_t clipped=0;
    /* 17 voices * 32768 * 128 fits int32. Retain normal 6 dB single-voice
       headroom, use the full signed 24-bit range for overlapping voices. */
    for(uint32_t j=0;j<frames;j++){
        int32_t x=mix[j]*g;
        if(x>8388607){x=8388607;clipped++;}
        else if(x< -8388608){x= -8388608;clipped++;}
        out[2u*j]=out[2u*j+1u]=x;
    }
    return clipped;
}


uint32_t pv_render_bus(pv_player *p,int32_t *out,int32_t *mix,uint32_t frames,unsigned mode,unsigned gain){
    uint32_t clipped=0;
    while(frames){
        uint32_t n=clock_slice(p,frames);clipped+=render_bus_block(p,out,mix,n,mode,gain);
        clock_advance(p,n);out+=2u*n;mix+=n;frames-=n;
    }
    return clipped;
}
/* Linked stereo peak control before physical MASTER. OFF is exact SUM,
   LITE protects peaks near full scale, FULL provides stronger headroom.
   A fast attack and gradual block release avoid voice-count gain changes.
   Final clamp remains mandatory for representable codec words. */
static uint32_t finish_stereo(pv_player *p,int32_t *out,uint32_t frames,pv_output *state,
                          unsigned limiter,unsigned mono,unsigned eq,unsigned gain){
    if(!p){*state=(pv_output){0};return 0;}
    uint32_t peak=0;
    if(eq||mono||limiter){
        for(uint32_t j=0;j<frames;j++){
            if(mono)out[2*j]=out[2*j+1]=(out[2*j]+out[2*j+1])/2;
            for(unsigned c=0;c<2;c++){
                int32_t x=out[2*j+c];
                if(eq){
                    state->low[c]+=(x-state->low[c])/64;
                    x=eq==1?x-state->low[c]:x+state->low[c]/2;
                    out[2*j+c]=x;
                }else state->low[c]=0;
                if(limiter){uint32_t a=(uint32_t)(x<0?-x:x);if(a>peak)peak=a;}
            }
        }
    }
    unsigned q=1024;
    if(limiter){
        unsigned threshold=limiter==PV_LIMIT_LITE?56000u:24000u;
        unsigned target=peak>threshold?threshold*1024u/peak:1024u;
        q=state->limiter_gain?state->limiter_gain:1024u;
        if(target<q)q=target;
        else if(target>q){unsigned d=(target-q)/32u;q+=d?d:1u;}
        if(!q)q=1;
    }
    state->limiter_gain=q;
    if(!eq){state->low[0]=state->low[1]=0;}
    int32_t g=(int32_t)(gain>128?128:gain);uint32_t clipped=0;
    for(uint32_t j=0;j<frames;j++){
        unsigned clip=0;
        for(unsigned c=0;c<2;c++){
            int32_t x=out[2*j+c];
            if(x>1048576)x=1048576;else if(x< -1048576)x=-1048576;
            if(q!=1024)x=x*(int32_t)q/1024;
            x*=g;
            if(x>8388607){x=8388607;clip=1;}
            else if(x< -8388608){x= -8388608;clip=1;}
            out[2*j+c]=x;
        }
        clipped+=clip;
    }
    return clipped;
}

static void render_fx_block(pv_player *p,int32_t *out,uint32_t frames,fx_state *fx,const fx_eq *equalizer){
    if(!p||frames>FX_FRAMES){collect_mix(p,out,frames,1,0,0);return;}
    unsigned enabled=0,delay_mask=0;
    for(unsigned t=0;t<PV_TRACKS;t++)if(p->mask&(1u<<t)){
        const fx_params *f=&p->track[t].fx;
        enabled|=fx_active(f);if(f->delay)delay_mask|=1u<<t;
    }
    fx_delay_partition(fx,delay_mask);
    if(!enabled){
        collect_mix(p,out,frames,1,0,0);
        if(fx->was_active){memset(fx->track,0,sizeof fx->track);memset(fx->right,0,sizeof fx->right);memset(fx->wet,0,sizeof fx->wet);fx->was_active=0;}
    }else{
        fx->was_active=1;
        /* Build ordered per-track lists once. Preserve the old accumulation
           order and skip prepared (not-yet-playing) voices. */
        uint8_t slots[PV_TRACKS][PV_MAX_VOICES],counts[PV_TRACKS]={0};
        for(unsigned i=0;i<p->capacity;i++)if(p->voice[i].active&&p->voice[i].active!=3u){
            unsigned t=p->voice[i].track;slots[t][counts[t]++]=(uint8_t)i;
        }
        memset(out,0,frames*2*sizeof *out);
        for(unsigned t=0;t<PV_TRACKS;t++){
            fx_track_state *st=&fx->track[t];
            if(!(p->mask&(1u<<t))){*st=(fx_track_state){0};fx->right[t]=(fx_track_state){0};fx->wet[t]=(fx_wet_state){0};continue;}
            pv_track *tr=&p->track[t];const fx_params *f=&tr->fx;
            int32_t vol=(100-tr->attenuation)*128/100,l=tr->pan>0?vol*(100-tr->pan)/100:vol,r=tr->pan<0?vol*(100+tr->pan)/100:vol;
            unsigned active=counts[t];
            if(active){
                if(tr->notes)collect_mix(p,fx->stereo,frames,2,slots[t],counts[t]);
                else collect_mix(p,fx->scratch,frames,0,slots[t],counts[t]);
                const fx_coeff *c=&fx->filter_coeff[t];
                if(f->type){
                    unsigned key=f->type|((unsigned)f->cutoff<<8)|((unsigned)f->resonance<<16);
                    if(fx->filter_key[t]!=key){fx->filter_coeff[t]=fx_coefficients(f);fx->filter_key[t]=key;}
                }
                unsigned process=f->drive||f->type||f->crush||f->down;
                if(!process){*st=(fx_track_state){0};fx->right[t]=(fx_track_state){0};}
                for(unsigned j=0;j<frames;j++){
                    if(tr->notes){
                        int32_t x=fx->stereo[2*j],y=fx->stereo[2*j+1];
                        if(process){x=fx_sample(st,f,c,x);y=fx_sample(&fx->right[t],f,c,y);}
                        fx->scratch[j]=(x+y)/2;out[2*j]+=x*l/128;out[2*j+1]+=y*r/128;
                    }else{
                        int32_t x=fx->scratch[j];if(process)x=fx_sample(st,f,c,x);
                        fx->scratch[j]=x;out[2*j]+=x*l/128;out[2*j+1]+=x*r/128;
                    }
                }
            }else {*st=(fx_track_state){0};fx->right[t]=(fx_track_state){0};}
            fx_track_returns(fx,t,f,fx->bpm?fx->bpm:120,out,active?fx->scratch:0,frames,l,r);
        }
    }
    fx_equalize(fx,equalizer,out,frames);
}

/* Short decaying, centered clicks bypass track FX and sample voices; the
 * output limiter and physical MASTER still affect them. No USB or allocation. */
static void metro_mix(pv_player *p,int32_t *out,uint32_t frames){
    if(!p||!p->metro_enabled||!p->metro_left)return;
    unsigned left=p->metro_left,level=p->metro_volume,mask=p->metro_accent?8u:16u;
    if(!p->metro_accent)level=(level+1u)/2u;
    for(unsigned j=0;j<frames&&left;j++,left--){
        int32_t x=(int32_t)((left*level*6u)>>2);if(left&mask)x=-x;
        out[2u*j]+=x;out[2u*j+1u]+=x;
    }
    p->metro_left=(uint16_t)left;
}
uint32_t pv_render_stereo(pv_player *p,int32_t *out,uint32_t frames,pv_output *state,unsigned limiter,unsigned mono,unsigned eq,unsigned gain){
    for(uint32_t at=0;at<frames;){
        uint32_t n=clock_slice(p,frames-at);collect_mix(p,out+2u*at,n,1,0,0);
        metro_mix(p,out+2u*at,n);clock_advance(p,n);at+=n;
    }
    return finish_stereo(p,out,frames,state,limiter,mono,eq,gain);
}
uint32_t pv_render_fx(pv_player *p,int32_t *out,uint32_t frames,pv_output *state,fx_state *fx,const fx_eq *equalizer,unsigned limiter,unsigned mono,unsigned eq,unsigned gain){
    for(uint32_t at=0;at<frames;){
        uint32_t n=clock_slice(p,frames-at);
        render_fx_block(p,out+2u*at,n,fx,equalizer);
        metro_mix(p,out+2u*at,n);clock_advance(p,n);at+=n;
    }
    return finish_stereo(p,out,frames,state,limiter,mono,eq,gain);
}
