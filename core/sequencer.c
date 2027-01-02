/* SPDX-License-Identifier: GPL-3.0-only */
#include "sequencer.h"
#include "macros.h"
#include <string.h>
_Static_assert(SQ_POOL_EVENTS<UINT16_MAX,"event indices");
static int valid(unsigned p,unsigned t,unsigned s,unsigned n){return p<SQ_STORAGE_PATTERNS&&t<SQ_TRACKS&&s<SQ_STEPS&&n<SQ_AUTO_FIRST+SQ_AUTO_TARGETS;}
_Static_assert(SQ_AUTO_TARGETS==CT_PAN+1u,"automation target IDs");
int sq_event_valid(unsigned n,unsigned v,unsigned d,unsigned phase){
    if(sq_is_auto(n))return ((v<=cc_specs[n-SQ_AUTO_FIRST].max&&(d==1u||d==2u))||(v==SQ_AUTO_RELEASE&&d==1u))&&!phase;
    return n<128u&&v&&v<=127u&&d&&d<=SQ_STEPS&&phase<SQ_PHASES;
}
void sq_auto_relink(sq_bank *b,unsigned p,unsigned t){
    uint16_t prev[SQ_AUTO_TARGETS]={0};uint8_t step[SQ_AUTO_TARGETS];
    for(unsigned s=0;s<b->length[p][t];s++)for(unsigned i=b->head[p][t][s];i;i=b->event[i-1u].next){
        sq_note *a=&b->event[i-1u];if(!sq_is_auto(a->note))continue;unsigned id=a->note-SQ_AUTO_FIRST;
        a->duration&=SQ_AUTO_LINEAR;a->phase=0;
        if(prev[id]){sq_note *old=&b->event[prev[id]-1u];if((old->duration&SQ_AUTO_LINEAR)&&a->velocity!=SQ_AUTO_RELEASE){old->duration|=(uint8_t)(s-step[id]);old->phase=a->velocity;}}
        prev[id]=(uint16_t)i;step[id]=(uint8_t)s;
    }
}
void sq_init(sq_bank *b){
    memset(b,0,sizeof *b);b->free=1;
    for(unsigned i=0;i<SQ_POOL_EVENTS-1u;i++)b->event[i].next=(uint16_t)(i+2u);
    for(unsigned p=0;p<SQ_STORAGE_PATTERNS;p++)for(unsigned t=0;t<SQ_TRACKS;t++)b->length[p][t]=16;
}
static uint16_t *find(sq_bank *b,unsigned p,unsigned t,unsigned s,unsigned n){
    uint16_t *at=&b->head[p][t][s];
    while(*at&&b->event[*at-1u].note<n)at=&b->event[*at-1u].next;
    return at;
}
static sq_note *auto_at(sq_bank *b,unsigned p,unsigned t,unsigned s,unsigned n){
    unsigned i=*find(b,p,t,s,n);
    return i&&b->event[i-1u].note==n?&b->event[i-1u]:0;
}
static void auto_link(sq_note *a,unsigned at,const sq_note *next,unsigned then){
    if(!a)return;
    a->duration&=SQ_AUTO_LINEAR;a->phase=0;
    if(next&&(a->duration&SQ_AUTO_LINEAR)&&next->velocity!=SQ_AUTO_RELEASE){
        a->duration|=(uint8_t)(then-at);a->phase=next->velocity;
    }
}
/* Only the point edited and its immediate predecessor can have changed
 * ramp endpoints. Do not relink all 26 parameter lanes under IRQ exclusion. */
