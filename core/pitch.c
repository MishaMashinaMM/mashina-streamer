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
void pv_stop(pv_player *p){for(unsigned i=0;i<p->capacity;i++)stop(&p->voice[i]);}
void pv_stop_track(pv_player *p,unsigned t){
    for(unsigned i=0;i<p->capacity;i++)if(p->voice[i].active&&p->voice[i].track==t)stop(&p->voice[i]);
}
unsigned pv_active(const pv_player *p){unsigned n=0;for(unsigned i=0;i<p->capacity;i++)n+=!!p->voice[i].active;return n;}
unsigned pv_track_active(const pv_player *p,unsigned t){unsigned n=0;for(unsigned i=0;i<p->capacity;i++)if(p->voice[i].active&&p->voice[i].track==t)n++;return n;}
uint32_t pv_track_rate(const pv_player *p,unsigned t){
    if(t>=PV_TRACKS||!(p->mask&(1u<<t)))return 0;
    return p->track[t].rate;
}
static void note_on(pv_player *p,unsigned t,unsigned note,unsigned local,unsigned gate){
    unsigned identity=note|(local?128u:0u);
    pv_track *tr=&p->track[t];const pv_sample *s;
    int diff=0;
    if(tr->instrument){
        const pv_sample *records=p->memory->records+tr->record;
        int target=(int)note;
        if(tr->instrument<UINT32_MAX-PV_TRACKS)target+=tr->transpose;
        else diff=tr->transpose; /* MAP keeps pad mapping, transposes its WAV */
        if(target<0||target>127){p->rejected++;return;}
        unsigned lookup=(unsigned)target;
        unsigned lo=0,hi=tr->count;
        while(lo<hi){unsigned m=(lo+hi)/2u;if(records[m].note<lookup)lo=m+1u;else hi=m;}
        if(lo==tr->count||records[lo].note!=lookup){p->rejected++;return;}
        s=&records[lo];
    }else{s=&p->sample[tr->sample];diff=(int)note-(int)tr->root;}
    if(!tr->instrument){
        if(diff< -24||diff>24){p->rejected++;return;}
        diff+=tr->transpose;
    }
    const pv_note_params *np=tr->notes?&tr->notes[note]:0;
    unsigned flags=np?np->flags:0;
    if(np)diff+=np->transpose;
    unsigned group=flags>>1;
    if(group)for(unsigned i=0;i<p->capacity;i++){
        pv_voice *a=&p->voice[i];if(a->active&&a->track==t&&(a->note_flags>>1)==group)stop(a);
    }
    unsigned up=0,down=0;
    if(diff>24){diff-=12;up=1;}else if(diff< -24){diff+=12;down=1;}
    unsigned pick=p->capacity,idle=p->capacity,old=p->capacity;
    uint32_t oldest=0;
    for(unsigned i=0;i<p->capacity;i++){
        pv_voice *a=&p->voice[i];
        if(a->active){
            if(a->track==t&&a->note==identity){pick=i;break;}
            uint32_t age=p->age-a->age;
            if(old==p->capacity||age>oldest){old=i;oldest=age;}
        }else if(idle==p->capacity)idle=i;
    }
    if(pick==p->capacity){
        if(idle!=p->capacity)pick=idle;
        else if(old!=p->capacity){pick=old;p->steals++;}
        else return;
    }
    pv_voice *a=&p->voice[pick];
    stop(a);a->track=t;a->note=identity;a->source=s;a->pos=0;a->frac=0;
    a->step=(ratios[diff+24]<<up)>>(down+(s->rate==11025?2u:s->rate==22050?1u:0u));
    a->note_flags=(uint8_t)flags;
    a->loop_mode=0;a->loop_streaming=0;a->loop_read=0;
    a->loop_release=a->loop_tail=a->loop_done=a->loop_exiting=0;
    if((np?(flags&PV_NOTE_GATE):gate)&&mw_loop_valid(&s->loop,s->samples)){
        a->loop_mode=(s->loop.end<=s->cached&&(!s->loop.tail||s->samples<=s->cached))?2u:1u;
        a->loop_prefix=s->cached<s->loop.end-s->loop.fade?s->cached:s->loop.end-s->loop.fade;
        a->loop_streaming=!a->loop_prefix;
    }
    a->delay=(((uint32_t)tr->delay_ms+(np?np->delay_ms:0u))*44100u+500u)/1000u;
    /* Dense banks may have insufficient attack time for a full USB read.
       Wait for body headroom BEFORE emitting any audio, not mid-attack. */
    unsigned wait=a->loop_mode==1u?2u*a->loop_prefix<attack_min(s):
        !a->loop_mode&&tr->instrument&&s->cached<s->samples&&2u*s->cached<attack_min(s);
    if(wait)p->waits++;
    a->age=++p->age;tr->triggers++;BARRIER();a->active=wait?2u:1u;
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
void pv_event_mask(pv_player *p,unsigned e,unsigned gate_mask){
    unsigned type=e>>11,ch=(e>>7)&15u,note=e&127u;
    if(type==PV_ON){for(unsigned t=0;t<PV_TRACKS;t++)if((p->mask&(1u<<t))&&p->track[t].channel==ch)note_on(p,t,note,0,gate_mask&(1u<<t));}
    else if(type==PV_LOCAL_ON){if(ch<PV_TRACKS&&(p->mask&(1u<<ch)))note_on(p,ch,note,1,gate_mask&(1u<<ch));}
    else if(type==PV_LOCAL_OFF){
        if(ch<PV_TRACKS)for(unsigned i=0;i<p->capacity;i++){
            pv_voice *a=&p->voice[i];
            if(a->active&&a->track==ch&&a->note==(note|128u)&&(a->loop_mode||(p->track[ch].notes?(a->note_flags&PV_NOTE_GATE):(gate_mask&(1u<<ch)))))note_release(p,a);
        }
    }else if(type==PV_PANIC||type==PV_OFF){
        for(unsigned i=0;i<p->capacity;i++){
            pv_voice *a=&p->voice[i];
            if(a->active&&a->note<128u&&p->track[a->track].channel==ch&&(type==PV_PANIC||((a->loop_mode||(p->track[a->track].notes?(a->note_flags&PV_NOTE_GATE):(gate_mask&(1u<<a->track))))&&a->note==note))){if(type==PV_PANIC)stop(a);else note_release(p,a);}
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
    unsigned pick=p->capacity,live=0;uint32_t best=0,rate=0,chosen_gen=0;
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
        if(pick==p->capacity||fill*(rate>>4)<best*(r>>4)){pick=i;best=fill;rate=r;chosen_gen=gen;}
    }
    if(pick==p->capacity)return 0;
    pv_voice *a=&p->voice[pick];p->next=(pick+1u)%p->capacity;
    if(!a->active||a->generation!=chosen_gen||a->epoch!=chosen_gen)return 0;
    const pv_sample *s=sample_of(p,a);
    unsigned looping=a->loop_mode==1u;
    if(looping)loop_commit_exit(p,a,s);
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
        if(!loop_peek(p,a,s,pos,logical,streaming,exiting,0,&val)){t->underruns+=frames-j;break;}
        if(frac){
            if(!loop_peek(p,a,s,pos,logical,streaming,exiting,1,&y)){t->underruns+=frames-j;break;}
            val+=(y-val)*(int32_t)(frac>>1)/32768;
        }
        if(!stereo)mix[j]+=val;else{mix[2*j]+=val*l/128;mix[2*j+1]+=val*r/128;}
        uint32_t f=frac+a->step,n=f>>16;frac=f&65535u;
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
static unsigned collect_mix(pv_player *p,int32_t *mix,uint32_t frames,unsigned stereo,int only_track){
    unsigned stride=stereo?2u:1u;
    for(uint32_t j=0;j<frames*stride;j++)mix[j]=0;
    if(!p)return 1;
    unsigned count=0;
    for(unsigned i=0;i<p->capacity;i++){
        pv_voice *a=&p->voice[i];if(!a->active||(only_track>=0&&a->track!=(unsigned)only_track))continue;
        const pv_sample *s=sample_of(p,a);pv_track *t=&p->track[a->track];
        uint32_t start=a->delay<frames?a->delay:frames;
        a->delay-=start;
        if(start==frames)continue;
        if(a->active==2u){
            if(!all_read(a,s)&&available(a,s)<attack_min(s))continue;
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
        if(a->loop_mode){render_loop(p,a,s,t,mix,start,frames,stereo,l,r);continue;}
        /* Original 44.1 kHz pitch: mix contiguous PCM spans instead of
           performing per-frame cache lookups and phase calculations. */
        if(a->step==65536u&&!frac){
            uint32_t j=start;
            while(j<frames&&pos<s->samples){
                uint32_t n;const uint8_t *q=span(p,a,s,pos,&n);
                if(!q){t->underruns+=frames-j;break;}
                if(n>frames-j)n=frames-j;
                if(!stereo){for(uint32_t k=0;k<n;k++)mix[j+k]+=pcm(q+2u*k);}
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
            if(!stereo)mix[j]+=val;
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
void pv_render(pv_player *p,int16_t *out,int32_t *mix,uint32_t frames){
    int32_t count=(int32_t)collect_mix(p,mix,frames,0,-1);
    for(uint32_t j=0;j<frames;j++)out[2u*j]=out[2u*j+1u]=(int16_t)(mix[j]/count);
}
uint32_t pv_render_bus(pv_player *p,int32_t *out,int32_t *mix,uint32_t frames,
                       unsigned mode,unsigned gain){
    int32_t count=(int32_t)collect_mix(p,mix,frames,0,-1);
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
                uint32_t a=(uint32_t)(x<0?-x:x);if(a>peak)peak=a;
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

uint32_t pv_render_stereo(pv_player *p,int32_t *out,uint32_t frames,pv_output *state,unsigned limiter,unsigned mono,unsigned eq,unsigned gain){
    collect_mix(p,out,frames,1,-1);
    return finish_stereo(p,out,frames,state,limiter,mono,eq,gain);
}
uint32_t pv_render_fx(pv_player *p,int32_t *out,uint32_t frames,pv_output *state,fx_state *fx,const fx_eq *equalizer,unsigned limiter,unsigned mono,unsigned eq,unsigned gain){
    if(!p||frames>FX_FRAMES)return pv_render_stereo(p,out,frames,state,limiter,mono,eq,gain);
    unsigned enabled=0,delay_mask=0,voices=0;
    for(unsigned t=0;t<PV_TRACKS;t++)if(p->mask&(1u<<t)){
        const fx_params *f=&p->track[t].fx;
        enabled|=fx_active(f);if(f->delay)delay_mask|=1u<<t;
    }
    fx_delay_partition(fx,delay_mask);
    if(!enabled){
        collect_mix(p,out,frames,1,-1);
        if(fx->was_active){memset(fx->track,0,sizeof fx->track);memset(fx->right,0,sizeof fx->right);memset(fx->wet,0,sizeof fx->wet);fx->was_active=0;}
    }else{
        fx->was_active=1;
        for(unsigned i=0;i<p->capacity;i++)if(p->voice[i].active)voices|=1u<<p->voice[i].track;
        memset(out,0,frames*2*sizeof *out);
        for(unsigned t=0;t<PV_TRACKS;t++){
            fx_track_state *st=&fx->track[t];
            if(!(p->mask&(1u<<t))){*st=(fx_track_state){0};fx->right[t]=(fx_track_state){0};fx->wet[t]=(fx_wet_state){0};continue;}
            pv_track *tr=&p->track[t];const fx_params *f=&tr->fx;
            int32_t vol=(100-tr->attenuation)*128/100,l=tr->pan>0?vol*(100-tr->pan)/100:vol,r=tr->pan<0?vol*(100+tr->pan)/100:vol;
            unsigned active=voices&(1u<<t);
            if(active){
                if(tr->notes)collect_mix(p,fx->stereo,frames,2,(int)t);
                else collect_mix(p,fx->scratch,frames,0,(int)t);
                fx_coeff c={0};if(f->type)c=fx_coefficients(f);
                unsigned process=f->drive||f->type||f->crush||f->down;
                if(!process){*st=(fx_track_state){0};fx->right[t]=(fx_track_state){0};}
                for(unsigned j=0;j<frames;j++){
                    if(tr->notes){
                        int32_t x=fx->stereo[2*j],y=fx->stereo[2*j+1];
                        if(process){x=fx_sample(st,f,&c,x);y=fx_sample(&fx->right[t],f,&c,y);}
                        fx->scratch[j]=(x+y)/2;out[2*j]+=x*l/128;out[2*j+1]+=y*r/128;
                    }else{
                        int32_t x=fx->scratch[j];if(process)x=fx_sample(st,f,&c,x);
                        fx->scratch[j]=x;out[2*j]+=x*l/128;out[2*j+1]+=x*r/128;
                    }
                }
            }else {*st=(fx_track_state){0};fx->right[t]=(fx_track_state){0};}
            fx_track_returns(fx,t,f,fx->bpm?fx->bpm:120,out,active?fx->scratch:0,frames,l,r);
        }
    }
    fx_equalize(fx,equalizer,out,frames);
    return finish_stereo(p,out,frames,state,limiter,mono,eq,gain);
}
