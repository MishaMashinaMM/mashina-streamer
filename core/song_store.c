/* SPDX-License-Identifier: GPL-3.0-only */
#include "song_store.h"
#include "macros.h"
#include <string.h>
#include "crc32.h"

static unsigned get16(const uint8_t *p){return p[0]|((unsigned)p[1]<<8);}
static void put16(uint8_t *p,unsigned n){p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8);}
static uint32_t get32(const uint8_t *p){return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);}
static void put32(uint8_t *p,uint32_t n){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(n>>(8*i));}

static unsigned pop(unsigned mask){unsigned n=0;while(mask){n+=mask&1u;mask>>=1;}return n;}
static void shift(uint8_t *dst,const uint8_t *src,unsigned len){
    if(dst>src)while(len){--len;dst[len]=src[len];}
    else for(unsigned i=0;i<len;i++)dst[i]=src[i];
}
static unsigned bind_offset(const sm_db *d){return d->row_bytes+d->refs*SM_DB_REF_SIZE;}
unsigned sm_db_size(const sm_db *d){return bind_offset(d)+d->bindings*SM_BIND_WIRE_SIZE;}
void sm_db_init(sm_db *d,uint8_t *data,unsigned cap){*d=(sm_db){.data=data,.capacity=cap,.quant=2};}
static int ref_equal(const sm_ref *a,const sm_ref *b){return a->mask==b->mask&&!strcmp(a->bank,b->bank)&&!strcmp(a->name,b->name);}
int sm_db_ref(const sm_db *d,unsigned i,sm_ref *out){
    if(i>=d->refs)return SM_INVALID;
    const uint8_t *p=d->data+d->row_bytes+i*SM_DB_REF_SIZE;
    memcpy(out->bank,p,9);memcpy(out->name,p+9,9);out->mask=p[18];
    return SM_OK;
}
static unsigned find_ref(const sm_db *d,const sm_ref *ref){
    sm_ref r;
    for(unsigned i=0;i<d->refs;i++){sm_db_ref(d,i,&r);if(ref_equal(&r,ref))return i;}
    return d->refs;
}
static int row_span(const sm_db *d,unsigned at,unsigned *bytes){
    if(at>d->row_bytes||d->row_bytes-at<5u)return SM_INVALID;
    unsigned mask=d->data[at+4],n=5+2u*pop(mask);
    if((mask&~SM_ALL_TRACKS)||n>d->row_bytes-at)return SM_INVALID;
    *bytes=n;return SM_OK;
}
static int locate(const sm_db *d,unsigned row,unsigned *off,unsigned *bytes){
    if(row>=d->rows)return SM_INVALID;
    unsigned at=0;
    for(unsigned i=0;i<=row;i++){
        unsigned n;if(row_span(d,at,&n))return SM_INVALID;
        if(i==row){*off=at;*bytes=n;return SM_OK;}at+=n;
    }return SM_INVALID;
}
int sm_db_row_offset(const sm_db *d,unsigned row,unsigned *off){
    unsigned bytes;return locate(d,row,off,&bytes);
}
int sm_db_next_row(const sm_db *d,unsigned *cursor,sm_row *out){
    unsigned at=*cursor,n;if(row_span(d,at,&n))return SM_INVALID;
    const uint8_t *p=d->data+at;
    sm_row r={.repeat=p[0],.steps=p[1],.layer=p[2],.once=p[3]};
    unsigned off=5;
    for(unsigned t=0;t<SQ_TRACKS;t++)if(p[4]&(1u<<t)){
        if(sm_db_ref(d,get16(p+off),&r.cell[t]))return SM_INVALID;
        off+=2;
    }
    if(off!=n||!sm_row_valid(&r))return SM_INVALID;
    *out=r;*cursor=at+n;return SM_OK;
}
int sm_db_row(const sm_db *d,unsigned i,sm_row *out){
    unsigned at;if(sm_db_row_offset(d,i,&at))return SM_INVALID;
    return sm_db_next_row(d,&at,out);
}
/* Timing and launch options do not alter references or trigger identities. */
int sm_db_settings(sm_db *d,unsigned row,unsigned repeat,unsigned steps,unsigned layer,unsigned once){
    unsigned at,n;
    if(!repeat||repeat>99||!steps||steps>255||layer>SM_LAYER||once>127||locate(d,row,&at,&n))return SM_INVALID;
    uint8_t *p=d->data+at;p[0]=(uint8_t)repeat;p[1]=(uint8_t)steps;p[2]=(uint8_t)layer;p[3]=(uint8_t)once;
    return SM_OK;
}
int sm_db_binding(const sm_db *d,unsigned i,sm_binding *out){
    return i>=d->bindings?SM_INVALID:sm_binding_decode(out,d->data+bind_offset(d)+i*SM_BIND_WIRE_SIZE,SM_BIND_WIRE_SIZE);
}
/* Append a row to a staged or fresh document. Every capacity/format check
 * precedes mutation; duplicate references within this row share an ID. */