static void auto_relink_edit(sq_bank *b,unsigned p,unsigned t,unsigned s,unsigned n){
    unsigned len=b->length[p][t];if(s>=len)return;
    sq_note *cur=auto_at(b,p,t,s,n),*prev=0,*next=0;
    unsigned before=s,after=s+1u;
    while(before){prev=auto_at(b,p,t,--before,n);if(prev)break;}
    for(;after<len;after++){next=auto_at(b,p,t,after,n);if(next)break;}
    auto_link(cur,s,next,after);auto_link(prev,before,cur?cur:next,cur?s:after);
}
int sq_put_timed(sq_bank *b,unsigned p,unsigned t,unsigned s,unsigned n,unsigned v,unsigned d,unsigned phase){
    if(!valid(p,t,s,n)||!sq_event_valid(n,v,d,phase))return -1;
    unsigned au=sq_is_auto(n);if(au)d=d==2u?SQ_AUTO_LINEAR:0;
    uint16_t *at=find(b,p,t,s,n);
    if(*at&&b->event[*at-1u].note==n){sq_note *a=&b->event[*at-1u];a->velocity=(uint8_t)v;a->duration=(uint8_t)d;a->phase=(uint8_t)phase;if(au)auto_relink_edit(b,p,t,s,n);return 1;}
    if(!b->free||(p<SQ_PATTERNS&&b->used[p]>=SQ_EVENTS))return 0;
    uint16_t index=b->free;sq_note *a=&b->event[index-1u];b->free=a->next;
    *a=(sq_note){*at,(uint8_t)n,(uint8_t)v,(uint8_t)d,(uint8_t)phase};*at=index;b->count++;b->used[p]++;if(au)auto_relink_edit(b,p,t,s,n);return 1;
}
int sq_put(sq_bank *b,unsigned p,unsigned t,unsigned s,unsigned n,unsigned v,unsigned d){
    if(n>=128u)return -1;
    const sq_note *old=sq_get(b,p,t,s,n);
    return sq_put_timed(b,p,t,s,n,v,d,old?old->phase:0u);
}
int sq_remove(sq_bank *b,unsigned p,unsigned t,unsigned s,unsigned n){
    if(!valid(p,t,s,n))return -1;
    uint16_t *at=find(b,p,t,s,n);
    if(!*at||b->event[*at-1u].note!=n)return 0;
    uint16_t index=*at;sq_note *a=&b->event[index-1u];*at=a->next;a->next=b->free;b->free=index;b->count--;b->used[p]--;if(sq_is_auto(n))auto_relink_edit(b,p,t,s,n);return 1;
}
const sq_note *sq_get(const sq_bank *b,unsigned p,unsigned t,unsigned s,unsigned n){
    if(!valid(p,t,s,n))return 0;
    for(unsigned i=b->head[p][t][s];i;i=b->event[i-1u].next){
        const sq_note *a=&b->event[i-1u];if(a->note==n)return a;
        if(a->note>n)break;
    }return 0;
}
const sq_note *sq_cover(const sq_bank *b,unsigned p,unsigned t,unsigned s,unsigned n,unsigned *start){
    if(n>=128u||!valid(p,t,s,n)||s>=b->length[p][t])return 0;
    for(unsigned j=s+1u;j;){unsigned at=--j;const sq_note *a=sq_get(b,p,t,at,n);if(a&&at+a->duration>s){if(start)*start=at;return a;}}
    return 0;
}
int sq_length(sq_bank *b,unsigned p,unsigned t,unsigned length){
    if(p>=SQ_STORAGE_PATTERNS||t>=SQ_TRACKS||!length||length>SQ_STEPS)return -1;
    b->length[p][t]=(uint8_t)length;sq_auto_relink(b,p,t);return 0;
}
unsigned sq_first_note(const sq_bank *b,unsigned p,unsigned t,unsigned fallback){
    if(p>=SQ_PATTERNS||t>=SQ_TRACKS)return fallback;
    for(unsigned s=0;s<b->length[p][t];s++)if(b->head[p][t][s]&&b->event[b->head[p][t][s]-1u].note<128u)return b->event[b->head[p][t][s]-1u].note;
    return fallback;
}
void sq_bind(sq_transport *q,sq_bank *b){memset(q,0,sizeof *q);q->bank=b;q->auto_enabled=1;}
static void request_ready(sq_transport *q,unsigned p,unsigned division,unsigned ticks,unsigned chain){
    q->timed=q->timed_stop=q->timed_due=q->timed_prep=0;q->replace_armed=0;q->queued=(uint8_t)p;q->division=(uint16_t)division;q->count_in=q->count_in_wait=0;q->queued_limit=(uint16_t)ticks;q->queued_cycle=0;q->chain=(uint8_t)!!chain;q->prepared=0;q->armed=1;
}
void sq_request(sq_transport *q,unsigned p,unsigned division,unsigned ticks,unsigned chain){
    if(!q->bank||q->scene||p>=SQ_PATTERNS||division>4u*SQ_MAX_BAR||ticks>UINT16_MAX||(chain&&(!q->running||!q->finite)))return;
    request_ready(q,p,division,ticks,chain);
}
void sq_request_cycle(sq_transport *q,unsigned p,unsigned division,unsigned steps,unsigned repeats,unsigned chain){
    if(!q->bank||q->scene||p>=SQ_PATTERNS||division>4u*SQ_MAX_BAR||!steps||steps>255u||!repeats||repeats>99u||(chain&&(!q->running||!q->finite)))return;
    sq_request(q,p,division,steps*repeats,chain);q->queued_cycle=(uint8_t)steps;
}
int sq_request_staged_cycle(sq_transport *q,unsigned p,unsigned division,unsigned steps,unsigned repeats,unsigned chain){
    if(!q->bank||q->scene||p<SQ_SCENE_FIRST||p>=SQ_STORAGE_PATTERNS||division>4u*SQ_MAX_BAR||
       !steps||steps>255u||!repeats||repeats>99u||q->armed||
       (q->running&&q->pattern==p)||(chain&&(!q->running||!q->finite)))return -1;
    request_ready(q,p,division,steps*repeats,chain);q->queued_cycle=(uint8_t)steps;return 0;
}
void sq_timed(sq_transport *q,uint32_t deadline,unsigned stop){
    q->deadline=deadline;q->timed_stop=(uint8_t)!!stop;q->timed_due=q->timed_prep=0;q->timed=1;
}
void sq_start(sq_transport *q,unsigned p){sq_request(q,p,SQ_BAR,0,0);}
void sq_start_counted(sq_transport *q,unsigned p,unsigned bar,unsigned bars){
    if(q->running||q->armed||q->scene||!q->bank||p>=SQ_PATTERNS||!bar||bar>SQ_MAX_BAR||bars>2u)return;
    sq_request(q,p,bar,0,0);q->count_in=(uint8_t)(bars?bars+1u:0u);q->count_in_wait=(uint8_t)!!bars;
}
/* Compute tails before arming, with the transport stopped. At the actual
 * launch splice each complete list onto the free list in 64 bounded steps. */
