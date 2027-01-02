/* SPDX-License-Identifier: GPL-3.0-only */
#include "song.h"
#include <string.h>
static int valid_name(const char *s){char file[13];return mp_name(s,file)==0;}
void sg_init(sg_song *s){memset(s,0,sizeof *s);s->quant=2;s->channel=15;s->base=53;}
int sg_add(sg_song *s,const char *bank,const char *filename,unsigned repeat){
    unsigned n=(unsigned)strlen(filename);
    if(s->count>=SG_ROWS||!valid_name(bank)||!repeat||repeat>99||n<5||n>12)return -1;
    char base[9]={0},file[13];memcpy(base,filename,n-4);if(mp_name(base,file)||strcmp(file,filename))return -1;
    sg_row *r=&s->row[s->count++];memset(r,0,sizeof *r);memcpy(r->bank,bank,strlen(bank));memcpy(r->name,base,n-4);r->repeat=(uint8_t)repeat;return 0;
}
int sg_repeat_last(sg_song *s){
    if(!s->count||s->count>=SG_ROWS)return -1;
    s->row[s->count]=s->row[s->count-1u];s->count++;return 0;
}
int sg_replace(sg_song *s,unsigned row,const char *bank,const char *filename,unsigned steps){
    if(row>=s->count||!valid_name(bank)||!steps||steps>SG_ROW_STEPS_MAX)return -1;
    unsigned n=(unsigned)strlen(filename);char base[9]={0},file[13];
    if(n<5||n>12)return -1;
    memcpy(base,filename,n-4);if(mp_name(base,file)||strcmp(file,filename))return -1;
    sg_row *r=&s->row[row];memset(r->bank,0,9);memcpy(r->bank,bank,strlen(bank));memcpy(r->name,base,9);r->steps=(uint8_t)steps;return 0;
}
int sg_remove(sg_song *s,unsigned row){
    if(row>=s->count)return -1;
    for(unsigned i=row+1;i<s->count;i++)s->row[i-1]=s->row[i];
    s->count--;memset(&s->row[s->count],0,sizeof s->row[0]);
    for(unsigned b=0;b<SG_BANKS;b++)for(unsigned k=0;k<SG_KEYS;k++){
        uint16_t *v=&s->key[b][k];if(*v==row+1)*v=0;else if(*v>row+1)(*v)--;
    }
    return 0;
}
int sg_move(sg_song *s,unsigned row,unsigned to){
    if(row>=s->count||to>=s->count)return -1;
    sg_row saved=s->row[row];
    if(row<to)for(unsigned i=row;i<to;i++)s->row[i]=s->row[i+1];
    else for(unsigned i=row;i>to;i--)s->row[i]=s->row[i-1];
    s->row[to]=saved;
    for(unsigned b=0;b<SG_BANKS;b++)for(unsigned k=0;k<SG_KEYS;k++){
        uint16_t *v=&s->key[b][k];if(*v==row+1)*v=(uint16_t)(to+1);
        else if(row<to&&*v>row+1&&*v<=to+1)(*v)--;
        else if(row>to&&*v>=to+1&&*v<row+1)(*v)++;
    }
    return 0;
}
int sg_assign(sg_song *s,unsigned bank,unsigned key,unsigned row){
    if(bank>=SG_BANKS||key>=SG_KEYS||row>s->count)return -1;
    s->key[bank][key]=(uint16_t)(row==s->count?0:row+1);return 0;
}
static unsigned is_black(unsigned k){unsigned n=(53u+k)%12u;return n==1||n==3||n==6||n==8||n==10;}
int sg_key(unsigned physical,unsigned *black,unsigned *idx){
    if(physical>=SG_PHYSICAL)return -1;
    *black=is_black(physical);*idx=0;
    for(unsigned i=0;i<physical;i++)if(is_black(i)==*black)(*idx)++;
    return 0;
}
unsigned sg_physical(unsigned black,unsigned idx){
    static const uint8_t white[]={0,2,4,6,7,9,11,12,14,16,18,19,21,23,24,26};
    static const uint8_t dark[]={1,3,5,8,10,13,15,17,20,22,25};
    return black?(idx<SG_BANKS?dark[idx]:SG_PHYSICAL):(idx<SG_KEYS?white[idx]:SG_PHYSICAL);
}
unsigned sg_division_meter(unsigned quant,unsigned beats,unsigned unit){unsigned bar=sq_bar_ticks(beats,unit);return quant==0?0u:quant==1?sq_beat_ticks(unit):quant<=4?bar<<(quant-2u):bar;}
unsigned sg_division(unsigned quant){return sg_division_meter(quant,4,4); }
unsigned sg_ticks_meter(const sq_bank *b,unsigned pattern,unsigned repeats,unsigned bar){
    unsigned longest=1;for(unsigned t=0;t<SQ_TRACKS;t++)if(b->length[pattern][t]>longest)longest=b->length[pattern][t];
    return sq_round_bar(longest,bar)*repeats;
}
unsigned sg_ticks(const sq_bank *b,unsigned pattern,unsigned repeats){return sg_ticks_meter(b,pattern,repeats,SQ_BAR);}
static uint32_t crc(const uint8_t *p,uint32_t n){
    uint32_t c=~0u;while(n--){c^=*p++;for(unsigned j=0;j<8;j++)c=(c>>1)^(0xedb88320u&(0u-(c&1u)));}return ~c;
}
static unsigned get16(const uint8_t *p){return p[0]|(unsigned)p[1]<<8;}
static void put16(uint8_t *p,unsigned v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static uint32_t get32(const uint8_t *p){return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static int settings(unsigned count,unsigned quant,unsigned once,unsigned channel,unsigned base){return count<=SG_ROWS&&quant<5&&once<=1&&channel<=15&&base<=101;}
int sg_encode(const sg_song *s,uint8_t *out,uint32_t cap){
    if(!settings(s->count,s->quant,s->once,s->channel,s->base))return -1;
    unsigned stride=19u;for(unsigned i=0;i<s->count;i++)if(s->row[i].steps){stride=20u;break;}
    unsigned size=SG_WIRE_BASE+s->count*stride;if(cap<size)return -1;
    memset(out,0,size);memcpy(out,stride==20u?"MSG3":"MSG1",4);put16(out+4,s->count);
    out[6]=s->quant;out[7]=s->once;out[8]=s->channel;out[9]=s->base;
    unsigned at=12;for(unsigned b=0;b<SG_BANKS;b++)for(unsigned k=0;k<SG_KEYS;k++){
        unsigned v=s->key[b][k];if(v>s->count)return -1;put16(out+at,v);at+=2;
    }
    for(unsigned i=0;i<s->count;i++){
        const sg_row *r=&s->row[i];
        if(r->bank[8]||r->name[8]||!valid_name(r->bank)||!valid_name(r->name)||!r->repeat||r->repeat>99)return -1;
        memcpy(out+at,r->bank,9);memcpy(out+at+9,r->name,9);out[at+18]=r->repeat;if(stride==20u)out[at+19]=r->steps;at+=stride;
    }
    uint32_t c=crc(out,at);for(unsigned j=0;j<4;j++)out[at++]=(uint8_t)(c>>(8*j));return (int)size;
}
static int sg_decode_rows(sg_song *s,const uint8_t *in,uint32_t size,unsigned stride){
    if(size<12u+SG_BANKS*SG_KEYS*2u+4u||size>SG_WIRE_MAX)return -1;
    unsigned count=get16(in+4);
    if(!settings(count,in[6],in[7],in[8],in[9])||size!=SG_WIRE_BASE+count*stride)return -1;
    unsigned at=12;
    for(unsigned i=0;i<SG_BANKS*SG_KEYS;i++,at+=2)if(get16(in+at)>count)return -1;
    for(unsigned i=0;i<count;i++,at+=stride)if(in[at+8]||in[at+17]||!valid_name((const char *)in+at)||!valid_name((const char *)in+at+9)||!in[at+18]||in[at+18]>99)return -1;
    sg_init(s);s->count=(uint16_t)count;s->quant=in[6];s->once=in[7];s->channel=in[8];s->base=in[9];
    at=12;for(unsigned b=0;b<SG_BANKS;b++)for(unsigned k=0;k<SG_KEYS;k++,at+=2)s->key[b][k]=(uint16_t)get16(in+at);
    for(unsigned i=0;i<count;i++,at+=stride){memcpy(s->row[i].bank,in+at,9);memcpy(s->row[i].name,in+at+9,9);s->row[i].repeat=in[at+18];if(stride==20u)s->row[i].steps=in[at+19];}
    return 0;
}
int sg_decode(sg_song *s,const uint8_t *in,uint32_t size){
    if(size<SG_WIRE_BASE||size>SG_WIRE_MAX||(memcmp(in,"MSG1",4)&&memcmp(in,"MSG3",4))||in[10]||in[11]||crc(in,size-4)!=get32(in+size-4))return -1;
    return sg_decode_rows(s,in,size,in[3]=='3'?20u:19u);
}
/* Resolve portable names only while the file system is idle. Invalid
 * references remain empty, never use stale clusters after a rename. */
int sg_resolve(mf_volume *v,uint32_t root,const sg_song *s,sg_index *refs){
    unsigned missing=0;memset(refs,0,sizeof *refs);
    for(unsigned i=0;i<s->count;i++){
        const sg_row *r=&s->row[i];mf_entry bank,e;char file[13];
        unsigned j=0;for(;j<i;j++)if(!strcmp(s->row[j].bank,r->bank)&&!strcmp(s->row[j].name,r->name)){refs->parent[i]=refs->parent[j];refs->cluster[i]=refs->cluster[j];refs->size[i]=refs->size[j];break;}
        if(j<i){if(!refs->cluster[i])missing++;continue;}
        int rc=root?mf_find_dir(v,root,r->bank,&bank):0;if(rc<0)return -1;
        if(!rc||mp_name(r->name,file)){missing++;continue;}
        rc=mf_find_file(v,bank.cluster,file,&e);if(rc<0)return -1;
        if(!rc||e.size<16||e.size>MP_WIRE_MAX){missing++;continue;}
        refs->parent[i]=bank.cluster;refs->cluster[i]=e.cluster;refs->size[i]=(uint16_t)e.size;
    }return (int)missing;
}
static int source(void *ctx,uint32_t off,uint8_t *out,uint32_t n){memcpy(out,(uint8_t *)ctx+off,n);return 0;}
static int song_name(const char *name,char out[13]){if(mp_name(name,out))return -1;memcpy(out+strlen(out)-3,"MSG",3);return 0;}
int sg_save(mf_volume *v,uint32_t parent,const char *name,const sg_song *s,uint8_t *scratch,int replace,mf_entry *e){
    char file[13];if(song_name(name,file))return -1;
    int n=sg_encode(s,scratch,SG_WIRE_MAX);return n<0?-1:mf_put(v,parent,file,(uint32_t)n,source,scratch,replace,e);
}
int sg_copy_files(mf_volume *v,uint32_t source_dir,uint32_t dest){
    mf_entry root,to,e,copied;int rc=mf_find_dir(v,source_dir,"SONGS",&root);if(rc<=0)return rc;
    if(mf_mkdir(v,dest,"SONGS",&to))return -1;
    mf_dir d;if(mf_open_dir(v,root.cluster,&d))return -1;
    while((rc=mf_next_file(&d,&e))==1){unsigned n=(unsigned)strlen(e.name);
        if(n>4&&n<=12&&!strcmp(e.name+n-4,".MSG")&&mf_mut_copy(v,root.cluster,&e,to.cluster,e.name,0,&copied,0,0))return -1;
    }return rc<0?-1:0;
}

#include "macros.h"
unsigned sg_motion_step(const sq_note *a){return a->note|((unsigned)a->duration<<8)|((unsigned)(a->phase&127u)<<16);}
static unsigned motion_value_valid(unsigned key,unsigned value){return key<SG_AUTO_KEYS&&(value==SG_AUTO_RELEASE||value<=cc_specs[key%SQ_AUTO_TARGETS].max);}
const sq_note *sg_motion_get(const sg_motion *m,const sq_bank *b,unsigned key,unsigned step){
    if(key>=SG_AUTO_KEYS)return 0;
    for(unsigned i=m->head[key];i;i=b->event[i-1u].next){const sq_note *a=&b->event[i-1u];unsigned at=sg_motion_step(a);if(at==step)return a;if(at>step)break;}return 0;
}
int sg_motion_put_cursor(sg_motion *m,sq_bank *b,unsigned key,unsigned step,unsigned value,unsigned linear,uint16_t *cursor){
    if(!motion_value_valid(key,value)||step>SG_AUTO_MAX_STEP||linear>1||(value==SG_AUTO_RELEASE&&linear))return -1;
    uint16_t *link=&m->head[key];
    if(cursor&&*cursor){sq_note *old=&b->event[*cursor-1u];unsigned at=sg_motion_step(old);
        if(at==step){old->velocity=(uint8_t)value;old->phase=(uint8_t)((old->phase&127u)|(linear<<7));return 1;}
        if(at<step)link=&old->next;
    }
    while(*link&&sg_motion_step(&b->event[*link-1u])<step)link=&b->event[*link-1u].next;
    if(!*link||sg_motion_step(&b->event[*link-1u])!=step){
        if(!b->free)return 0;
        uint16_t i=b->free;b->free=b->event[i-1u].next;b->event[i-1u].next=*link;*link=i;b->count++;m->count++;
    }
    sq_note *a=&b->event[*link-1u];a->note=(uint8_t)step;a->duration=(uint8_t)(step>>8);a->phase=(uint8_t)((step>>16)|(linear<<7));a->velocity=(uint8_t)value;if(cursor)*cursor=*link;return 1;
}
int sg_motion_put(sg_motion *m,sq_bank *b,unsigned key,unsigned step,unsigned value,unsigned linear){return sg_motion_put_cursor(m,b,key,step,value,linear,0);}
unsigned sg_motion_clear(sg_motion *m,sq_bank *b,unsigned first,unsigned last,unsigned step){
    unsigned removed=0;if(last>SG_AUTO_KEYS)last=SG_AUTO_KEYS;
    for(unsigned k=first;k<last;k++){
        uint16_t *link=&m->head[k];
        while(*link){
            uint16_t i=*link;sq_note *a=&b->event[i-1u];
            if(step!=UINT32_MAX&&sg_motion_step(a)!=step){link=&a->next;continue;}
            *link=a->next;a->next=b->free;b->free=i;b->count--;m->count--;removed++;
        }
    }return removed;
}
int sg_motion_encode(const sg_song *s,const sg_motion *m,const sq_bank *b,uint8_t *out,uint32_t cap){
    int n=sg_encode(s,out,cap);if(n<0||!m->count)return n;
    unsigned at=(unsigned)n-4u;if(cap<at+5u*m->count+4u)return -1;
    if(out[3]!='3')memcpy(out,"MSG2",4);
    put16(out+10,m->count);
    unsigned count=0;
    for(unsigned k=0;k<SG_AUTO_KEYS;k++)for(unsigned i=m->head[k];i;i=b->event[i-1u].next){
        if(count++>=m->count)return -1;
        const sq_note *a=&b->event[i-1u];out[at++]=(uint8_t)k;out[at++]=a->note;out[at++]=a->duration;out[at++]=a->phase;out[at++]=a->velocity;
    }
    if(count!=m->count)return -1;
    uint32_t c=crc(out,at);for(unsigned j=0;j<4;j++)out[at++]=(uint8_t)(c>>(8*j));return (int)at;
}
int sg_motion_decode(sg_song *s,sg_motion *m,sq_bank *b,const uint8_t *in,uint32_t size){
    if(size>=SG_WIRE_BASE&&(!memcmp(in,"MSG1",4)||(!memcmp(in,"MSG3",4)&&!get16(in+10)))){
        if(sg_decode(s,in,size))return -1;
        sg_motion_clear(m,b,0,SG_AUTO_KEYS,UINT32_MAX);return 0;
    }
    if(size<SG_WIRE_BASE||size>SG_MOTION_MAX||(memcmp(in,"MSG2",4)&&memcmp(in,"MSG3",4))||crc(in,size-4)!=get32(in+size-4))return -1;
    unsigned stride=in[3]=='3'?20u:19u;
    unsigned rows=get16(in+4),count=get16(in+10),at=SG_WIRE_BASE-4u+rows*stride;
    if(rows>SG_ROWS||!count||count>SQ_POOL_EVENTS-b->count+m->count||size!=at+5u*count+4u)return -1;
    unsigned prev_key=0,prev_step=0;
    for(unsigned j=0;j<count;j++){
        const uint8_t *a=in+at+5u*j;unsigned k=a[0],step=a[1]|((unsigned)a[2]<<8)|((unsigned)(a[3]&127u)<<16);
        if(!motion_value_valid(k,a[4])||(a[4]==SG_AUTO_RELEASE&&(a[3]&128u))||(j&&(k<prev_key||(k==prev_key&&step<=prev_step))))return -1;
        prev_key=k;prev_step=step;
    }
    if(sg_decode_rows(s,in,at+4u,stride))return -1;
    sg_motion_clear(m,b,0,SG_AUTO_KEYS,UINT32_MAX);
    uint16_t cursor=0;unsigned key=SG_AUTO_KEYS;
    for(unsigned j=0;j<count;j++){
        const uint8_t *a=in+at+5u*j;unsigned step=a[1]|((unsigned)a[2]<<8)|((unsigned)(a[3]&127u)<<16);
        if(key!=a[0]){key=a[0];cursor=0;}
        if(sg_motion_put_cursor(m,b,key,step,a[4],a[3]>>7,&cursor)!=1)return -1;
    }return 0;
}
int sg_motion_save(mf_volume *v,uint32_t parent,const char *name,const sg_song *s,const sg_motion *m,const sq_bank *b,uint8_t *scratch,int replace,mf_entry *e){
    char file[13];if(song_name(name,file))return -1;
    int n=sg_motion_encode(s,m,b,scratch,SG_MOTION_MAX);return n<0?-1:mf_put(v,parent,file,(uint32_t)n,source,scratch,replace,e);
}

_Static_assert(MP_WIRE_MAX<=UINT16_MAX,"song reference size bound");
_Static_assert(sizeof(sg_index)==SG_ROWS*10u,"song reference padding removed");

static unsigned unique_row(const sg_song *s,unsigned row){
    for(unsigned j=0;j<row;j++)
        if(!strcmp(s->row[j].bank,s->row[row].bank)&&!strcmp(s->row[j].name,s->row[row].name))return j;
    return row;
}
static int used_name(const sg_song *s,unsigned before,const char *name){
    for(unsigned i=0;i<before;i++)if(!strcmp(s->row[i].name,name))return 1;
    return 0;
}
static int dup_source(mf_volume *v,const sg_song *s,const sg_index *idx,unsigned i,mf_entry *e,uint8_t *wire){
    sg_ref ref=sg_index_ref(idx,i);
    if(!ref.parent||!ref.cluster||ref.size<16||ref.size>MP_WIRE_MAX)return -1;
    char file[13];if(mp_name(s->row[i].name,file)||mf_find_file(v,ref.parent,file,e)!=1||
      e->cluster!=ref.cluster||e->size!=ref.size||mf_mut_validate(v,ref.parent,e,0))return -1;
    mf_file f;if(mf_open(v,&f,e)||mf_read_at(&f,0,wire,e->size)||mp_validate(wire,e->size)<0)return -1;
    return 0;
}
int sg_duplicate(mf_volume *v,uint32_t songs,uint32_t patterns,const char *name,
                 const sg_song *original,const sg_motion *m,const sq_bank *b,const sg_index *deep,
                 sg_dup_work *w,uint8_t pattern[MP_WIRE_MAX],mf_entry *saved,
                 void (*yield)(void *),void *ctx){
    char file[13];mf_entry e,bank;unsigned dir;
    if(!v->writing||v->write_failed||song_name(name,file)||w==0||&w->song==original)return -1;
    int found=mf_mut_find(v,songs,file,&e,&dir);if(found)return found>0?SG_DUP_EXISTS:-1;
    w->song=*original;
    /* Validate the song and motion before allocating anything. */
    if(sg_motion_encode(&w->song,m,b,w->wire,SG_MOTION_MAX)<0)return SG_DUP_SOURCE;
    if(!deep||!original->count)return sg_motion_save(v,songs,name,&w->song,m,b,w->wire,0,saved);
    if(!patterns||!pattern)return SG_DUP_SOURCE;
    found=mf_mut_find(v,patterns,name,&e,&dir);if(found)return found>0?SG_DUP_EXISTS:-1;
    unsigned generic=0;
    /* Resolve every distinct reference and validate pattern CRC before the
       first destination allocation. Repeated rows share just one copy. */
    for(unsigned i=0;i<original->count;i++){
        sg_row *d=&w->song.row[i];unsigned j=unique_row(original,i);
        if(j<i){memcpy(d->bank,w->song.row[j].bank,9);memcpy(d->name,w->song.row[j].name,9);continue;}
        if(dup_source(v,original,deep,i,&e,pattern))return SG_DUP_SOURCE;
        memset(d->bank,0,9);memcpy(d->bank,name,strlen(name));
        if(used_name(&w->song,i,d->name)){
            do {if(mp_generic(generic++,d->name))return -1;}while(used_name(&w->song,i,d->name));
        }
        if(yield)yield(ctx);
    }
    /* Encode once, after all destination names are known. */
    int len=sg_motion_encode(&w->song,m,b,w->wire,SG_MOTION_MAX);if(len<0)return -1;
    if(mf_mkdir(v,patterns,name,&bank))return -1;
    unsigned i=0;int rc=-1;
    for(;i<original->count;i++){
        if(unique_row(original,i)!=i)continue;
        char dest[13];mf_entry copied;
        if(dup_source(v,original,deep,i,&e,pattern)||mp_name(w->song.row[i].name,dest)||
            mf_put(v,bank.cluster,dest,e.size,source,pattern,0,&copied))goto rollback;
        if(yield)yield(ctx);
    }
    /* Publish the song last: a valid visible clone never references a
       partially copied bank. Existing files are always create-only. */
    if(!mf_put(v,songs,file,(unsigned)len,source,w->wire,0,saved))return 0;
rollback:
    if(v->write_failed)return SG_DUP_CLEANUP;
    /* Only this call's brand-new bank is eligible for cleanup. If media
       failed, leave the dirty-volume guard intact and do not touch it. */
    for(unsigned j=0;j<i;j++)if(unique_row(original,j)==j){
        char dest[13];if(mp_name(w->song.row[j].name,dest)||mf_find_file(v,bank.cluster,dest,&e)!=1||
            mf_mut_remove(v,bank.cluster,&e,0))return SG_DUP_CLEANUP;
        if(yield)yield(ctx);
    }
    if(mf_mut_remove(v,patterns,&bank,1))return SG_DUP_CLEANUP;
    return rc;
}
