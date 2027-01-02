/* SPDX-License-Identifier: GPL-3.0-only */
#include "patterns.h"
#include <string.h>
#include "crc32.h"
static unsigned up(unsigned c){return c>='a'&&c<='z'?c-32u:c;}
static int base_ok(const char *s){
    unsigned n=0;while(*s){unsigned c=(uint8_t)*s++;if(++n>8||!((c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'))return 0;}return n!=0;
}
int mp_name(const char *base,char out[13]){
    if(!base_ok(base))return -1;
    unsigned n=(unsigned)strlen(base);memcpy(out,base,n);memcpy(out+n,".MPT",5);return 0;
}
static int listed_file(const char *s,unsigned kind){
    unsigned n=(unsigned)strlen(s);return n>4&&n<=12&&s[n-4]=='.'&&up(s[n-3])=='M'&&up(s[n-2])==(kind==4?'P':kind>=2?'S':'P')&&up(s[n-1])==(kind==4?'R':kind==3?'C':kind==2?'G':'T');
}
static uint32_t generic(const char *s,unsigned kind){
    if(strlen(s)!=12||up(s[0])!=(kind>=4?'T':kind>=2?'S':'P')||up(s[1])!=(kind>=4?'A':kind==3?'C':kind==2?'O':'A')||up(s[2])!=(kind>=4?'K':kind==3?'N':kind==2?'N':'T'))return 0;
    unsigned n=0;for(unsigned i=3;i<8;i++){if(s[i]<'0'||s[i]>'9')return 0;n=n*10u+(unsigned)(s[i]-'0');}return n;
}
int mp_generic(uint32_t highest,char out[9]){
    if(highest>=99999u)return -1;
    memcpy(out,"PAT00000",9);highest++;for(unsigned i=8;i>3;){out[--i]=(char)('0'+highest%10u);highest/=10u;}return 0;
}
/* On-disk order, bounded window; one directory traversal also counts every
 * eligible entry and finds the highest generic name, including corrupt files. */
int mp_list_scan(mf_volume *v,mp_list *l,uint32_t parent,unsigned dirs,uint32_t first){
    memset(l,0,sizeof *l);l->parent=parent;l->dirs=dirs;l->first=first;if(!parent)return 0;
    mf_dir d;mf_entry e;if(mf_open_dir(v,parent,&d))return -1;int rc;
    while((rc=dirs==1?mf_next_dir(&d,&e):mf_next_file(&d,&e))==1){
        if(dirs!=1&&!listed_file(e.name,dirs))continue;
        if(dirs!=1){uint32_t n=generic(e.name,dirs);if(n>l->highest)l->highest=n;}
        if(l->total++>=first&&l->count<MP_ROWS)l->row[l->count++]=e;
    }
    return rc<0?-1:0;
}
int mp_list_focus(mf_volume *v,mp_list *l,uint32_t cluster){
    mf_dir d;mf_entry e;uint32_t at=0;if(!l->parent||mf_open_dir(v,l->parent,&d))return -1;int rc;
    while((rc=l->dirs==1?mf_next_dir(&d,&e):mf_next_file(&d,&e))==1){
        if(l->dirs!=1&&!listed_file(e.name,l->dirs))continue;
        if(e.cluster==cluster){
            if(mp_list_scan(v,l,l->parent,l->dirs,(at/MP_ROWS)*MP_ROWS))return -1;
            l->selected=at-l->first;return l->selected<l->count?0:-1;
        }at++;
    }return -1;
}

static uint32_t get32(const uint8_t *p){return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
unsigned mp_count(const sq_bank *b,unsigned p){
    unsigned n=0;if(p>=SQ_PATTERNS)return 0;
    for(unsigned t=0;t<SQ_TRACKS;t++)for(unsigned s=0;s<SQ_STEPS;s++)
        for(unsigned i=b->head[p][t][s];i;i=b->event[i-1].next)n++;
    return n;
}
void mp_clear(sq_bank *b,unsigned p){
    if(p>=SQ_PATTERNS)return;
    for(unsigned t=0;t<SQ_TRACKS;t++){b->length[p][t]=16;for(unsigned s=0;s<SQ_STEPS;s++){
        while(b->head[p][t][s]){uint16_t i=b->head[p][t][s];sq_note *a=&b->event[i-1u];b->head[p][t][s]=a->next;a->next=b->free;b->free=i;b->count--;b->used[p]--; }
    }}
}
int mp_encode(const sq_bank *b,unsigned p,uint8_t *out,uint32_t cap){
    if(p>=SQ_PATTERNS||cap<16)return -1;
    memcpy(out,"MPT2",4);unsigned n=0,at=12;
    for(unsigned t=0;t<SQ_TRACKS;t++){
        out[4+t]=b->length[p][t];if(!out[4+t]||out[4+t]>SQ_STEPS)return -1;
        for(unsigned s=0;s<SQ_STEPS;s++)for(unsigned i=b->head[p][t][s];i;i=b->event[i-1].next){
            if(i>SQ_POOL_EVENTS||n>=SQ_EVENTS||at+9>cap)return -1;
            const sq_note *a=&b->event[i-1];if(!sq_event_valid(a->note,a->velocity,sq_wire_duration(a),sq_wire_phase(a)))return -1;if(sq_is_auto(a->note))out[3]='3';out[at++]=(uint8_t)(t|(sq_wire_phase(a)<<3));out[at++]=(uint8_t)s;out[at++]=a->note;out[at++]=a->velocity;out[at++]=(uint8_t)sq_wire_duration(a);n++;
        }
    }
    out[10]=(uint8_t)n;out[11]=(uint8_t)(n>>8);uint32_t c=stream_crc32(out,at);
    for(unsigned j=0;j<4;j++)out[at++]=(uint8_t)(c>>(8*j));
    return (int)at;
}
int mp_inspect(const uint8_t *in,uint32_t size,mp_view *view){
    *view=(mp_view){.wire=in};
    if(size<16||size>MP_WIRE_MAX||(memcmp(in,"MPT1",4)&&memcmp(in,"MPT2",4)&&memcmp(in,"MPT3",4)))return -1;
    unsigned legacy=in[3]=='1';
    unsigned n=in[10]|(unsigned)in[11]<<8;
    if(n>SQ_EVENTS||size!=16u+n*5u||stream_crc32(in,size-4)!=get32(in+size-4))return -1;
    for(unsigned t=0;t<SQ_TRACKS;t++)if(!in[4+t]||in[4+t]>SQ_STEPS)return -1;
    unsigned last=0;for(unsigned j=0;j<n;j++){
        const uint8_t *a=in+12+j*5u;
        if((legacy&&(a[0]>>3))||(a[0]&7u)>=SQ_TRACKS||a[1]>=SQ_STEPS||(a[2]>=128u&&in[3]!='3')||!sq_event_valid(a[2],a[3],a[4],a[0]>>3))return -1;
        unsigned t=a[0]&7u,k=(t*SQ_STEPS+a[1])*256u+a[2];if(j&&k<=last)return -1;last=k;
        if(!view->count[t])view->first[t]=(uint16_t)j;
        view->count[t]++;view->mask|=(uint8_t)(1u<<t);
    }return (int)n;
}
int mp_validate(const uint8_t *in,uint32_t size){
    mp_view v;return mp_inspect(in,size,&v);
}
int mp_decode(sq_bank *b,unsigned p,const uint8_t *in,uint32_t size){
    int n=mp_validate(in,size);if(n<0||p>=SQ_PATTERNS)return -1;
    if((unsigned)n>SQ_POOL_EVENTS-b->count+mp_count(b,p))return -2;
    mp_clear(b,p);for(unsigned t=0;t<SQ_TRACKS;t++)b->length[p][t]=in[4+t];
    uint16_t *tail=0;unsigned lane=SQ_TRACKS,step=0;
    for(int j=0;j<n;j++){
        const uint8_t *a=in+12+j*5u;
        if(lane!=(a[0]&7u)||step!=a[1]){lane=a[0]&7u;step=a[1];tail=&b->head[p][lane][step];}
        uint16_t i=b->free;sq_note *event=&b->event[i-1u];b->free=event->next;
        *event=(sq_note){0,a[2],a[3],sq_is_auto(a[2])?(a[4]==2u?SQ_AUTO_LINEAR:0):a[4],(uint8_t)(a[0]>>3)};*tail=i;tail=&event->next;b->count++;b->used[p]++;
    }for(unsigned t=0;t<SQ_TRACKS;t++)sq_auto_relink(b,p,t);return 0;
}
unsigned mp_lane_count(const sq_bank *b,unsigned p,unsigned t){
    if(p>=SQ_STORAGE_PATTERNS||t>=SQ_TRACKS)return 0;
    unsigned n=0;for(unsigned s=0;s<SQ_STEPS;s++)for(unsigned i=b->head[p][t][s];i;i=b->event[i-1u].next)n++;return n;
}
void mp_lane_clear(sq_bank *b,unsigned p,unsigned t){
    if(p>=SQ_STORAGE_PATTERNS||t>=SQ_TRACKS)return;
    for(unsigned s=0;s<SQ_STEPS;s++)while(b->head[p][t][s]){uint16_t i=b->head[p][t][s];sq_note *a=&b->event[i-1u];b->head[p][t][s]=a->next;a->next=b->free;b->free=i;b->count--;b->used[p]--; }
    b->length[p][t]=16;
}
int mp_lane_events(const uint8_t *in,uint32_t size,unsigned t){
    mp_view v;if(t>=SQ_TRACKS||mp_inspect(in,size,&v)<0)return -1;
    return v.count[t];
}
int mp_lane_decode(sq_bank *b,unsigned p,unsigned dest,const uint8_t *in,uint32_t size,unsigned src){
    mp_view v;if(mp_inspect(in,size,&v)<0)return -1;
    return mp_lane_decode_view(b,p,dest,&v,src);
}
int mp_lane_decode_view(sq_bank *b,unsigned p,unsigned dest,const mp_view *v,unsigned src){
    if(src>=SQ_TRACKS||p<SQ_SCENE_FIRST||p>=SQ_STORAGE_PATTERNS||dest>=SQ_TRACKS)return -1;
    const uint8_t *in=v->wire;unsigned n=v->count[src];
    if((unsigned)n>SQ_POOL_EVENTS-b->count+mp_lane_count(b,p,dest))return -2;
    mp_lane_clear(b,p,dest);b->length[p][dest]=in[4+src];
    unsigned first=v->first[src],step=SQ_STEPS;uint16_t *tail=0;
    for(unsigned j=first;j<first+n;j++){
        const uint8_t *a=in+12+j*5u;
        if(step!=a[1]){step=a[1];tail=&b->head[p][dest][step];}
        uint16_t i=b->free;sq_note *event=&b->event[i-1u];b->free=event->next;
        *event=(sq_note){0,a[2],a[3],sq_is_auto(a[2])?(a[4]==2u?SQ_AUTO_LINEAR:0):a[4],(uint8_t)(a[0]>>3)};*tail=i;tail=&event->next;b->count++;b->used[p]++;
    }
    sq_auto_relink(b,p,dest);return 0;
}
static int source(void *ctx,uint32_t off,uint8_t *out,uint32_t n){memcpy(out,(uint8_t *)ctx+off,n);return 0;}
int mp_save(mf_volume *v,uint32_t parent,const char *base,const sq_bank *b,unsigned p,uint8_t *scratch,int replace,mf_entry *e){
    char file[13];if(mp_name(base,file))return -1;
    int n=mp_encode(b,p,scratch,MP_WIRE_MAX);if(n<0)return -1;
    return mf_put(v,parent,file,(uint32_t)n,source,scratch,replace,e);
}
int mp_save_lane(mf_volume *v,uint32_t parent,const char *base,const sq_bank *b,unsigned p,unsigned t,uint8_t *scratch,mf_entry *e){
    char file[13];if(mp_name(base,file)||p>=SQ_PATTERNS||t>=SQ_TRACKS)return -1;
    memcpy(scratch,"MPT2",4);for(unsigned k=0;k<SQ_TRACKS;k++)scratch[4+k]=k==t?b->length[p][t]:16;
    unsigned n=0,at=12;
    for(unsigned s=0;s<SQ_STEPS;s++)for(unsigned i=b->head[p][t][s];i;i=b->event[i-1u].next){
        if(n>=SQ_EVENTS)return -1;
        const sq_note *a=&b->event[i-1u];if(!sq_event_valid(a->note,a->velocity,sq_wire_duration(a),sq_wire_phase(a)))return -1;if(sq_is_auto(a->note))scratch[3]='3';scratch[at++]=(uint8_t)(t|(sq_wire_phase(a)<<3));scratch[at++]=(uint8_t)s;scratch[at++]=a->note;scratch[at++]=a->velocity;scratch[at++]=(uint8_t)sq_wire_duration(a);n++;
    }
    scratch[10]=(uint8_t)n;scratch[11]=(uint8_t)(n>>8);uint32_t c=stream_crc32(scratch,at);for(unsigned j=0;j<4;j++)scratch[at++]=(uint8_t)(c>>(8*j));
    return mf_put(v,parent,file,at,source,scratch,0,e);
}
/* SAVE AS copies every bank, including empty banks, before manifest publish. */
int mp_copy_banks(mf_volume *v,uint32_t src,uint32_t dst){
    mf_entry root,to,bank,dir,e,copied;int rc=mf_find_dir(v,src,"PATTERNS",&root);if(rc<=0)return rc;
    if(mf_mkdir(v,dst,"PATTERNS",&to))return -1;
    mf_dir d;if(mf_open_dir(v,root.cluster,&d))return -1;
    while((rc=mf_next_dir(&d,&bank))==1){
        if(mf_mkdir(v,to.cluster,bank.name,&dir))return -1;
        mf_dir f;if(mf_open_dir(v,bank.cluster,&f))return -1;
        int r;while((r=mf_next_file(&f,&e))==1)if(listed_file(e.name,0)&&mf_mut_copy(v,bank.cluster,&e,dir.cluster,e.name,0,&copied,0,0))return -1;
        if(r<0)return -1;
    }return rc<0?-1:0;
}