int sq_prepare_replace(sq_transport *q,unsigned p,unsigned t){
    if(!q->bank||q->running||q->armed||p>=SQ_PATTERNS||t>=SQ_TRACKS)return -1;
    q->replace_count=0;
    for(unsigned s=0;s<SQ_STEPS;s++){
        unsigned tail=0;
        for(unsigned i=q->bank->head[p][t][s];i&&q->bank->event[i-1u].note<128u;i=q->bank->event[i-1u].next){tail=i;q->replace_count++;}
        q->replace_tail[s]=(uint16_t)tail;
    }
    q->replace_track=(uint8_t)t;return 0;
}
static void replace_launch(sq_transport *q){
    if(!q->replace_armed)return;
    sq_bank *b=q->bank;unsigned p=q->queued,t=q->replace_track;
    for(unsigned s=0;s<SQ_STEPS;s++)if(q->replace_tail[s]){
        uint16_t rest=b->event[q->replace_tail[s]-1u].next;b->event[q->replace_tail[s]-1u].next=b->free;b->free=b->head[p][t][s];b->head[p][t][s]=rest;
    }
    b->count-=q->replace_count;b->used[p]-=q->replace_count;q->replace_armed=0;
}
void sq_cancel_queue(sq_transport *q){q->timed=q->timed_stop=q->timed_due=q->timed_prep=0;q->replace_armed=0;q->armed=q->prepared=q->chain=q->scene_mask=q->count_in=q->count_in_wait=0;}
static void auto_reset(sq_transport *q,sq_emit emit,void *ctx,unsigned t){
    if(q->auto_active&(1u<<t))emit(ctx,SQ_AUTO_RESET,t,0,0);
    q->auto_active&=(uint8_t)~(1u<<t);q->auto_ramps[t]=0;
}
void sq_auto_enable(sq_transport *q,unsigned enabled,sq_emit emit,void *ctx){
    if(!enabled)for(unsigned t=0;t<SQ_TRACKS;t++)auto_reset(q,emit,ctx,t);
    q->auto_enabled=(uint8_t)!!enabled;
}
static void auto_step(sq_transport *q,sq_emit emit,void *ctx,unsigned p,unsigned t,unsigned step){
    if(!q->auto_enabled)return;
    if(!step)auto_reset(q,emit,ctx,t);
    /* Each lane has only 26 target IDs. No searching future steps in the IRQ.
       A linear point's next value/distance is computed by foreground edits. */
    uint32_t ramps=q->auto_ramps[t];
    for(unsigned id=0;ramps&&id<SQ_AUTO_TARGETS;id++,ramps>>=1)if(ramps&1u){
        const sq_note *a=&q->bank->event[q->auto_point[t][id]-1u];
        unsigned d=a->duration&127u,age=++q->auto_age[t][id];
        if(!d||age>=d){q->auto_ramps[t]&=~(1u<<id);continue;}
        unsigned v=((unsigned)a->velocity*(d-age)+(unsigned)a->phase*age+d/2u)/d;
        emit(ctx,SQ_AUTOMATION,t,id,v);
    }
    for(unsigned i=q->bank->head[p][t][step];i;i=q->bank->event[i-1u].next){
        const sq_note *a=&q->bank->event[i-1u];if(!sq_is_auto(a->note))continue;
        unsigned id=a->note-SQ_AUTO_FIRST;emit(ctx,SQ_AUTOMATION,t,id,a->velocity);
        q->auto_active|=1u<<t;q->auto_ramps[t]&=~(1u<<id);
        if((a->duration&SQ_AUTO_LINEAR)&&(a->duration&127u)){q->auto_point[t][id]=(uint16_t)i;q->auto_age[t][id]=0;q->auto_ramps[t]|=1u<<id;}
    }
}
void sq_stop(sq_transport *q,sq_emit emit,void *ctx){
    for(unsigned t=0;t<SQ_TRACKS;t++)auto_reset(q,emit,ctx,t);
    if(q->armed||q->running||q->scene)emit(ctx,SQ_STOP,0,0,0);
    q->armed=q->running=q->prepared=q->chain=q->finite=q->scene=q->scene_active=q->scene_mask=q->count_in=q->count_in_wait=0;q->remaining=0;q->cycle=q->queued_cycle=q->cycle_pos=q->cycle_sound=0;q->timed=q->timed_stop=q->timed_due=q->timed_prep=0;q->replace_armed=q->delayed_count=0;q->phase_mask=q->off_phase_mask=0;
    memset(q->release,0,sizeof q->release);memset(q->release_mask,0,sizeof q->release_mask);memset(q->skip,0,sizeof q->skip);
}
static void clear_release(sq_transport *q,unsigned t,unsigned n){
    q->release[t][n]=0;q->release_mask[t][n>>5]&=~(1u<<(n&31u));
}
static void release_track(sq_transport *q,sq_emit emit,void *ctx,unsigned t){
    for(unsigned w=0;w<4;w++)for(uint32_t bits=q->release_mask[t][w];bits;bits&=bits-1u){
        unsigned n=w*32u+sq_first_bit(bits);emit(ctx,SQ_OFF,t,n,0);clear_release(q,t,n);
    }
}
static void release_all(sq_transport *q,sq_emit emit,void *ctx){
    for(unsigned t=0;t<SQ_TRACKS;t++)release_track(q,emit,ctx,t);
}
static unsigned mix_mask(const sq_transport *q){return (q->solo_mask?q->solo_mask:63u)&~q->mute_mask;}
void sq_mixer(sq_transport *q,unsigned mute,unsigned solo,sq_emit emit,void *ctx){
    unsigned old=mix_mask(q);q->mute_mask=(uint8_t)(mute&63u);q->solo_mask=(uint8_t)(solo&63u);
    unsigned disabled=old&~mix_mask(q);
    for(unsigned t=0;t<SQ_TRACKS;t++)if(disabled&(1u<<t)){
        if(emit)emit(ctx,SQ_MUTE_TRACK,t,0,0);
        memset(q->release[t],0,sizeof q->release[t]);memset(q->release_mask[t],0,sizeof q->release_mask[t]);memset(q->skip[t],0,sizeof q->skip[t]);
    }
}
static unsigned note_phase(const sq_bank *b,const sq_note *a,unsigned step){
    unsigned phase=a->phase+((step&1u)?b->swing:0u);
    return phase<SQ_PHASES?phase:SQ_PHASES-1u;
}
static void onset(sq_transport *q,sq_emit emit,void *ctx,unsigned t,unsigned n,unsigned v,unsigned d,unsigned phase){
    if(q->release[t][n])emit(ctx,SQ_OFF,t,n,0);
    q->release[t][n]=(uint16_t)(d|(phase<<7));q->release_mask[t][n>>5]|=1u<<(n&31u);
    emit(ctx,SQ_ON,t,n,v);
}
static void release_tick(sq_transport *q,sq_emit emit,void *ctx,unsigned t){
    for(unsigned w=0;w<4;w++)for(uint32_t bits=q->release_mask[t][w];bits;bits&=bits-1u){
        unsigned n=w*32u+sq_first_bit(bits),r=q->release[t][n];
        if((r&127u)>1u){q->release[t][n]=(uint16_t)(r-1u);continue;}
        unsigned phase=r>>7;
        if(phase){q->release[t][n]=(uint16_t)(phase<<7);q->phase_mask|=1u<<phase;q->off_phase_mask|=1u<<phase;}
        else{clear_release(q,t,n);emit(ctx,SQ_OFF,t,n,0);}
    }
}
static void launch(sq_transport *q,sq_emit emit,void *ctx,unsigned p,unsigned t,unsigned step,unsigned prepare,unsigned *budget){
    if(!prepare)auto_step(q,emit,ctx,p,t,step);
    if(!(mix_mask(q)&(1u<<t))||(prepare&&q->replace_armed&&p==q->queued&&t==q->replace_track))return;
    for(unsigned i=q->bank->head[p][t][step];i;i=q->bank->event[i-1u].next){
        const sq_note *a=&q->bank->event[i-1u];
        if(a->note>=128u)break;
        if(!prepare&&(q->skip[t][a->note>>5]&(1u<<(a->note&31u))))continue;
        if(!*budget){if(!prepare)q->dropped++;continue;}
        --*budget;
        if(prepare){emit(ctx,SQ_PREPARE,t,a->note,a->velocity);continue;}
        unsigned phase=note_phase(q->bank,a,step);
        if(!phase){onset(q,emit,ctx,t,a->note,a->velocity,a->duration,0);continue;}
        if(q->delayed_count>=SQ_EDGE_MAX){q->dropped++;continue;}
        unsigned j=q->delayed_count++;
        q->delayed[j].track=(uint8_t)t;q->delayed[j].note=a->note;q->delayed[j].velocity=a->velocity;
        q->delayed[j].duration=a->duration;q->delayed[j].phase=(uint8_t)phase;
        q->phase_mask|=1u<<phase;
        emit(ctx,SQ_PREPARE_DELAY,t,a->note,a->velocity);
    }
}
static void prepare_pattern(sq_transport *q,unsigned grid,sq_emit emit,void *ctx){
    emit(ctx,SQ_CLEAR_STAGE,0,0,0);unsigned budget=SQ_EDGE_MAX;
    unsigned next_due=q->armed&&q->count_in<=1u&&(q->timed?q->timed_prep:(q->chain?(q->running&&q->finite&&!q->remaining):(q->division&&(grid+1u)%q->division==0)));
    if(next_due){
        q->prepared=1;
        for(unsigned t=0;t<SQ_TRACKS;t++)launch(q,emit,ctx,q->queued,t,0,1,&budget);
    }else if(q->running&&(!q->finite||q->remaining)){
        if(!q->cycle||q->cycle_pos<q->cycle_sound)for(unsigned t=0;t<SQ_TRACKS;t++)launch(q,emit,ctx,q->pattern,t,q->cycle&&!q->cycle_pos?0:q->next[t],1,&budget);
    }
}
unsigned sq_next_phase(const sq_transport *q){
    if(!q||!q->phase_mask)return SQ_PHASES;
    for(unsigned i=1;i<SQ_PHASES;i++)if(q->phase_mask&(1u<<i))return i;
    return SQ_PHASES;
}
void sq_phase(sq_transport *q,unsigned phase,sq_emit emit,void *ctx){
    if(!q||phase>=SQ_PHASES||!(q->phase_mask&(1u<<phase)))return;
    q->phase_mask&=~(1u<<phase);
    if(q->off_phase_mask&(1u<<phase)){
        q->off_phase_mask&=~(1u<<phase);
        for(unsigned t=0;t<SQ_TRACKS;t++)for(unsigned w=0;w<4;w++)
            for(uint32_t bits=q->release_mask[t][w];bits;bits&=bits-1u){
                unsigned n=w*32u+sq_first_bit(bits);
                if(q->release[t][n]==(phase<<7)){clear_release(q,t,n);emit(ctx,SQ_OFF,t,n,0);}
            }
    }
    for(unsigned i=0;i<q->delayed_count;){
        if(q->delayed[i].phase!=phase){i++;continue;}
        unsigned t=q->delayed[i].track;
        if(mix_mask(q)&(1u<<t))onset(q,emit,ctx,t,q->delayed[i].note,q->delayed[i].velocity,q->delayed[i].duration,phase);
        /* Stable track/pitch order even when timestamps are equal. */
        q->delayed_count--;
        for(unsigned j=i;j<q->delayed_count;j++)q->delayed[j]=q->delayed[j+1u];
    }
}
void sq_tick(sq_transport *q,unsigned grid,sq_emit emit,void *ctx){
    if(!q->bank||(!q->running&&!q->armed))return;
    unsigned ending=q->running&&q->finite&&!q->remaining;
    unsigned due=q->armed&&(!q->timed||q->timed_due)&&(q->chain?ending:(!q->division||grid%q->division==0));
    if(due&&q->count_in>1u){q->count_in--;q->count_in_wait=0;due=0;}
    unsigned start=due&&(q->prepared||(!q->chain&&(!q->running||!q->division)));
    if(start){
        replace_launch(q);
        for(unsigned i=0;i<q->delayed_count;i++)emit(ctx,SQ_CLEAR_TRACK,q->delayed[i].track,0,0);
        q->delayed_count=0;q->phase_mask=q->off_phase_mask=0;
        /* An immediate/unprepared launch cannot reuse old lookahead voices. */
        if(!q->prepared)emit(ctx,SQ_CLEAR_STAGE,0,0,0);
        release_all(q,emit,ctx);for(unsigned t=0;t<SQ_TRACKS;t++)auto_reset(q,emit,ctx,t);
        q->pattern=q->queued;q->running=1;q->armed=q->prepared=q->chain=q->count_in=q->count_in_wait=0;
        q->remaining=q->queued_limit;q->finite=!!q->remaining;
        q->cycle=q->queued_cycle;q->cycle_pos=0;q->cycle_sound=0;
        if(q->cycle){for(unsigned t=0;t<SQ_TRACKS;t++)if(q->bank->length[q->pattern][t]>q->cycle_sound)q->cycle_sound=q->bank->length[q->pattern][t];if(q->cycle_sound>q->cycle)q->cycle_sound=q->cycle;}q->launch_serial++;q->timed=q->timed_due=q->timed_prep=0;
        memset(q->skip,0,sizeof q->skip);memset(q->next,0,sizeof q->next);
    }else if(ending){
        release_all(q,emit,ctx);for(unsigned t=0;t<SQ_TRACKS;t++)auto_reset(q,emit,ctx,t);q->phase_mask=q->off_phase_mask=0;q->running=q->finite=0;q->cycle=q->cycle_pos=0;
        if(q->chain){sq_cancel_queue(q);q->dropped++;}
    }
    unsigned budget=SQ_EDGE_MAX;
    if(q->running){
        q->serial++;
        if(q->cycle&&!start&&(!q->cycle_pos||q->cycle_pos==q->cycle_sound)){
            release_all(q,emit,ctx);for(unsigned t=0;t<SQ_TRACKS;t++)auto_reset(q,emit,ctx,t);
            if(!q->cycle_pos)memset(q->next,0,sizeof q->next);
        }
        if(!q->cycle||q->cycle_pos<q->cycle_sound){
        for(unsigned t=0;t<SQ_TRACKS;t++)release_tick(q,emit,ctx,t);
        for(unsigned t=0;t<SQ_TRACKS;t++){
            unsigned len=q->bank->length[q->pattern][t],step=q->next[t];
            if(step>=len)step=0;
            q->step[t]=(uint8_t)step;
            launch(q,emit,ctx,q->pattern,t,step,0,&budget);
            q->next[t]=(uint8_t)(step+1u==len?0u:step+1u);
        }
        }
        if(q->cycle&&++q->cycle_pos==q->cycle)q->cycle_pos=0;
        if(q->finite&&q->remaining)q->remaining--;
    }
    memset(q->skip,0,sizeof q->skip);
    prepare_pattern(q,grid,emit,ctx);
}
/* The scene transport reuses the ordinary note pool and gate owners.
 * Two extra RAM-only lane sets allow simultaneous active and staged clips,
 * and never enter the project wire format. */
