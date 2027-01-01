/* SPDX-License-Identifier: GPL-3.0-only */
#include "seq_edit.h"
#include <string.h>
_Static_assert(sizeof(sqe_work)<39620u,"SEQ edit workspace must fit the audited reusable CHOP area");
void sqe_forget(sqe_work *w){w->first=w->count=w->pos=0;w->pattern=255;w->scratch_size=0;}
void sqe_init(sqe_work *w){sqe_forget(w);w->clip_valid=0;w->clip_count=0;w->clip_length=w->clip_track=0;w->random=0x6d2b79f5u;}
static unsigned slot(const sqe_work *w,unsigned i){return (w->first+i)%SQE_HISTORY;}
int sqe_begin(sqe_work *w,const sq_bank *b,unsigned p){
    if(p>=SQ_PATTERNS)return -1;
    if(w->pattern!=p){sqe_forget(w);w->pattern=(uint8_t)p;}
    int n=mp_encode(b,p,w->scratch,sizeof w->scratch);
    w->scratch_size=(uint16_t)(n>0?n:0);return n>0?0:-1;
}
void sqe_commit(sqe_work *w){
    if(!w->scratch_size)return;
    /* Keep at most five actions. New action invalidates the redo branch. */
    w->count=w->pos;
    if(w->count&&w->sizes[slot(w,w->count-1u)]==w->scratch_size&&
       !memcmp(w->history[slot(w,w->count-1u)],w->scratch,w->scratch_size)){w->scratch_size=0;return;}
    if(w->count==SQE_HISTORY){w->first=(uint8_t)slot(w,1);w->count--;}
    unsigned i=slot(w,w->count);
    memcpy(w->history[i],w->scratch,w->scratch_size);w->sizes[i]=w->scratch_size;
    w->pos=++w->count;w->scratch_size=0;
}
int sqe_undo(sqe_work *w,sq_bank *b,unsigned p,unsigned redo){
    if(p>=SQ_PATTERNS||w->pattern!=p)return 0;
    if((redo&&w->pos>=w->count)||(!redo&&!w->pos))return 0;
    if(sqe_begin(w,b,p))return -1;
    for(;;){
        if((redo&&w->pos>=w->count)||(!redo&&!w->pos)){w->scratch_size=0;return 0;}
        unsigned i=slot(w,redo?w->pos:w->pos-1u);
        /* A canceled recording, or no-op gesture, is not an edit. */
        if(w->sizes[i]==w->scratch_size&&!memcmp(w->history[i],w->scratch,w->scratch_size)){
            if(redo)w->pos++;else w->pos--;
            continue;
        }
        int rc=mp_decode(b,p,w->history[i],w->sizes[i]);
        if(rc){w->scratch_size=0;return rc;}
        memcpy(w->history[i],w->scratch,w->scratch_size);w->sizes[i]=w->scratch_size;
        if(redo)w->pos++;else w->pos--;
        w->scratch_size=0;return 1;
    }
}
static int valid(unsigned p,sqe_selection s){return p<SQ_PATTERNS&&s.track<SQ_TRACKS&&s.scope<SQE_SCOPES&&s.first<=s.last&&s.last<SQ_STEPS&&s.note<128u;}
static int matches(sqe_selection q,unsigned t,unsigned s,unsigned n){
    return t==q.track&&(q.scope==SQE_TRACK||(s>=q.first&&s<=q.last&&(q.scope!=SQE_NOTE||n==q.note)));
}
int sqe_copy(sqe_work *w,const sq_bank *b,unsigned p,sqe_selection sel){
    if(!valid(p,sel))return -1;
    unsigned first=sel.scope==SQE_TRACK?0:sel.first,last=sel.scope==SQE_TRACK?SQ_STEPS-1u:sel.last,n=0;
    for(unsigned s=first;s<=last;s++)for(unsigned i=b->head[p][sel.track][s];i;i=b->event[i-1u].next){
        const sq_note *a=&b->event[i-1u];if(!matches(sel,sel.track,s,a->note))continue;
        if(n>=SQ_EVENTS)return -1;
        w->clip[n++]=(sqe_clip_note){(uint8_t)(s-first),a->note,a->velocity,(uint8_t)sq_wire_duration(a),(uint8_t)sq_wire_phase(a)};
    }
    if(!n&&sel.scope!=SQE_TRACK)return 0;
    w->clip_count=(uint16_t)n;w->clip_length=b->length[p][sel.track];w->clip_track=(uint8_t)(sel.scope==SQE_TRACK);w->clip_valid=1;return 1;
}
static int rollback(sqe_work *w,sq_bank *b,unsigned p){
    (void)mp_decode(b,p,w->scratch,w->scratch_size);w->scratch_size=0;return -1;
}
int sqe_paste(sqe_work *w,sq_bank *b,unsigned p,unsigned t,unsigned start){
    if(!w->clip_valid||p>=SQ_PATTERNS||t>=SQ_TRACKS||start>=SQ_STEPS)return -1;
    unsigned old=w->clip_track?mp_lane_count(b,p,t):0,add=0;
    if(w->clip_track)start=0;
    for(unsigned i=0;i<w->clip_count;i++){
        const sqe_clip_note *a=&w->clip[i];unsigned s=start+a->step;
        if(s>=SQ_STEPS||(!w->clip_track&&s>=b->length[p][t]))return -3;
        if(w->clip_track||!sq_get(b,p,t,s,a->note))add++;
    }
    if(add>SQ_POOL_EVENTS-b->count+old||add>SQ_EVENTS-b->used[p]+old)return -2;
    if(sqe_begin(w,b,p))return -1;
    if(w->clip_track){mp_lane_clear(b,p,t);sq_length(b,p,t,w->clip_length);}
    for(unsigned i=0;i<w->clip_count;i++){
        const sqe_clip_note *a=&w->clip[i];if(sq_put_timed(b,p,t,start+a->step,a->note,a->velocity,a->duration,a->phase)!=1)return rollback(w,b,p);
    }
    sqe_commit(w);return 1;
}
static unsigned rand_next(sqe_work *w){uint32_t x=w->random;x^=x<<13;x^=x>>17;x^=x<<5;w->random=x;return x;}
int sqe_transform(sqe_work *w,sq_bank *b,unsigned p,sqe_selection sel,unsigned action,int value){
    if(!valid(p,sel)||action>SQE_DELETE)return -1;
    if((action==SQE_TRANSPOSE&&(value< -127||value>127))||(action==SQE_VELOCITY&&(value<1||value>200))||(action==SQE_RANDOMIZE&&(value<0||value>126)))return -1;
    if((action==SQE_TRANSPOSE&&!value)||(action==SQE_VELOCITY&&value==100)||(action==SQE_RANDOMIZE&&!value))return 0;
    if(sqe_begin(w,b,p))return -1;
    unsigned n=(w->scratch_size-16u)/5u,changed=0;
    /* Check the complete transformation first. No dropped notes at range
       limits, no overwrites from single-note transposition into another note. */
    for(unsigned i=0;i<n;i++){
        const uint8_t *a=w->scratch+12u+i*5u;
        if(!matches(sel,a[0]&7u,a[1],a[2])||(a[2]>=128u&&action!=SQE_DELETE))continue;
        if(action==SQE_TRANSPOSE){
            int note=(int)a[2]+value;
            if(note<0||note>127||(sq_get(b,p,a[0]&7u,a[1],(unsigned)note)&&!matches(sel,a[0]&7u,a[1],(unsigned)note))){w->scratch_size=0;return -3;}
        }
        changed++;
    }
    if(!changed){w->scratch_size=0;return 0;}
    if(action==SQE_TRANSPOSE||action==SQE_DELETE)for(unsigned i=0;i<n;i++){
        const uint8_t *a=w->scratch+12u+i*5u;
        if((action==SQE_DELETE||a[2]<128u)&&matches(sel,a[0]&7u,a[1],a[2])&&sq_remove(b,p,a[0]&7u,a[1],a[2])!=1)return rollback(w,b,p);
    }
    if(action!=SQE_DELETE)for(unsigned i=0;i<n;i++){
        const uint8_t *a=w->scratch+12u+i*5u;
        if(!matches(sel,a[0]&7u,a[1],a[2])||(a[2]>=128u&&action!=SQE_DELETE))continue;
        int note=a[2],vel=a[3];
        if(action==SQE_TRANSPOSE)note+=value;
        else if(action==SQE_VELOCITY)vel=(vel*value+50)/100;
        else vel+=(int)(rand_next(w)%(unsigned)(2*value+1))-value;
        if(vel<1)vel=1;
        if(vel>127)vel=127;
        if(sq_put_timed(b,p,a[0]&7u,a[1],(unsigned)note,(unsigned)vel,a[4],a[0]>>3)!=1)return rollback(w,b,p);
    }
    sqe_commit(w);return 1;
}
int sqe_duplicate(sqe_work *w,sq_bank *b,unsigned src,unsigned dest){
    if(src>=SQ_PATTERNS||dest>=SQ_PATTERNS||src==dest)return -1;
    int n=mp_encode(b,src,w->scratch,sizeof w->scratch);
    if(n<0)return -1;
    int rc=mp_decode(b,dest,w->scratch,(unsigned)n);w->scratch_size=0;return rc?rc:1;
}