int sm_db_add(sm_db *d,const sm_row *r){
    if(d->rows>=SG_ROWS||!sm_row_valid(r))return SM_INVALID;
    unsigned refs[6],added=0,mask=0;
    sm_ref fresh[6];
    for(unsigned t=0;t<SQ_TRACKS;t++)if(r->cell[t].mask){
        mask|=1u<<t;unsigned id=find_ref(d,&r->cell[t]);
        if(id==d->refs){
            unsigned j=0;while(j<added&&!ref_equal(&fresh[j],&r->cell[t]))j++;
            if(j==added)fresh[added++]=r->cell[t];
            id+=j;
        }refs[t]=id;
    }
    unsigned n=5+2u*pop(mask),size=sm_db_size(d),extra=n+added*SM_DB_REF_SIZE;
    if(size>d->capacity||extra+(d->refs+added)*d->index_reserve>d->capacity-size||d->refs+added>UINT16_MAX)return SM_FULL;
    /* Insert new reference records ahead of bindings, then append row ahead
       of dictionary. No extra working heap or second persistent index. */
    unsigned at=bind_offset(d);
    shift(d->data+at+added*SM_DB_REF_SIZE,d->data+at,d->bindings*SM_BIND_WIRE_SIZE);
    for(unsigned i=0;i<added;i++){
        uint8_t *p=d->data+at+i*SM_DB_REF_SIZE;
        memcpy(p,fresh[i].bank,9);memcpy(p+9,fresh[i].name,9);p[18]=fresh[i].mask;
    }
    d->refs+=added;
    at=d->row_bytes;
    shift(d->data+at+n,d->data+at,sm_db_size(d)-at);
    uint8_t *p=d->data+at;p[0]=r->repeat;p[1]=r->steps;p[2]=r->layer;p[3]=r->once;p[4]=(uint8_t)mask;
    unsigned off=5;for(unsigned t=0;t<SQ_TRACKS;t++)if(mask&(1u<<t)){put16(p+off,refs[t]);off+=2;}
    d->rows++;d->row_bytes+=n;return SM_OK;
}
static int input_equal(const sm_binding *a,const sm_binding *b){return a->kind==b->kind&&a->a==b->a&&a->b==b->b&&a->c==b->c;}
static int target_equal(const sm_binding *a,const sm_binding *b){return a->kind==b->kind&&a->row==b->row&&a->target==b->target&&a->action==b->action;}
int sm_db_forget(sm_db *d,unsigned i){
    if(i>=d->bindings)return SM_INVALID;
    unsigned at=bind_offset(d)+i*SM_BIND_WIRE_SIZE;
    shift(d->data+at,d->data+at+SM_BIND_WIRE_SIZE,sm_db_size(d)-at-SM_BIND_WIRE_SIZE);d->bindings--;return SM_OK;
}
static int binding_append(sm_db *d,const sm_binding *b){
    unsigned size=sm_db_size(d);
    if(size>d->capacity||SM_BIND_WIRE_SIZE+d->refs*d->index_reserve>d->capacity-size)return SM_FULL;
    if(sm_binding_encode(b,d->data+size,SM_BIND_WIRE_SIZE)<0)return SM_INVALID;
    d->bindings++;return SM_OK;
}
int sm_db_learn(sm_db *d,const sm_binding *arg,int replace){
    sm_binding b=*arg;uint8_t valid[SM_BIND_WIRE_SIZE];sm_row r;
    if(sm_binding_encode(&b,valid,sizeof valid)<0)return SM_INVALID;
    if(b.action<=SM_TOGGLE){
        if(b.row>=SM_LIVE_ROWS||sm_db_row(d,b.row,&r))return SM_INVALID;
        if(sm_is_multi(&r))b.target=0;
        if(b.target&&!r.cell[b.target-1u].mask)return SM_INVALID;
    }
    unsigned target=d->bindings,input=d->bindings;
    for(unsigned i=0;i<d->bindings;i++){
        sm_binding p;if(sm_db_binding(d,i,&p))return SM_INVALID;
        if(input_equal(&p,&b))input=i;
        if(target_equal(&p,&b))target=i;
    }
    if(input<d->bindings&&input!=target&&!replace)return SM_CONFLICT;
    if(target<d->bindings){
        sm_binding_encode(&b,d->data+bind_offset(d)+target*SM_BIND_WIRE_SIZE,SM_BIND_WIRE_SIZE);
        if(input<d->bindings&&input!=target)sm_db_forget(d,input);
    }else if(input<d->bindings){
        sm_binding_encode(&b,d->data+bind_offset(d)+input*SM_BIND_WIRE_SIZE,SM_BIND_WIRE_SIZE);
    }else return binding_append(d,&b);
    return SM_OK;
}
int sm_db_lookup(const sm_db *d,unsigned kind,unsigned a,unsigned b,unsigned c,sm_binding *out){
    if(kind>SM_CC||a>127||b>127||c>127)return SM_INVALID;
    sm_binding key={.kind=(uint8_t)kind,.a=(uint8_t)a,.b=(uint8_t)b,.c=(uint8_t)c};
    for(unsigned i=0;i<d->bindings;i++){
        sm_binding p;if(sm_db_binding(d,i,&p))return SM_INVALID;
        if(p.action<=SM_TOGGLE&&(p.row>=d->rows||p.row>=SM_LIVE_ROWS))continue;
        if(input_equal(&p,&key)){*out=p;return 1;}
    }return 0;
}
int sm_db_edit(sm_db *d,uint8_t *scratch,unsigned cap,unsigned op,unsigned at,unsigned to,const sm_row *replacement){
    if(!scratch||scratch==d->data||op>SM_DB_MOVE)return SM_INVALID;
    unsigned insert=op==SM_DB_INSERT||op==SM_DB_DUP,remove=op==SM_DB_DELETE;
    if(at>d->rows||(at==d->rows&&!insert)||(insert&&d->rows==SG_ROWS)||
        (op==SM_DB_DUP&&!at)||(op==SM_DB_MOVE&&to>=d->rows)||
        (op==SM_DB_SET&&(!replacement||!sm_row_valid(replacement))))return SM_INVALID;
    unsigned count=d->rows+insert-remove;
    sm_db stage;sm_db_init(&stage,scratch,cap<d->capacity?cap:d->capacity);stage.quant=d->quant;stage.index_reserve=d->index_reserve;
    for(unsigned i=0;i<count;i++){
        sm_row row;unsigned src=i;
        if(insert&&i==at){
            if(op==SM_DB_DUP){if(sm_db_row(d,at-1u,&row))return SM_INVALID;}
            else{
                unsigned steps=16;if(at){if(sm_db_row(d,at-1u,&row))return SM_INVALID;steps=row.steps;}
                sm_row_init(&row,steps);
            }
        }else if(op==SM_DB_SET&&i==at)row=*replacement;
        else{
            if(insert&&i>at)src--;
            if(remove&&i>=at)src++;
            if(op==SM_DB_MOVE){
                if(i==to)src=at;
                else if(at<to&&i>=at&&i<to)src++;
                else if(at>to&&i>to&&i<=at)src--;
            }
            if(sm_db_row(d,src,&row))return SM_INVALID;
        }
        int rc=sm_db_add(&stage,&row);if(rc)return rc;
    }
    for(unsigned i=0;i<d->bindings;i++){
        sm_binding b;if(sm_db_binding(d,i,&b))return SM_INVALID;
        if(b.action<=SM_TOGGLE){
            if(remove&&b.row==at)continue;
            if(remove&&b.row>at)b.row--;
            if(insert&&b.row>=at)b.row++;
            if(op==SM_DB_MOVE){
                if(b.row==at)b.row=(uint8_t)to;
                else if(at<to&&b.row>at&&b.row<=to)b.row--;
                else if(at>to&&b.row>=to&&b.row<at)b.row++;
            }
            /* If a row is converted to a full clip, its old individual
               triggers cannot silently become full-row launches. */
            if(op==SM_DB_SET&&b.row==at&&b.target&&(sm_is_multi(replacement)||!replacement->cell[b.target-1u].mask))continue;
        }
        int rc=binding_append(&stage,&b);if(rc)return rc;
    }
    memcpy(d->data,stage.data,sm_db_size(&stage));
    d->rows=stage.rows;d->row_bytes=stage.row_bytes;d->refs=stage.refs;d->bindings=stage.bindings;return SM_OK;
}
int sm_db_plan(const sm_db *d,const sm_active *a,unsigned row,unsigned target,unsigned action,sm_plan *out){
    if(action==SM_STOP_TRACK||action==SM_STOP_ALL){sm_song empty={0};return sm_make_plan(&empty,a,row,target,action,out);}
    if(row>=SM_LIVE_ROWS)return SM_INVALID;
    /* Use a single-row view and translate provenance, not a dense matrix. */
    sm_row r;if(sm_db_row(d,row,&r))return SM_INVALID;
    sm_active relative=*a;
    for(unsigned t=0;t<SQ_TRACKS;t++)relative.origin[t]=a->origin[t]==row?0:SM_INACTIVE;
    sm_song view={.row=&r,.count=1,.capacity=1};
    int rc=sm_make_plan(&view,&relative,0,target,action,out);if(!rc)out->row=(uint8_t)row;return rc;
}
static int valid_db(const sm_db *d){
    if(d->rows>SG_ROWS||d->quant>4||sm_db_size(d)>d->capacity||d->refs>d->rows*SQ_TRACKS)return 0;
    unsigned bytes=0;
    for(unsigned i=0;i<d->rows;i++){
        unsigned at,n;sm_row row;if(locate(d,i,&at,&n)||sm_db_row(d,i,&row)||at!=bytes)return 0;
        bytes+=n;
    }
    if(bytes!=d->row_bytes)return 0;
    /* Validate every dictionary entry including unreferenced/malformed
       names. Refs must be unique, even across unrelated destination tracks. */
    for(unsigned i=0;i<d->refs;i++){
        sm_ref r;sm_db_ref(d,i,&r);sm_row row;sm_row_init(&row,16);
        if(sm_assign(&row,1,&r,1))return 0;
        for(unsigned j=0;j<i;j++){sm_ref prev;if(sm_db_ref(d,j,&prev)||ref_equal(&prev,&r))return 0;}
    }
    for(unsigned i=0;i<d->bindings;i++){
        sm_binding b;if(sm_db_binding(d,i,&b))return 0;
        if(b.action<=SM_TOGGLE){
            sm_row row;if(sm_db_row(d,b.row,&row))return 0;
            if(b.target&&(sm_is_multi(&row)||!row.cell[b.target-1u].mask))return 0;
        }
        for(unsigned j=0;j<i;j++){sm_binding prev;if(sm_db_binding(d,j,&prev)||input_equal(&prev,&b)||target_equal(&prev,&b))return 0;}
    }
    return 1;
}
static int motion_valid(unsigned k,unsigned step,unsigned v,unsigned linear){
    return k<SG_AUTO_KEYS&&step<=SG_AUTO_MAX_STEP&&(v==SG_AUTO_RELEASE?!linear:v<=cc_specs[k%SQ_AUTO_TARGETS].max);
}
int sm_doc_encode(const sm_db *d,const sg_motion *m,const sq_bank *b,uint8_t *out,unsigned cap){
    if(!valid_db(d)||m->count>SQ_POOL_EVENTS||d->row_bytes>UINT16_MAX||d->refs>UINT16_MAX||d->bindings>UINT16_MAX)return SM_INVALID;
    unsigned data=sm_db_size(d),len=SM_DOC_HEADER+data+SM_DOC_MOTION_SIZE*m->count+4;
    if(cap<len)return SM_FULL;
    memset(out,0,SM_DOC_HEADER);memcpy(out,"MSG4",4);
    put16(out+4,d->rows);put16(out+6,d->row_bytes);put16(out+8,d->refs);put16(out+10,d->bindings);
    put16(out+12,m->count);out[14]=d->quant;put32(out+16,len);
    /* A duplicate may stage its packed matrix directly at the wire payload.
       Header, motion and CRC are disjoint from that immutable staged matrix. */
    if(out+SM_DOC_HEADER!=d->data)memcpy(out+SM_DOC_HEADER,d->data,data);
    unsigned at=SM_DOC_HEADER+data,count=0;
    for(unsigned k=0;k<SG_AUTO_KEYS;k++){
        unsigned previous=0,seen=0;
        for(unsigned i=m->head[k];i;){
            if(i>SQ_POOL_EVENTS||count++>=m->count)return SM_INVALID;
            const sq_note *p=&b->event[i-1u];unsigned step=sg_motion_step(p);
            if(!motion_valid(k,step,p->velocity,p->phase>>7)||(seen&&step<=previous))return SM_INVALID;
            previous=step;seen=1;out[at++]=(uint8_t)k;out[at++]=p->note;out[at++]=p->duration;out[at++]=p->phase;out[at++]=p->velocity;i=p->next;
        }
    }
    if(count!=m->count)return SM_INVALID;
    put32(out+at,stream_crc32(out,at));return (int)len;
}
int sm_doc_decode(sm_db *d,sg_motion *m,sq_bank *b,const uint8_t *in,unsigned len){
    if(len<SM_DOC_HEADER+4||memcmp(in,"MSG4",4)||in[15]||get32(in+16)!=len||get32(in+len-4)!=stream_crc32(in,len-4))return SM_INVALID;
    sm_db candidate={.data=(uint8_t *)(void *)(in+SM_DOC_HEADER),.capacity=len-SM_DOC_HEADER-4,
        .rows=get16(in+4),.row_bytes=get16(in+6),.refs=get16(in+8),.bindings=get16(in+10),.quant=in[14]};
    unsigned count=get16(in+12),data=sm_db_size(&candidate),at=SM_DOC_HEADER+data;
    if(data>d->capacity||candidate.refs*d->index_reserve>d->capacity-data||count>SQ_POOL_EVENTS-b->count+m->count||at+count*SM_DOC_MOTION_SIZE+4!=len||!valid_db(&candidate))return SM_INVALID;
    unsigned pk=0,ps=0;
    for(unsigned i=0;i<count;i++){
        const uint8_t *p=in+at+i*SM_DOC_MOTION_SIZE;unsigned k=p[0],step=p[1]|((unsigned)p[2]<<8)|((unsigned)(p[3]&127)<<16);
        if(!motion_valid(k,step,p[4],p[3]>>7)||(i&&(k<pk||(k==pk&&step<=ps))))return SM_INVALID;
        pk=k;ps=step;
    }
    /* Input and allocator capacity now verified. Same transactional motion
       decode contract as SG: caller holds exclusive foreground ownership. */
    sg_motion_clear(m,b,0,SG_AUTO_KEYS,UINT32_MAX);unsigned key=SG_AUTO_KEYS;uint16_t cursor=0;
    for(unsigned i=0;i<count;i++){
        const uint8_t *p=in+at+i*SM_DOC_MOTION_SIZE;unsigned k=p[0],step=p[1]|((unsigned)p[2]<<8)|((unsigned)(p[3]&127)<<16);
        if(k!=key){key=k;cursor=0;}if(sg_motion_put_cursor(m,b,k,step,p[4],p[3]>>7,&cursor)!=1)return SM_INVALID;
    }
    memcpy(d->data,candidate.data,data);d->rows=candidate.rows;d->row_bytes=candidate.row_bytes;d->refs=candidate.refs;d->bindings=candidate.bindings;d->quant=candidate.quant;return SM_OK;
}
static int source(void *ctx,uint32_t off,uint8_t *out,uint32_t n){memcpy(out,(const uint8_t *)ctx+off,n);return 0;}
int sm_doc_save(mf_volume *v,uint32_t parent,const char *name,const sm_db *d,const sg_motion *m,const sq_bank *b,uint8_t *scratch,unsigned cap,int replace,mf_entry *e){
    char file[13];if(mp_name(name,file))return SM_INVALID;memcpy(file+strlen(file)-3,"MSG",3);
    int n=sm_doc_encode(d,m,b,scratch,cap);return n<0?n:mf_put(v,parent,file,(uint32_t)n,source,scratch,replace,e);
}
_Static_assert(sizeof(sm_ref)==SM_DB_REF_SIZE,"packed portable reference");
int sm_db_cell_id(const sm_db *d,unsigned row,unsigned dest,unsigned *id,unsigned *source_lane){
    sm_row r;unsigned at,bytes;if(dest>=SQ_TRACKS||locate(d,row,&at,&bytes)||sm_db_row(d,row,&r))return SM_INVALID;
    if(!sm_source(&r,dest,source_lane))return 0;
    unsigned cell=sm_is_multi(&r)?0:dest;
    const uint8_t *p=d->data+at;unsigned offset=5+2u*pop(p[4]&((1u<<cell)-1u));
    if(offset+2>bytes)return SM_INVALID;
    *id=get16(p+offset);return 1;
}
static int ref_find(mf_volume *v,uint32_t root,const sm_ref *r,mf_entry *bank,mf_entry *file){
    char name[13];if(mp_name(r->name,name))return -1;
    int rc=root?mf_find_dir(v,root,r->bank,bank):0;
    if(rc<=0)return rc;
    rc=mf_find_file(v,bank->cluster,name,file);
    if(rc<=0)return rc;
    return file->size<16||file->size>MP_WIRE_MAX?0:1;
}
int sm_db_resolve(mf_volume *v,uint32_t root,const sm_db *d,uint8_t *index,unsigned cap){
    if(d->refs>cap/SM_INDEX_REF_SIZE)return SM_FULL;
    memset(index,0,d->refs*SM_INDEX_REF_SIZE);
    unsigned missing=0;
    for(unsigned i=0;i<d->refs;i++){
        sm_ref r;mf_entry dir,e;if(sm_db_ref(d,i,&r))return SM_INVALID;
        int rc=ref_find(v,root,&r,&dir,&e);if(rc<0)return SM_INVALID;
        if(!rc){missing++;continue;}
        uint8_t *p=index+i*SM_INDEX_REF_SIZE;put32(p,dir.cluster);put32(p+4,e.cluster);put16(p+8,e.size);
    }return (int)missing;
}
int sm_db_index_ref(const sm_db *d,const uint8_t *index,unsigned cap,unsigned ref,sg_ref *out){
    if(ref>=d->refs||ref>=cap/SM_INDEX_REF_SIZE)return SM_INVALID;
    const uint8_t *p=index+ref*SM_INDEX_REF_SIZE;
    *out=(sg_ref){.parent=get32(p),.cluster=get32(p+4),.size=get16(p+8)};
    return out->cluster?1:0;
}
static int read_pattern(mf_volume *v,uint32_t root,const sm_ref *ref,uint8_t *pattern,mf_entry *e){
    mf_entry dir;mf_file f;
    if(ref_find(v,root,ref,&dir,e)!=1||mf_mut_validate(v,dir.cluster,e,0)||
       mf_open(v,&f,e)||mf_read_at(&f,0,pattern,e->size))return SM_INVALID;
    sm_ref actual;if(sm_ref_from_pattern(&actual,ref->bank,ref->name,pattern,e->size)||actual.mask!=ref->mask)return SM_INVALID;
    return SM_OK;
}
static void ref_write(sm_db *d,unsigned i,const sm_ref *r){
    uint8_t *p=d->data+d->row_bytes+i*SM_DB_REF_SIZE;
    memcpy(p,r->bank,9);memcpy(p+9,r->name,9);p[18]=r->mask;
}
static int name_used(const sm_db *d,unsigned before,const char *name){
    for(unsigned i=0;i<before;i++){sm_ref r;if(sm_db_ref(d,i,&r)||!strcmp(r.name,name))return 1;}return 0;
}
int sm_doc_duplicate(mf_volume *v,uint32_t songs,uint32_t patterns,const char *name,
    const sm_db *d,const sg_motion *m,const sq_bank *b,int deep,sm_db *stage,
    uint8_t *wire,unsigned wire_cap,uint8_t pattern[MP_WIRE_MAX],mf_entry *saved,
    void (*yield)(void *),void *ctx){
    char file[13];mf_entry e,bank;unsigned dir;
    if(!v->writing||v->write_failed||mp_name(name,file)||!stage||stage==d||stage->data==d->data)return SM_INVALID;
    memcpy(file+strlen(file)-3,"MSG",3);
    int found=mf_mut_find(v,songs,file,&e,&dir);if(found)return found>0?SG_DUP_EXISTS:SM_INVALID;
    if(!valid_db(d)||stage->capacity<sm_db_size(d)+d->refs*stage->index_reserve)return SG_DUP_SOURCE;
    memcpy(stage->data,d->data,sm_db_size(d));stage->rows=d->rows;stage->row_bytes=d->row_bytes;
    stage->refs=d->refs;stage->bindings=d->bindings;stage->quant=d->quant;
    if(!deep||!d->refs)return sm_doc_save(v,songs,name,stage,m,b,wire,wire_cap,0,saved);
    if(!patterns||!pattern)return SG_DUP_SOURCE;
    found=mf_mut_find(v,patterns,name,&e,&dir);if(found)return found>0?SG_DUP_EXISTS:SM_INVALID;
    unsigned generic=0;
    for(unsigned i=0;i<d->refs;i++){
        sm_ref r;if(sm_db_ref(d,i,&r)||read_pattern(v,patterns,&r,pattern,&e))return SG_DUP_SOURCE;
        memset(r.bank,0,9);memcpy(r.bank,name,strlen(name));
        while(name_used(stage,i,r.name)){if(mp_generic(generic++,r.name))return SG_DUP_SOURCE;}
        ref_write(stage,i,&r);
        if(yield)yield(ctx);
    }
    int len=sm_doc_encode(stage,m,b,wire,wire_cap);if(len<0)return SG_DUP_SOURCE;
    if(mf_mkdir(v,patterns,name,&bank))return SM_INVALID;
    unsigned i=0;
    for(;i<d->refs;i++){
        sm_ref prior,r;char dest[13];mf_entry copied;
        if(sm_db_ref(d,i,&prior)||sm_db_ref(stage,i,&r)||read_pattern(v,patterns,&prior,pattern,&e)||
           mp_name(r.name,dest)||mf_put(v,bank.cluster,dest,e.size,source,pattern,0,&copied))goto rollback;
        if(yield)yield(ctx);
    }
    if(!mf_put(v,songs,file,(unsigned)len,source,wire,0,saved))return SM_OK;
rollback:
    if(v->write_failed)return SG_DUP_CLEANUP;
    for(unsigned j=0;j<i;j++){
        sm_ref r;char dest[13];if(sm_db_ref(stage,j,&r)||mp_name(r.name,dest)||mf_find_file(v,bank.cluster,dest,&e)!=1||
            mf_mut_remove(v,bank.cluster,&e,0))return SG_DUP_CLEANUP;
        if(yield)yield(ctx);
    }
    if(mf_mut_remove(v,patterns,&bank,1))return SG_DUP_CLEANUP;
    return SM_INVALID;
}