int sq_scene_request(sq_transport *q,unsigned mask,const uint8_t slots[SQ_TRACKS],const uint8_t keys[SQ_TRACKS],unsigned once,unsigned division){
    if(!q->bank||!mask||(mask&~63u)||division>4u*SQ_MAX_BAR||(!q->scene&&(q->running||q->armed)))return -1;
    for(unsigned t=0;t<SQ_TRACKS;t++)if(mask&(1u<<t)){
        if(keys[t]!=SQ_SCENE_STOP&&(keys[t]>=16u||slots[t]>1u||((q->scene_active&(1u<<t))&&slots[t]==q->scene_slot[t])))return -1;
    }
    if(!q->scene){q->scene=1;q->scene_active=q->scene_once=0;memset((void *)q->scene_key,SQ_SCENE_STOP,SQ_TRACKS);}
    for(unsigned t=0;t<SQ_TRACKS;t++){q->scene_queued_slot[t]=slots[t];q->scene_queued_key[t]=keys[t];}
    q->timed=q->timed_stop=q->timed_due=q->timed_prep=0;q->scene_queued_once=(uint8_t)once;q->scene_mask=(uint8_t)mask;q->division=(uint16_t)division;q->prepared=0;q->chain=q->count_in=q->count_in_wait=0;q->armed=1;return 0;
}
static void scene_release(sq_transport *q,sq_emit emit,void *ctx,unsigned t){
    release_track(q,emit,ctx,t);
}
void sq_scene_tick(sq_transport *q,unsigned grid,unsigned edge,sq_emit emit,void *ctx){
    if(!q->scene||(!q->scene_active&&!q->armed))return;
    unsigned due=q->armed&&(!q->timed||q->timed_due)&&(!q->division||(edge&&grid%q->division==0));
    unsigned changed=due&&(q->prepared||!q->division||!q->scene_active)?q->scene_mask:0;
    if(!edge&&!changed)return;
    if(changed){
        for(unsigned t=0;t<SQ_TRACKS;t++)if(changed&(1u<<t)){
            unsigned bit=1u<<t;
            if(!q->prepared)emit(ctx,SQ_CLEAR_TRACK,t,0,0);
            for(unsigned i=0;i<q->delayed_count;)if(q->delayed[i].track==t)q->delayed[i]=q->delayed[--q->delayed_count];else i++;
            scene_release(q,emit,ctx,t);auto_reset(q,emit,ctx,t);q->scene_active&=(uint8_t)~bit;q->scene_once&=(uint8_t)~bit;
            q->scene_key[t]=q->scene_queued_key[t];q->next[t]=0;q->step[t]=0;
            if(q->scene_key[t]!=SQ_SCENE_STOP){q->scene_slot[t]=q->scene_queued_slot[t];q->scene_active|=(uint8_t)bit;q->scene_once|=(uint8_t)(q->scene_queued_once&bit);}
        }
        q->armed=q->prepared=q->scene_mask=0;q->launch_serial++;q->timed=q->timed_due=q->timed_prep=0;
    }
    unsigned budget=SQ_EDGE_MAX;
    for(unsigned t=0;t<SQ_TRACKS;t++){
        unsigned bit=1u<<t;if(!(q->scene_active&bit)||(!edge&&!(changed&bit)))continue;
        unsigned p=SQ_SCENE_FIRST+q->scene_slot[t],len=q->bank->length[p][t],step=q->next[t];
        if(step>=len){
            scene_release(q,emit,ctx,t);auto_reset(q,emit,ctx,t);q->scene_active&=(uint8_t)~bit;q->scene_key[t]=SQ_SCENE_STOP;continue;
        }
        release_tick(q,emit,ctx,t);
        q->step[t]=(uint8_t)step;launch(q,emit,ctx,p,t,step,0,&budget);
        q->next[t]=(uint8_t)(step+1u==len&&!(q->scene_once&bit)?0:step+1u);
    }
    q->running=!!q->scene_active;
    if(edge){emit(ctx,SQ_CLEAR_STAGE,0,0,0);budget=SQ_EDGE_MAX;}
    else budget=SQ_EDGE_MAX;
    unsigned prep=q->armed&&(q->timed?q->timed_prep:(q->division&&(grid+1u)%q->division==0))?q->scene_mask:0;
    if(prep&&edge)q->prepared=1;
    for(unsigned t=0;t<SQ_TRACKS;t++){
        unsigned bit=1u<<t;if(!edge&&!(changed&bit))continue;
        if(prep&bit){
            if(q->scene_queued_key[t]!=SQ_SCENE_STOP)launch(q,emit,ctx,SQ_SCENE_FIRST+q->scene_queued_slot[t],t,0,1,&budget);
        }else if(q->scene_active&bit){
            unsigned p=SQ_SCENE_FIRST+q->scene_slot[t];if(q->next[t]<q->bank->length[p][t])launch(q,emit,ctx,p,t,q->next[t],1,&budget);
        }
    }
}

