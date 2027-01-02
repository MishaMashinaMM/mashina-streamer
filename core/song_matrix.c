/* SPDX-License-Identifier: GPL-3.0-only */
#include "song_matrix.h"
#include <string.h>

static unsigned many(unsigned m){return m&&(m&(m-1u));}
static int ref_valid(const sm_ref *r){
    char file[13];
    if(!r->mask)return !r->bank[0]&&!r->name[0];
    return !(r->mask&~SM_ALL_TRACKS)&&!r->bank[8]&&!r->name[8]&&
        !mp_name(r->bank,file)&&!mp_name(r->name,file);
}
void sm_row_init(sm_row *r,unsigned steps){
    memset(r,0,sizeof *r);r->repeat=1;r->steps=(uint8_t)(steps&&steps<=SG_ROW_STEPS_MAX?steps:16u);
}
int sm_ref_from_pattern(sm_ref *out,const char *bank,const char *name,const uint8_t *wire,uint32_t len){
    mp_view v;if(mp_inspect(wire,len,&v)<=0)return SM_INVALID;
    char file[13];if(mp_name(bank,file)||mp_name(name,file))return SM_INVALID;
    sm_ref r={0};memcpy(r.bank,bank,strlen(bank));memcpy(r.name,name,strlen(name));r.mask=v.mask;
    *out=r;return SM_OK;
}
int sm_is_multi(const sm_row *r){return many(r->cell[0].mask)!=0;}
int sm_row_valid(const sm_row *r){
    if(!r->repeat||r->repeat>99||!r->steps||r->layer>SM_LAYER||(r->once&~127u))return 0;
    unsigned multi=sm_is_multi(r);
    for(unsigned t=0;t<SQ_TRACKS;t++){
        const sm_ref *p=&r->cell[t];
        if(!ref_valid(p)||(t&&many(p->mask))||(multi&&t&&p->mask))return 0;
    }
    return 1;
}
int sm_assign(sm_row *r,unsigned target,const sm_ref *p,int confirm){
    if(!sm_row_valid(r)||target<1||target>SQ_TRACKS||(p&&(!p->mask||!ref_valid(p))))return SM_INVALID;
    unsigned t=target-1u;
    if(!p){if(sm_is_multi(r))memset(r->cell,0,sizeof r->cell);else memset(&r->cell[t],0,sizeof r->cell[t]);return SM_OK;}
    sm_ref candidate=*p; /* callers may pass a reference inside this row */
    if(many(candidate.mask)){
        if(!sm_is_multi(r)&&!confirm){
            for(unsigned i=0;i<SQ_TRACKS;i++)if(r->cell[i].mask)return SM_CONFLICT;
        }
        memset(r->cell,0,sizeof r->cell);r->cell[0]=candidate;
    }else{
        if(sm_is_multi(r)){
            if(!confirm)return SM_CONFLICT;
            memset(r->cell,0,sizeof r->cell);
        }
        r->cell[t]=candidate;
    }
    return SM_OK;
}
const sm_ref *sm_source(const sm_row *r,unsigned dest,unsigned *lane){
    if(dest>=SQ_TRACKS)return 0;
    const sm_ref *p=&r->cell[sm_is_multi(r)?0u:dest];
    if(sm_is_multi(r)){
        if(!(p->mask&(1u<<dest)))return 0;
        *lane=dest;
    }else{
        if(!p->mask)return 0;
        *lane=0;while(!(p->mask&(1u<<*lane)))++*lane;
    }
    return p;
}
static int row_action(unsigned action){return action<=SM_TOGGLE;}
static int binding_valid(const sm_binding *b){
    if(b->action>SM_STOP_ALL||b->target>SQ_TRACKS)return 0;
    if(!row_action(b->action)&&(b->row|| (b->action==SM_STOP_TRACK?!b->target:b->target)))return 0;
    if(b->kind==SM_LOCAL)return b->a<SG_BANKS&&b->b<SG_KEYS&&!b->c;
    return b->kind==SM_CC&&b->a<16&&b->b<128&&b->c<128;
}
int sm_insert(sm_song *s,unsigned at,int duplicate){
    if(at>s->count||s->count>=s->capacity||s->count>=SG_ROWS||(duplicate&&!at))return SM_INVALID;
    sm_row row;
    if(duplicate)row=s->row[at-1u];
    else sm_row_init(&row,at?s->row[at-1u].steps:16u);
    /* Move existing trigger identities, but do not copy any to new row. */
    for(unsigned i=s->count;i>at;i--)s->row[i]=s->row[i-1u];
    s->row[at]=row;s->count++;
    for(unsigned i=0;i<s->bindings;i++)if(row_action(s->binding[i].action)&&s->binding[i].row>=at)s->binding[i].row++;
    return SM_OK;
}
int sm_forget(sm_song *s,unsigned index){
    if(index>=s->bindings)return SM_INVALID;
    for(unsigned i=index+1;i<s->bindings;i++)s->binding[i-1u]=s->binding[i];
    --s->bindings;return SM_OK;
}
int sm_delete(sm_song *s,unsigned at){
    if(at>=s->count)return SM_INVALID;
    for(unsigned i=at+1;i<s->count;i++)s->row[i-1u]=s->row[i];
    --s->count;memset(&s->row[s->count],0,sizeof s->row[0]);
    for(unsigned i=0;i<s->bindings;){
        sm_binding *b=&s->binding[i];
        if(!row_action(b->action)){i++;continue;}
        if(b->row==at){sm_forget(s,i);continue;}
        if(b->row>at)b->row--;
        i++;
    }return SM_OK;
}
int sm_move(sm_song *s,unsigned from,unsigned to){
    if(from>=s->count||to>=s->count)return SM_INVALID;
    sm_row r=s->row[from];
    if(from<to)for(unsigned i=from;i<to;i++)s->row[i]=s->row[i+1u];
    else for(unsigned i=from;i>to;i--)s->row[i]=s->row[i-1u];
    s->row[to]=r;
    for(unsigned i=0;i<s->bindings;i++){
        sm_binding *b=&s->binding[i];if(!row_action(b->action))continue;
        if(b->row==from)b->row=(uint8_t)to;
        else if(from<to&&b->row>from&&b->row<=to)b->row--;
        else if(from>to&&b->row>=to&&b->row<from)b->row++;
    }return SM_OK;
}
static int same_input(const sm_binding *b,const sm_binding *a){
    return b->kind==a->kind&&b->a==a->a&&b->b==a->b&&b->c==a->c;
}
static int same_target(const sm_binding *b,const sm_binding *a){
    return b->kind==a->kind&&b->row==a->row&&b->target==a->target&&b->action==a->action;
}
int sm_learn(sm_song *s,const sm_binding *arg,int replace){
    sm_binding a=*arg;
    if(!binding_valid(&a))return SM_INVALID;
    if(row_action(a.action)){
        if(a.row>=s->count||a.row>=SM_LIVE_ROWS)return SM_INVALID;
        const sm_row *r=&s->row[a.row];
        if(sm_is_multi(r))a.target=SM_ROW_TARGET;
        if(a.target&&!r->cell[a.target-1u].mask)return SM_INVALID;
    }
    unsigned target=s->bindings,input=s->bindings;
    for(unsigned i=0;i<s->bindings;i++){
        if(same_target(&s->binding[i],&a))target=i;
        if(same_input(&s->binding[i],&a))input=i;
    }
    if(input<s->bindings&&input!=target&&!replace)return SM_CONFLICT;
    if(target<s->bindings){
        s->binding[target]=a;
        if(input<s->bindings&&input!=target)sm_forget(s,input);
        return SM_OK;
    }
    if(input<s->bindings){s->binding[input]=a;return SM_OK;}
    if(s->bindings>=s->binding_capacity)return SM_FULL;
    s->binding[s->bindings++]=a;return SM_OK;
}
const sm_binding *sm_lookup(const sm_song *s,unsigned kind,unsigned a,unsigned b,unsigned c){
    if(kind>SM_CC||a>127||b>127||c>127)return 0;
    sm_binding key={.kind=(uint8_t)kind,.a=(uint8_t)a,.b=(uint8_t)b,.c=(uint8_t)c};
    for(unsigned i=0;i<s->bindings;i++){
        const sm_binding *p=&s->binding[i];
        if(row_action(p->action)&&(p->row>=s->count||p->row>=SM_LIVE_ROWS))continue;
        if(same_input(p,&key))return p;
    }return 0;
}
void sm_active_init(sm_active *a){memset(a->origin,SM_INACTIVE,sizeof a->origin);}
int sm_make_plan(const sm_song *s,const sm_active *active,unsigned row,unsigned target,unsigned action,sm_plan *out){
    sm_plan p={0};
    if(action==SM_STOP_ALL)p.stop=SM_ALL_TRACKS;
    else if(action==SM_STOP_TRACK){
        if(!target||target>SQ_TRACKS)return SM_INVALID;
        p.stop=(uint8_t)(1u<<(target-1u));
    }else{
        if(action>SM_TOGGLE||row>=s->count||row>=SM_LIVE_ROWS||target>SQ_TRACKS)return SM_INVALID;
        const sm_row *r=&s->row[row];if(!sm_row_valid(r))return SM_INVALID;
        if(sm_is_multi(r))target=SM_ROW_TARGET;
        unsigned scope=target?(1u<<(target-1u)):SM_ALL_TRACKS,owned=0;
        for(unsigned t=0;t<SQ_TRACKS;t++)if((scope&(1u<<t))&&active->origin[t]==row)owned|=1u<<t;
        if(action==SM_STOP||(action==SM_TOGGLE&&owned))p.stop=(uint8_t)owned;
        else{
            for(unsigned t=0;t<SQ_TRACKS;t++){
                unsigned lane,bit=1u<<t;
                if((scope&bit)&&sm_source(r,t,&lane)){
                    p.launch|=(uint8_t)bit;
                    if(r->once&(1u<<target))p.once|=(uint8_t)bit;
                }
            }
            /* An empty cell is never an implicit track stop. Empty tracks
             * stop only when launching an entire REPLACE row. */
            if(!target&&r->layer==SM_REPLACE)p.stop=(uint8_t)(SM_ALL_TRACKS&~p.launch);
            if(target&&!p.launch)return SM_INVALID;
            p.row=(uint8_t)row;
        }
    }
    *out=p;return SM_OK;
}
void sm_commit(sm_active *a,const sm_plan *p){
    for(unsigned t=0;t<SQ_TRACKS;t++){
        unsigned bit=1u<<t;
        if(p->stop&bit)a->origin[t]=SM_INACTIVE;
        if(p->launch&bit)a->origin[t]=p->row;
    }
}
void sm_finished(sm_active *a,unsigned track,unsigned origin){
    if(track<SQ_TRACKS&&a->origin[track]==origin)a->origin[track]=SM_INACTIVE;
}
void sm_active_from_transport(sm_active *a,const sq_transport *q){
    sm_active_init(a);
    if(!q->scene)return;
    for(unsigned t=0;t<SQ_TRACKS;t++)if((q->scene_active&(1u<<t))&&q->scene_key[t]<SM_LIVE_ROWS)
        a->origin[t]=q->scene_key[t];
}
int sm_queue_plan(sq_transport *q,const sm_plan *p,const uint8_t slots[SQ_TRACKS],unsigned division){
    unsigned mask=p->launch|p->stop;
    if((mask&~SM_ALL_TRACKS)||(p->launch&p->stop)||(p->once&~p->launch)||
        (p->launch&&p->row>=SM_LIVE_ROWS))return SM_INVALID;
    if(!mask)return SM_OK;
    uint8_t keys[SQ_TRACKS];
    for(unsigned t=0;t<SQ_TRACKS;t++)keys[t]=(p->launch&(1u<<t))?p->row:SQ_SCENE_STOP;
    return sq_scene_request(q,mask,slots,keys,p->once,division);
}
static int stage_safe(const sq_transport *q,unsigned slot){
    return slot<2&&q->bank&&!q->scene&&
        !(q->running&&q->pattern==SQ_SCENE_FIRST+slot)&&
        !(q->armed&&q->queued==SQ_SCENE_FIRST+slot);
}
void sm_stage_discard(sm_stage *s,sq_bank *b,const sq_transport *q){
    if(s->valid&&stage_safe(q,s->slot))for(unsigned t=0;t<SQ_TRACKS;t++)mp_lane_clear(b,SQ_SCENE_FIRST+s->slot,t);
    s->valid=s->ready=s->wanted=0;
}
int sm_stage_begin(sm_stage *s,sq_bank *b,const sq_transport *q,const sm_row *r,unsigned slot){
    if(q->bank!=b||!stage_safe(q,slot)||!sm_row_valid(r))return SM_INVALID;
    *s=(sm_stage){.slot=(uint8_t)slot,.valid=1};
    unsigned p=SQ_SCENE_FIRST+slot;
    for(unsigned t=0;t<SQ_TRACKS;t++){
        unsigned lane;mp_lane_clear(b,p,t);
        if(sm_source(r,t,&lane))s->wanted|=(uint8_t)(1u<<t);
        else sq_length(b,p,t,1); /* empty tracks do not extend the row */
    }return SM_OK;
}
int sm_stage_feed(sm_stage *s,sq_bank *b,const sq_transport *q,const sm_row *r,unsigned dest,const uint8_t *wire,unsigned len){
    if(!s->valid||q->bank!=b||!stage_safe(q,s->slot)||dest>=SQ_TRACKS||!(s->wanted&(1u<<dest)))return SM_INVALID;
    mp_view v;if(mp_inspect(wire,len,&v)<0){sm_stage_discard(s,b,q);return SM_INVALID;}
    return sm_stage_feed_view(s,b,q,r,dest,&v);
}
unsigned sm_stage_source_targets(const sm_stage *s,const sm_row *r,unsigned dest){
    unsigned lane;const sm_ref *source=sm_source(r,dest,&lane);
    if(!source)return 0;
    if(sm_is_multi(r))return s->wanted&~s->ready;
    unsigned targets=0;
    for(unsigned t=0;t<SQ_TRACKS;t++)if((s->wanted&~s->ready)&(1u<<t)){
        const sm_ref *ref=sm_source(r,t,&lane);
        if(ref&&ref->mask==source->mask&&!strcmp(ref->bank,source->bank)&&!strcmp(ref->name,source->name))targets|=1u<<t;
    }
    return targets;
}
int sm_stage_feed_view(sm_stage *s,sq_bank *b,const sq_transport *q,const sm_row *r,unsigned dest,const mp_view *v){
    if(!s->valid||q->bank!=b||!stage_safe(q,s->slot)||dest>=SQ_TRACKS||!(s->wanted&(1u<<dest)))return SM_INVALID;
    unsigned lane;const sm_ref *ref=sm_source(r,dest,&lane);
    if(!ref||!ref_valid(ref)||!v->mask||v->mask!=ref->mask){
        sm_stage_discard(s,b,q);return SM_INVALID;
    }
    unsigned p=SQ_SCENE_FIRST+s->slot,targets=sm_stage_source_targets(s,r,dest);
    for(unsigned t=0;t<SQ_TRACKS;t++)if(targets&(1u<<t)){
        unsigned source_lane;sm_source(r,t,&source_lane);
        int rc=mp_lane_decode_view(b,p,t,v,source_lane);
        if(rc){sm_stage_discard(s,b,q);return rc==SM_CONFLICT?SM_FULL:SM_INVALID;}
        s->ready|=(uint8_t)(1u<<t);
    }return SM_OK;
}
int sm_stage_queue(sm_stage *s,sq_transport *q,const sm_row *r,unsigned division,unsigned chain){
    if(!s->valid||s->ready!=s->wanted||!sm_row_valid(r)||!stage_safe(q,s->slot))return SM_INVALID;
    int rc=sq_request_staged_cycle(q,SQ_SCENE_FIRST+s->slot,division,r->steps,r->repeat,chain);
    if(!rc)s->valid=0;
    return rc;
}
int sm_row_encode(const sm_row *r,uint8_t *out,unsigned cap){
    if(!sm_row_valid(r)||cap<4)return SM_INVALID;
    unsigned n=4;for(unsigned t=0;t<SQ_TRACKS;t++)if(r->cell[t].mask)n+=20;
    if(cap<n)return SM_FULL;
    out[0]=r->repeat;out[1]=r->steps;out[2]=r->layer;out[3]=r->once;
    unsigned at=4;
    for(unsigned t=0;t<SQ_TRACKS;t++){
        const sm_ref *p=&r->cell[t];if(!p->mask)continue;
        out[at++]=(uint8_t)t;out[at++]=p->mask;
        memcpy(out+at,p->bank,9);at+=9;memcpy(out+at,p->name,9);at+=9;
    }return (int)n;
}
int sm_row_decode(sm_row *dest,const uint8_t *in,unsigned len){
    if(len<4||len>SM_ROW_WIRE_MAX||(len-4u)%20u)return SM_INVALID;
    sm_row r={0};r.repeat=in[0];r.steps=in[1];r.layer=in[2];r.once=in[3];unsigned prev=0;
    for(unsigned at=4;at<len;at+=20){
        unsigned t=in[at];
        if(t>=SQ_TRACKS||(at>4&&t<=prev)||!in[at+1])return SM_INVALID;
        sm_ref *p=&r.cell[t];p->mask=in[at+1];memcpy(p->bank,in+at+2,9);memcpy(p->name,in+at+11,9);prev=t;
    }
    if(!sm_row_valid(&r))return SM_INVALID;
    *dest=r;return SM_OK;
}
int sm_binding_encode(const sm_binding *b,uint8_t *out,unsigned cap){
    if(!binding_valid(b)||cap<SM_BIND_WIRE_SIZE)return SM_INVALID;
    out[0]=b->row;out[1]=b->target;out[2]=b->action;out[3]=b->kind;
    out[4]=b->a;out[5]=b->b;out[6]=b->c;return SM_BIND_WIRE_SIZE;
}
int sm_binding_decode(sm_binding *dest,const uint8_t *in,unsigned len){
    if(len!=SM_BIND_WIRE_SIZE)return SM_INVALID;
    sm_binding b={in[0],in[1],in[2],in[3],in[4],in[5],in[6]};
    if(!binding_valid(&b))return SM_INVALID;
    *dest=b;return SM_OK;
}
_Static_assert(sizeof(sm_binding)==SM_BIND_WIRE_SIZE,"compact trigger");
_Static_assert(sizeof(sm_row)==118u,"row storage estimate");
