/* SPDX-License-Identifier: GPL-3.0-only */
#include "sequencer.h"
#include <string.h>
_Static_assert(SQ_POOL_EVENTS<UINT16_MAX,"event indices");
static int valid(unsigned p,unsigned t,unsigned s,unsigned n){return p<SQ_PATTERNS&&t<SQ_TRACKS&&s<SQ_STEPS&&n<128u;}
void sq_init(sq_bank *b){
    memset(b,0,sizeof *b);b->free=1;
    for(unsigned i=0;i<SQ_POOL_EVENTS-1u;i++)b->event[i].next=(uint16_t)(i+2u);
    for(unsigned p=0;p<SQ_PATTERNS;p++)for(unsigned t=0;t<SQ_TRACKS;t++)b->length[p][t]=16;
}
static uint16_t *find(sq_bank *b,unsigned p,unsigned t,unsigned s,unsigned n){
    uint16_t *at=&b->head[p][t][s];
    while(*at&&b->event[*at-1u].note<n)at=&b->event[*at-1u].next;
    return at;
}
int sq_put(sq_bank *b,unsigned p,unsigned t,unsigned s,unsigned n,unsigned v,unsigned d){
    if(!valid(p,t,s,n)||!v||v>127u||!d||d>SQ_STEPS)return -1;
    uint16_t *at=find(b,p,t,s,n);
    if(*at&&b->event[*at-1u].note==n){sq_note *a=&b->event[*at-1u];a->velocity=(uint8_t)v;a->duration=(uint8_t)d;return 1;}
    if(!b->free||b->used[p]>=SQ_EVENTS)return 0;
    uint16_t index=b->free;sq_note *a=&b->event[index-1u];b->free=a->next;
    *a=(sq_note){*at,(uint8_t)n,(uint8_t)v,(uint8_t)d};*at=index;b->count++;b->used[p]++;return 1;
}
int sq_remove(sq_bank *b,unsigned p,unsigned t,unsigned s,unsigned n){
    if(!valid(p,t,s,n))return -1;
    uint16_t *at=find(b,p,t,s,n);
    if(!*at||b->event[*at-1u].note!=n)return 0;
    uint16_t index=*at;sq_note *a=&b->event[index-1u];*at=a->next;a->next=b->free;b->free=index;b->count--;b->used[p]--;return 1;
}
const sq_note *sq_get(const sq_bank *b,unsigned p,unsigned t,unsigned s,unsigned n){
    if(!valid(p,t,s,n))return 0;
    for(unsigned i=b->head[p][t][s];i;i=b->event[i-1u].next){
        const sq_note *a=&b->event[i-1u];if(a->note==n)return a;
        if(a->note>n)break;
    }return 0;
}
int sq_length(sq_bank *b,unsigned p,unsigned t,unsigned length){
    if(p>=SQ_PATTERNS||t>=SQ_TRACKS||!length||length>SQ_STEPS)return -1;
    b->length[p][t]=(uint8_t)length;return 0;
}
void sq_bind(sq_transport *q,const sq_bank *b){memset(q,0,sizeof *q);q->bank=b;}
void sq_request(sq_transport *q,unsigned p,unsigned division,unsigned ticks,unsigned chain){
    if(!q->bank||p>=SQ_PATTERNS||division>64||(division&&(division&(division-1u)))||ticks>UINT16_MAX||(chain&&(!q->running||!q->finite)))return;
    q->queued=(uint8_t)p;q->division=(uint8_t)division;q->queued_limit=(uint16_t)ticks;q->chain=(uint8_t)!!chain;q->prepared=0;q->armed=1;
}
void sq_start(sq_transport *q,unsigned p){sq_request(q,p,SQ_BAR,0,0);}
void sq_cancel_queue(sq_transport *q){q->armed=q->prepared=q->chain=0;}
void sq_stop(sq_transport *q,sq_emit emit,void *ctx){
    if(q->armed||q->running)emit(ctx,SQ_STOP,0,0,0);
    q->armed=q->running=q->prepared=q->chain=q->finite=0;q->remaining=0;
    memset(q->release,0,sizeof q->release);memset(q->skip,0,sizeof q->skip);
}
static void release_all(sq_transport *q,sq_emit emit,void *ctx){
    for(unsigned t=0;t<SQ_TRACKS;t++)for(unsigned n=0;n<128;n++)if(q->release[t][n]){
        emit(ctx,SQ_OFF,t,n,0);q->release[t][n]=0;
    }
}
static void launch(sq_transport *q,sq_emit emit,void *ctx,unsigned p,unsigned t,unsigned step,unsigned prepare,unsigned *budget){
    for(unsigned i=q->bank->head[p][t][step];i;i=q->bank->event[i-1u].next){
        const sq_note *a=&q->bank->event[i-1u];
        if(!prepare&&q->skip[t][a->note])continue;
        if(!*budget){if(!prepare)q->dropped++;continue;}
        --*budget;
        if(!prepare){
            if(q->release[t][a->note])emit(ctx,SQ_OFF,t,a->note,0);
            q->release[t][a->note]=a->duration;
        }
        emit(ctx,prepare?SQ_PREPARE:SQ_ON,t,a->note,a->velocity);
    }
}
void sq_tick(sq_transport *q,unsigned grid,sq_emit emit,void *ctx){
    if(!q->bank||(!q->running&&!q->armed))return;
    unsigned ending=q->running&&q->finite&&!q->remaining;
    unsigned due=q->armed&&(q->chain?ending:(!q->division||!(grid&(q->division-1u))));
    unsigned start=due&&(q->prepared||(!q->chain&&(!q->running||!q->division)));
    if(start){
        /* An immediate/unprepared launch cannot reuse old lookahead voices. */
        if(!q->prepared)emit(ctx,SQ_CLEAR_STAGE,0,0,0);
        release_all(q,emit,ctx);
        q->pattern=q->queued;q->running=1;q->armed=q->prepared=q->chain=0;
        q->remaining=q->queued_limit;q->finite=!!q->remaining;q->launch_serial++;
        memset(q->skip,0,sizeof q->skip);memset(q->next,0,sizeof q->next);
    }else if(ending){
        release_all(q,emit,ctx);q->running=q->finite=0;
        if(q->chain){sq_cancel_queue(q);q->dropped++;}
    }
    unsigned budget=SQ_EDGE_MAX;
    if(q->running){
        q->serial++;
        for(unsigned t=0;t<SQ_TRACKS;t++)for(unsigned n=0;n<128;n++)if(q->release[t][n]&&!--q->release[t][n])emit(ctx,SQ_OFF,t,n,0);
        for(unsigned t=0;t<SQ_TRACKS;t++){
            unsigned len=q->bank->length[q->pattern][t],step=q->next[t];
            if(step>=len)step=0;
            q->step[t]=(uint8_t)step;
            launch(q,emit,ctx,q->pattern,t,step,0,&budget);
            q->next[t]=(uint8_t)(step+1u==len?0u:step+1u);
        }
        if(q->finite&&q->remaining)q->remaining--;
    }
    memset(q->skip,0,sizeof q->skip);
    emit(ctx,SQ_CLEAR_STAGE,0,0,0);budget=SQ_EDGE_MAX;
    unsigned next_due=q->armed&&(q->chain?(q->running&&q->finite&&!q->remaining):(q->division&&((grid+1u)&(q->division-1u))==0));
    if(next_due){
        q->prepared=1;
        for(unsigned t=0;t<SQ_TRACKS;t++)launch(q,emit,ctx,q->queued,t,0,1,&budget);
    }else if(q->running&&(!q->finite||q->remaining)){
        for(unsigned t=0;t<SQ_TRACKS;t++)launch(q,emit,ctx,q->pattern,t,q->next[t],1,&budget);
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
            if(a->note>=128u||a->note<=last||!a->velocity||a->velocity>127u||!a->duration||a->duration>SQ_STEPS)return -1;
            out[at++]=(uint8_t)p;out[at++]=(uint8_t)t;out[at++]=(uint8_t)s;
            out[at++]=a->note;out[at++]=a->velocity;out[at++]=a->duration;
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
        if(sq_get(b,a[0],a[1],a[2],a[3])||sq_put(b,a[0],a[1],a[2],a[3],a[4],a[5])!=1)return -1;
    }
    for(;at<size;at++)if(in[at])return -1;
    return 0;
}
int sq_decode(sq_bank *b,const uint8_t in[SQ_WIRE_SIZE]){return sq_decode_size(b,in,SQ_WIRE_SIZE);}
void sq_record_off(sq_bank *b,const sq_transport *q,sq_capture *r,unsigned source,unsigned note,unsigned next){
    if(source>1u||note>127u)return;
    sq_capture_note *a=&r->note[source][note];if(!a->active)return;
    a->active=0;
    const sq_note *old=sq_get(b,a->pattern,a->track,a->step,note);
    if(!old)return;
    int32_t d=(int32_t)(q->serial+!!next-a->serial);
    unsigned dur=d<1?1u:d>(int32_t)SQ_STEPS?SQ_STEPS:(unsigned)d;
    sq_put(b,a->pattern,a->track,a->step,note,old->velocity,dur);
}
int sq_record_on(sq_bank *b,sq_transport *q,sq_capture *r,unsigned source,unsigned track,unsigned note,unsigned velocity,unsigned next){
    if(!q->running||source>1u||track>=SQ_TRACKS||note>=128u||!velocity||velocity>127u)return -1;
    sq_record_off(b,q,r,source,note,next);
    unsigned step=next?q->next[track]:q->step[track];
    if(sq_put(b,q->pattern,track,step,note,velocity,1)!=1){r->dropped++;return 0;}
    r->note[source][note]=(sq_capture_note){q->serial+!!next,q->pattern,(uint8_t)track,(uint8_t)step,1};
    if(next)q->skip[track][note]=1;
    return 1;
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
    /* Our checked export never exceeds 1536 ticks. */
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
int sq_midi_export(const sq_bank *b,unsigned p,unsigned bpm,const uint8_t channel[SQ_TRACKS],uint8_t *out,uint32_t cap){
    if(p>=SQ_PATTERNS||bpm<40u||bpm>240u||!out)return -1;
    unsigned steps=0;
    for(unsigned t=0;t<SQ_TRACKS;t++){
        unsigned n=b->length[p][t];if(!n||n>SQ_STEPS||channel[t]>15u)return -1;
        if(n>steps)steps=n;
    }
    steps=(steps+SQ_BAR-1u)&~(SQ_BAR-1u);
    sq_writer w={out,cap,0,0};midi_id(&w,"MThd");midi_be(&w,4,6);midi_be(&w,2,1);midi_be(&w,2,SQ_TRACKS+1u);midi_be(&w,2,96);
    uint32_t at=midi_track_start(&w);midi_u8(&w,0);midi_u8(&w,0xff);midi_u8(&w,0x51);midi_u8(&w,3);midi_be(&w,3,60000000u/bpm);
    midi_u8(&w,0);midi_u8(&w,0xff);midi_u8(&w,0x58);midi_u8(&w,4);midi_u8(&w,4);midi_u8(&w,2);midi_u8(&w,24);midi_u8(&w,8);
    midi_track_end(&w,at,steps*24u);
    for(unsigned t=0;t<SQ_TRACKS;t++){
        uint16_t due[128]={0};unsigned last=0;at=midi_track_start(&w);
        for(unsigned s=0;s<=steps;s++){
            unsigned tick=s*24u;
            for(unsigned n=0;n<128;n++)if(due[n]&&(s==steps||due[n]<=s)){
                midi_note(&w,tick,&last,0,channel[t],n,0);due[n]=0;
            }
            if(s==steps)break;
            unsigned budget=SQ_EDGE_MAX;
            for(unsigned j=0;j<t&&budget;j++)for(unsigned i=b->head[p][j][s%b->length[p][j]];i&&budget;i=b->event[i-1u].next)budget--;
            for(unsigned i=b->head[p][t][s%b->length[p][t]];i&&budget;i=b->event[i-1u].next,budget--){
                const sq_note *a=&b->event[i-1u];
                if(due[a->note])midi_note(&w,tick,&last,0,channel[t],a->note,0);
                midi_note(&w,tick,&last,1,channel[t],a->note,a->velocity);due[a->note]=(uint16_t)(s+a->duration);
            }
        }
        midi_track_end(&w,at,steps*24u-last);
    }
    return w.failed?-1:(int)w.at;
}