/* Wire format is explicit, never raw pointers or allocator indices.
 * Fixed zero-padded event area simplifies checked project manifests. */
int sq_encode_mask(const sq_bank *b,uint8_t out[SQ_WIRE_SIZE],unsigned mask){
    memset(out,0,SQ_WIRE_SIZE);
    unsigned count=0,expected=0,at=2u;
    for(unsigned p=0;p<SQ_PATTERNS;p++)for(unsigned t=0;t<SQ_TRACKS;t++){
        unsigned len=(mask&(1u<<p))?b->length[p][t]:16;if(!len||len>SQ_STEPS)return -1;
        out[at++]=(uint8_t)len;
    }
    for(unsigned p=0;p<SQ_PATTERNS;p++)if(mask&(1u<<p))expected+=b->used[p];
    for(unsigned p=0;p<SQ_PATTERNS;p++)if(mask&(1u<<p))for(unsigned t=0;t<SQ_TRACKS;t++)for(unsigned s=0;s<SQ_STEPS;s++){
        int last=-1;
        for(unsigned i=b->head[p][t][s];i;){
            if(i>SQ_POOL_EVENTS||count>=SQ_POOL_EVENTS)return -1;
            const sq_note *a=&b->event[i-1u];
            if(a->note<=last||!sq_event_valid(a->note,a->velocity,sq_wire_duration(a),sq_wire_phase(a)))return -1;
            out[at++]=(uint8_t)p;out[at++]=(uint8_t)(t|(sq_wire_phase(a)<<3));out[at++]=(uint8_t)s;
            out[at++]=a->note;out[at++]=a->velocity;out[at++]=(uint8_t)sq_wire_duration(a);
            last=a->note;i=a->next;count++;
        }
    }
    if(count!=expected)return -1;
    out[0]=(uint8_t)count;out[1]=(uint8_t)(count>>8);return 0;
}
int sq_encode(const sq_bank *b,uint8_t out[SQ_WIRE_SIZE]){return sq_encode_mask(b,out,(1u<<SQ_PATTERNS)-1u);}
/* Caller supplies staging bank; failed decode never publishes it. */
int sq_decode_size(sq_bank *b,const uint8_t *in,unsigned size){
    if(size<2u+SQ_PATTERNS*SQ_TRACKS)return -1;
    unsigned count=in[0]|(unsigned)in[1]<<8,at=2u;
    if(count>SQ_POOL_EVENTS||2u+SQ_PATTERNS*SQ_TRACKS+count*6u>size)return -1;
    sq_init(b);
    for(unsigned p=0;p<SQ_PATTERNS;p++)for(unsigned t=0;t<SQ_TRACKS;t++)
        if(sq_length(b,p,t,in[at++]))return -1;
    for(unsigned i=0;i<count;i++,at+=6u){
        const uint8_t *a=in+at;
        if(a[0]>=SQ_PATTERNS||sq_get(b,a[0],a[1]&7u,a[2],a[3])||sq_put_timed(b,a[0],a[1]&7u,a[2],a[3],a[4],a[5],a[1]>>3)!=1)return -1;
    }
    for(;at<size;at++)if(in[at])return -1;
    return 0;
}
int sq_decode(sq_bank *b,const uint8_t in[SQ_WIRE_SIZE]){return sq_decode_size(b,in,SQ_WIRE_SIZE);}
void sq_record_off(sq_bank *b,const sq_transport *q,sq_capture *r,unsigned source,unsigned note,unsigned next){
    if(source>1u||note>127u)return;
    sq_capture_note a=sq_capture_get(r,source,note);if(!a.active)return;
    r->meta[source][note]=0;
    const sq_note *old=sq_get(b,a.pattern,a.track,a.step,note);
    if(!old)return;
    int32_t d=(int32_t)(q->serial+!!next-a.serial);
    unsigned dur=d<1?1u:d>(int32_t)SQ_STEPS?SQ_STEPS:(unsigned)d;
    sq_put(b,a.pattern,a.track,a.step,note,old->velocity,dur);
}
unsigned sq_quant_phase(unsigned phase,unsigned strength,unsigned *next){
    if(phase>=SQ_PHASES)phase=SQ_PHASES-1u;
    if(strength>100u)strength=100u;
    unsigned nearest=phase>=SQ_PHASES/2u?SQ_PHASES:0;
    unsigned at=(phase*(100u-strength)+nearest*strength+50u)/100u;
    *next=at>=SQ_PHASES;return *next?0:at;
}
int sq_record_on_timed(sq_bank *b,sq_transport *q,sq_capture *r,unsigned source,unsigned track,unsigned note,unsigned velocity,unsigned next,unsigned phase){
    if(!q->running||source>1u||track>=SQ_TRACKS||note>=128u||!velocity||velocity>127u)return -1;
    sq_record_off(b,q,r,source,note,next);
    unsigned step=next?q->next[track]:q->step[track];
    if(sq_put_timed(b,q->pattern,track,step,note,velocity,1,phase)!=1){r->dropped++;return 0;}
    r->serial[source][note]=q->serial+!!next;
    r->meta[source][note]=(uint16_t)(q->pattern|(track<<4)|(step<<7)|8192u);
    if(next)q->skip[track][note>>5]|=1u<<(note&31u);
    return 1;
}
int sq_record_on(sq_bank *b,sq_transport *q,sq_capture *r,unsigned source,unsigned track,unsigned note,unsigned velocity,unsigned next){
    return sq_record_on_timed(b,q,r,source,track,note,velocity,next,0);
}
void sq_record_finish(sq_bank *b,const sq_transport *q,sq_capture *r,unsigned next){
    for(unsigned s=0;s<2;s++)for(unsigned n=0;n<128;n++)sq_record_off(b,q,r,s,n,next);
}

/* SMF format 1: conductor and six independently editable MIDI tracks.
 * One pattern export spans the longest lane rounded to a bar; shorter
 * lanes repeat. Clip held notes at the export endpoint. No running status. */
typedef struct {uint8_t *buf;uint32_t cap,at;unsigned failed;} sq_writer;
static void midi_u8(sq_writer *w,unsigned v){
    if(w->at>=w->cap){w->failed=1;return;}
    w->buf[w->at++]=(uint8_t)v;
}
static void midi_be(sq_writer *w,unsigned n,uint32_t v){while(n)midi_u8(w,v>>(8u*--n));}
static void midi_id(sq_writer *w,const char *id){for(unsigned i=0;i<4;i++)midi_u8(w,id[i]);}
static void midi_vlq(sq_writer *w,uint32_t d){
    /* At most 128 sixteenths (3072 MIDI ticks). */
    if(d>=128u)midi_u8(w,(d>>7)|128u);
    midi_u8(w,d&127u);
}
static uint32_t midi_track_start(sq_writer *w){midi_id(w,"MTrk");uint32_t at=w->at;midi_be(w,4,0);return at;}
static void midi_track_end(sq_writer *w,uint32_t at,uint32_t delta){
    midi_vlq(w,delta);midi_u8(w,0xff);midi_u8(w,0x2f);midi_u8(w,0);
    if(!w->failed){uint32_t len=w->at-at-4u;for(unsigned i=0;i<4;i++)w->buf[at+i]=(uint8_t)(len>>(24u-8u*i));}
}
static void midi_note(sq_writer *w,unsigned tick,unsigned *last,unsigned on,unsigned ch,unsigned note,unsigned vel){
    midi_vlq(w,tick-*last);*last=tick;midi_u8(w,(on?0x90u:0x80u)|ch);midi_u8(w,note);midi_u8(w,vel);
}
int sq_midi_export_meter(const sq_bank *b,unsigned p,unsigned bpm,unsigned beats,unsigned unit,const uint8_t channel[SQ_TRACKS],uint8_t *out,uint32_t cap){
    if(p>=SQ_PATTERNS||bpm<40u||bpm>240u||!out||!sq_meter_valid(beats,unit))return -1;
    unsigned steps=0;
    for(unsigned t=0;t<SQ_TRACKS;t++){
        unsigned n=b->length[p][t];if(!n||n>SQ_STEPS||channel[t]>15u)return -1;
        if(n>steps)steps=n;
    }
    steps=sq_round_bar(steps,sq_bar_ticks(beats,unit));
    sq_writer w={out,cap,0,0};midi_id(&w,"MThd");midi_be(&w,4,6);midi_be(&w,2,1);midi_be(&w,2,SQ_TRACKS+1u);midi_be(&w,2,96);
    uint32_t at=midi_track_start(&w);midi_u8(&w,0);midi_u8(&w,0xff);midi_u8(&w,0x51);midi_u8(&w,3);midi_be(&w,3,60000000u/bpm);
    midi_u8(&w,0);midi_u8(&w,0xff);midi_u8(&w,0x58);midi_u8(&w,4);midi_u8(&w,beats);midi_u8(&w,unit==2u?1u:unit==4u?2u:unit==8u?3u:4u);midi_u8(&w,96u/unit);midi_u8(&w,8);
    midi_track_end(&w,at,steps*24u);
    for(unsigned t=0;t<SQ_TRACKS;t++){
        uint16_t due[128]={0};unsigned last=0;at=midi_track_start(&w);
        for(unsigned s=0;s<=steps;s++){
            unsigned lane_step=s%b->length[p][t],budget=SQ_EDGE_MAX;
            for(unsigned j=0;j<t&&budget;j++)for(unsigned i=b->head[p][j][s%b->length[p][j]];i&&budget&&b->event[i-1u].note<128u;i=b->event[i-1u].next)budget--;
            for(unsigned phase=0;phase<SQ_PHASES;phase++){
                unsigned tick=s*SQ_PHASES+phase;
                for(unsigned n=0;n<128;n++)if(due[n]&&(s==steps||due[n]<=tick)){
                    midi_note(&w,tick,&last,0,channel[t],n,0);due[n]=0;
                }
                if(s==steps)break;
                unsigned left=budget;
                for(unsigned i=b->head[p][t][lane_step];i&&left;i=b->event[i-1u].next,left--){
                    const sq_note *a=&b->event[i-1u];if(a->note>=128u)break;if(note_phase(b,a,lane_step)!=phase)continue;
                    if(due[a->note])midi_note(&w,tick,&last,0,channel[t],a->note,0);
                    midi_note(&w,tick,&last,1,channel[t],a->note,a->velocity);due[a->note]=(uint16_t)(tick+a->duration*SQ_PHASES);
                }
            }
        }
        midi_track_end(&w,at,steps*24u-last);
    }
    return w.failed?-1:(int)w.at;
}

int sq_midi_export(const sq_bank *b,unsigned p,unsigned bpm,const uint8_t channel[SQ_TRACKS],uint8_t *out,uint32_t cap){return sq_midi_export_meter(b,p,bpm,4,4,channel,out,cap);}
