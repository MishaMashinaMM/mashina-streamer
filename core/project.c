/* SPDX-License-Identifier: GPL-3.0-only */
#include "project.h"
#include "patterns.h"
#include "song.h"
#include "scene.h"
#include "performance.h"
#include <string.h>
#define SP_MAGIC "MSP7"
_Static_assert(sizeof(pv_note_params)==5,"MAP parameter wire size");
#define SP_V4_HEADER 446u
#define SP_V3_HEADER 148u
#define SP_V2_HEADER 72u
_Static_assert(sizeof(fx_params)==24,"MSP4 FX bytes");
#define SP_V1_HEADER 48u
#define SP_CLASSIC 128u
#define SP_MULTI 129u
static uint32_t get32(const uint8_t *p){return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static void put32(uint8_t *p,uint32_t n){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(n>>(8*i));}
static uint32_t crc(const uint8_t *p,uint32_t n){
    uint32_t c=~0u;while(n--){c^=*p++;for(unsigned j=0;j<8;j++)c=(c>>1)^(0xedb88320u&(0u-(c&1u)));}return ~c;
}
int sp_name_ok(const char *n){
    unsigned i=0;while(n[i]){unsigned c=(uint8_t)n[i++];if(i>8||!((c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'))return 0;}return i!=0;
}
static void manifest_name(const char *n,char out[13]){
    unsigned i=0;while(n[i]){out[i]=n[i];i++;}memcpy(out+i,".MSP",5);
}
static const char *category_name(unsigned c){return c==1?"INSTRUMENTS":"SAMPLES";}
static unsigned base_cat(unsigned c){return c==4?1:c==5?2:c;}
static int find_cluster(mf_volume *v,uint32_t parent,uint32_t cluster,uint32_t size,int dirs,mf_entry *out){
    mf_dir d;if(!parent||mf_open_dir(v,parent,&d))return -1;
    int rc;while((rc=dirs?mf_next_dir(&d,out):mf_next_wav(&d,out))==1)
        if(out->cluster==cluster&&(dirs||out->size==size))return 0;
    return -1;
}
static int lookup_wav(mf_volume *v,uint32_t parent,const char *name,mf_entry *e){
    int rc=mf_find_file(v,parent,name,e);
    if(rc!=1||e->size<44)return -1;
    mf_file f;return mf_open(v,&f,e);
}
static int bounded_name(const uint8_t *p){
    if(!p[0]||p[0]=='.')return 0;
    for(unsigned i=0;i<23;i++){
        unsigned c=p[i];if(!c)return i>0;
        if(c<32||c>126||c=='/'||c==92||c==':')return 0;
    }return 0;
}
static int project_dirs(mf_volume *v,uint32_t parent,st_catalog *c){
    mf_entry e;
    for(unsigned j=1;j<=2;j++){
        int rc=mf_find_dir(v,parent,category_name(j),&e);if(rc<0)return -1;
        c->category[j+3]=rc?e.cluster:0;
    }return 0;
}
static int decode(mf_volume *v,const st_catalog *lib,uint32_t parent,sp_work *w,uint32_t size,st_catalog *active){
    uint8_t *b=w->bytes;
    if(size<SP_V1_HEADER+4||get32(b+4)!=size||crc(b,size-4)!=get32(b+size-4))return -1;
    unsigned old=!memcmp(b,"MSP1",4),v2=!memcmp(b,"MSP2",4),v3=!memcmp(b,"MSP3",4),v4=!memcmp(b,"MSP4",4),v5=!memcmp(b,"MSP5",4),v6=!memcmp(b,"MSP6",4),v8=!memcmp(b,"MSP8",4),v9=(!memcmp(b,"MSP9",4)||!memcmp(b,"MSPA",4)),header=old?SP_V1_HEADER:v2?SP_V2_HEADER:v3?SP_V3_HEADER:v4?SP_V4_HEADER:v5?SP_V5_HEADER:v6?SP_V6_HEADER:v9?SP_SEQ_HEADER:v8?SP_HEADER+2u+SQ_PATTERNS*SQ_TRACKS+1024u*6u:SP_HEADER;
    if((!old&&!v2&&!v3&&!v4&&!v5&&!v6&&!v8&&!v9&&memcmp(b,SP_MAGIC,4))||size<header+4)return -1;
    unsigned count=(size-header-4)/SP_RECORD;
    if(count>SP_MAX||header+count*SP_RECORD+4!=size)return -1;
    st_catalog cat=*lib;if(project_dirs(v,parent,&cat))return -1;
    memset(w->staged,0,sizeof w->staged);w->staged_eq=(fx_eq){0};cc_defaults(&w->staged_cc);
    if(!old&&!v2){const uint8_t *q=b+(v3?144:216);w->staged_eq=(fx_eq){(int8_t)((int)q[0]-15),(int8_t)((int)q[1]-15),(int8_t)((int)q[2]-15),q[3]};if(q[0]>30||q[1]>30||q[2]>30||!fx_eq_valid(&w->staged_eq))return -1;}
    if(!old&&!v2&&!v3){
        memcpy(&w->staged_cc,b+220,v4?226u:CC_WIRE_SIZE);
        if(header>=SP_HEADER&&(b[8]||b[9])){w->staged_cc.meter_beats=b[8];w->staged_cc.meter_unit=b[9];}
        if(header>=SP_HEADER){if(b[10]>100u||b[11]>12u)return -1;w->staged_cc.quant_strength=(uint8_t)(100u-b[10]);w->staged_cc.swing=b[11];}
        if((v4&&w->staged_cc.count>32)||!cc_valid(&w->staged_cc))return -1;
    }
    for(unsigned i=0;i<PV_TRACKS;i++){
        const uint8_t *p=b+12+(old?6u:v2?10u:v3?22u:34u)*i;
        if(p[0]>ST_MULTI||p[1]>15||p[2]>1||p[3]>1||p[4]>127||p[5]>127)return -1;
        st_track *t=&w->staged[i];fx_defaults(&t->fx);t->mode=p[0];t->channel=p[1];t->enabled=p[2];t->gate=p[3];t->root=p[4];t->note=p[5];
        if(!old){
            if(p[6]>100||p[7]>PV_OFFSET_MAX||p[8]>200||p[9]>2*PV_TRANSPOSE_MAX)return -1;
            t->attenuation=p[6];t->delay_ms=p[7];t->pan=(int8_t)((int)p[8]-100);t->transpose=(int8_t)((int)p[9]-PV_TRANSPOSE_MAX);
            if(!v2){memcpy(&t->fx,p+10,v3?12:24);if(!fx_valid(&t->fx))return -1;}
        }
    }
    if(header>=SP_V6_HEADER)for(unsigned i=0;i<PV_TRACKS;i++)for(unsigned n=0;n<128;n++){
        pv_note_params *p=&w->staged[i].notes[n];
        memcpy(p,b+SP_V5_HEADER+5u*(i*128u+n),5);
        if(!pv_note_valid(p))return -1;
    }
    if(v8||v9){if(sq_decode_size(&w->staged_seq,b+SP_HEADER,header-SP_HEADER))return -1;}else sq_init(&w->staged_seq);
    w->staged_seq.swing=w->staged_cc.swing;
    if(header>=SP_HEADER)for(unsigned i=0;i<PV_TRACKS;i++){
        const uint8_t *q=b+SP_V6_HEADER+2u*i;
        if(q[0]>PV_TIMING_MAX||q[1]>PV_TIMING_MAX)return -1;
        w->staged[i].quantize=q[0];w->staged[i].sync=q[1];
    }
    for(unsigned i=0;i<count;i++){
        const uint8_t *r=b+header+i*SP_RECORD;
        unsigned lane=r[0],kind=r[1],c=r[2];mf_entry folder,file;
        if(lane>=PV_TRACKS||kind>SP_MULTI||c<1||c>2||!bounded_name(r+4)||!cat.category[c+3]||
           mf_find_dir(v,cat.category[c+3],(const char *)r+4,&folder)!=1)return -1;
        st_track *t=&w->staged[lane];
        if(kind==SP_MULTI){
            if(c!=1||t->instrument)return -1;
            t->instrument=folder.cluster;continue;
        }
        if(!bounded_name(r+27)||lookup_wav(v,folder.cluster,(const char *)r+27,&file)||file.size!=get32(r+50))return -1;
        pv_map_ref *out=kind==SP_CLASSIC?&t->classic:&t->map[kind];
        if(out->cluster)return -1;
        *out=st_reference(c+3,folder.cluster,&file);
    }
    *active=cat;return 0;
}
int sp_load_sequence(mf_volume *v,const st_catalog *library,const char *name,sp_work *w,st_track *tracks,st_catalog *active,fx_eq *eq,cc_bank *cc,sq_bank *seq){
    mf_entry dir,e;char filename[13];
    if(!sp_name_ok(name)||!library->category[ST_PROJECTS]||mf_find_dir(v,library->category[ST_PROJECTS],name,&dir)!=1)return -1;
    manifest_name(name,filename);
    if(mf_find_file(v,dir.cluster,filename,&e)!=1||e.size>SP_LIMIT)return -1;
    mf_file f;if(mf_open(v,&f,&e)||mf_read_at(&f,0,w->bytes,e.size)||decode(v,library,dir.cluster,w,e.size,active))return -1;
    if(tracks!=w->staged)memcpy(tracks,w->staged,sizeof w->staged);
    if(eq)*eq=w->staged_eq;
    if(cc)*cc=w->staged_cc;
    if(seq)*seq=w->staged_seq;
    return 0;
}
int sp_load_full(mf_volume *v,const st_catalog *library,const char *name,sp_work *w,st_track *tracks,st_catalog *active,fx_eq *eq,cc_bank *cc){return sp_load_sequence(v,library,name,w,tracks,active,eq,cc,0);}
int sp_load_fx(mf_volume *v,const st_catalog *library,const char *name,sp_work *w,st_track *tracks,st_catalog *active,fx_eq *eq){return sp_load_full(v,library,name,w,tracks,active,eq,0);}
int sp_load(mf_volume *v,const st_catalog *library,const char *name,sp_work *w,st_track *tracks,st_catalog *active){return sp_load_fx(v,library,name,w,tracks,active,0);}
typedef struct {mf_file f;sp_progress progress;void *ctx;uint64_t total,done,next;unsigned percent;uint32_t locked[PV_TRACKS*2];unsigned locks;} copy_ctx;
static int locked(const copy_ctx *c,uint32_t folder){for(unsigned i=0;i<c->locks;i++)if(c->locked[i]==folder)return 1;return 0;}
static void lock_folder(copy_ctx *c,uint32_t folder){if(!locked(c,folder)&&c->locks<PV_TRACKS*2)c->locked[c->locks++]=folder;}
/* Incremental comparisons avoid a 64-bit division helper on FM1. The FAT32
   volume and six banks bound total*100 well below UINT64_MAX. */
static void report_bytes(copy_ctx *c,uint32_t offset){
    if(!c->progress||!c->total)return;
    uint64_t scaled=(c->done+offset)*100u;
    unsigned old=c->percent;
    while(c->percent<99&&scaled>=c->next){c->percent++;c->next+=c->total;}
    if(c->percent!=old)c->progress(c->ctx,SP_COPYING,c->percent);
}
static void file_done(copy_ctx *c,uint32_t size){c->done+=size;report_bytes(c,0);}
static int copy_read(void *ctx,uint32_t off,uint8_t *buf,uint32_t n){
    copy_ctx *c=ctx;
    if(!(off&0x3fffu))report_bytes(c,off);
    return mf_read_at(&c->f,off,buf,n);
}
static int memory_read(void *ctx,uint32_t off,uint8_t *buf,uint32_t n){memcpy(buf,(uint8_t *)ctx+off,n);return 0;}
/* Never overwrite a WAV. If the same path already exists, compare every byte.
   If a name collides with different content, preserve the existing project
   and require SAVE AS (or a different source name). */
static int copy_wav(mf_volume *v,uint32_t dst,const mf_entry *src,copy_ctx *ctx){
    mf_entry e;int rc=mf_find_file(v,dst,src->name,&e);
    if(rc<0)return -1;
    if(rc==1){
        if(e.size!=src->size)return -2;
        if(e.cluster==src->cluster){file_done(ctx,src->size);return 0;}
        mf_file a,b;if(mf_open(v,&a,src)||mf_open(v,&b,&e))return -1;
        uint8_t x[512],y[512];
        for(uint32_t off=0;off<e.size;){
            if(!(off&0x3fffu))report_bytes(ctx,off);
            uint32_t n=e.size-off;if(n>512)n=512;
            if(mf_read_at(&a,off,x,n)||mf_read_at(&b,off,y,n))return -1;
            if(memcmp(x,y,n))return -2;
            off+=n;
        }
        file_done(ctx,src->size);return 0;
    }
    if(locked(ctx,dst))return -2;
    if(mf_open(v,&ctx->f,src)||mf_put(v,dst,src->name,src->size,copy_read,ctx,0,&e))return -1;
    file_done(ctx,src->size);
    return 0;
}
static int same_source(const st_track *tracks,const uint8_t *r,unsigned kind,pv_map_ref ref,uint32_t inst){
    unsigned k=r[1];const st_track *t=&tracks[r[0]];
    if(kind==SP_MULTI||k==SP_MULTI)return kind==k&&t->instrument==inst;
    pv_map_ref old=k==SP_CLASSIC?t->classic:t->map[k];
    return old.folder==ref.folder&&old.cluster==ref.cluster&&old.size==ref.size;
}
/* Resolve source names and total bytes before changing any FAT metadata.
   Record byte 3 is a temporary unique-source marker, cleared before MSP CRC. */
static int plan_record(mf_volume *v,const st_catalog *cat,uint8_t *r,unsigned lane,unsigned kind,pv_map_ref ref,uint32_t inst,copy_ctx *ctx){
    mf_entry folder,file;
    unsigned c=st_category(ref);
    if(kind==SP_MULTI){
        c=ST_INSTRUMENTS;
        if(find_cluster(v,cat->category[c],inst,0,1,&folder)){
            c=ST_PROJECT_INST;if(find_cluster(v,cat->category[c],inst,0,1,&folder))return -1;
        }
    }else if((c!=1&&c!=2&&c!=4&&c!=5)||find_cluster(v,cat->category[c],st_folder(ref),0,1,&folder)||
            find_cluster(v,folder.cluster,ref.cluster,ref.size,0,&file))return -1;
    r[0]=(uint8_t)lane;r[1]=(uint8_t)kind;r[2]=(uint8_t)base_cat(c);r[3]=1;
    memcpy(r+4,folder.name,23);
    if(kind==SP_MULTI){
        mf_dir d;if(mf_open_dir(v,inst,&d))return -1;
        int rc;while((rc=mf_next_wav(&d,&file))==1)ctx->total+=file.size;
        return rc;
    }
    memcpy(r+27,file.name,23);put32(r+50,file.size);ctx->total+=file.size;
    return 0;
}
static int copy_record(mf_volume *v,uint32_t dest,const uint8_t *r,const st_track *tracks,copy_ctx *ctx){
    const st_track *t=&tracks[r[0]];unsigned kind=r[1];
    mf_entry parent,target,file;
    if(mf_mkdir(v,dest,category_name(r[2]),&parent)||mf_mkdir(v,parent.cluster,(const char *)r+4,&target))return -1;
    if(kind==SP_MULTI){
        mf_dir d;int rc;
        /* Reject extra or mismatched files before the source pass. That pass
           compares every existing file once and cannot modify locked banks. */
        if(mf_open_dir(v,target.cluster,&d))return -1;
        while((rc=mf_next_wav(&d,&file))==1){
            mf_entry source;if(lookup_wav(v,t->instrument,file.name,&source)||source.size!=file.size)return -2;
        }
        if(rc<0||mf_open_dir(v,t->instrument,&d))return -1;
        while((rc=mf_next_wav(&d,&file))==1){int x=copy_wav(v,target.cluster,&file,ctx);if(x)return x;}
        if(!rc)lock_folder(ctx,target.cluster);
        return rc;
    }
    pv_map_ref ref=kind==SP_CLASSIC?t->classic:t->map[kind];
    file.cluster=ref.cluster;file.size=ref.size;memcpy(file.name,r+27,23);
    return copy_wav(v,target.cluster,&file,ctx);
}
int sp_save_sequence_from(mf_volume *v,st_catalog *cat,const char *name,int replace,sp_work *w,st_track *tracks,mf_sector_fn write,int (*sync)(void *),sp_progress progress,void *ctx,const fx_eq *eq,const cc_bank *cc,const sq_bank *seq,const char *from,unsigned mask){
    if(!sp_name_ok(name))return -1;
    mf_entry projects,dir,e;char filename[13];manifest_name(name,filename);
    int rc=mf_find_dir(v,cat->root,"PROJECTS",&projects);if(rc<0)return -1;
    int exists=rc?mf_find_dir(v,projects.cluster,name,&dir):0;
    if(exists<0||(!replace&&exists)||(replace&&!exists))return -2;
    copy_ctx cp={.progress=progress,.ctx=ctx};
    if(progress)progress(ctx,SP_SCANNING,0);
    if(replace){
        st_catalog saved;
        /* Validate the previous snapshot before allowing replacement. */
        if(sp_load(v,cat,name,w,w->staged,&saved))return -1;
        for(unsigned i=0;i<PV_TRACKS;i++)if(w->staged[i].instrument)lock_folder(&cp,w->staged[i].instrument);
    }
    memset(w->bytes,0,sizeof w->bytes);memcpy(w->bytes,seq?"MSPA":SP_MAGIC,4);
    unsigned header=seq?SP_SEQ_HEADER:SP_HEADER;
    if(seq&&sq_encode_mask(seq,w->bytes+SP_HEADER,mask))return -1;/* Bytes 8-9: meter (00 00 means 4/4); 10-11 reserved. MASTER is never restored. */
    fx_eq eqa=eq?*eq:(fx_eq){0};if(!fx_eq_valid(&eqa))return -1;
    w->bytes[216]=(uint8_t)(eqa.low+15);w->bytes[217]=(uint8_t)(eqa.mid+15);w->bytes[218]=(uint8_t)(eqa.high+15);w->bytes[219]=eqa.on;
    if(cc){
        if(!cc_valid(cc))return -1;
        memcpy(w->bytes+220,cc,CC_WIRE_SIZE);
        if(cc->meter_beats!=4u||cc->meter_unit!=4u){w->bytes[8]=cc->meter_beats;w->bytes[9]=cc->meter_unit;}
        w->bytes[10]=(uint8_t)(100u-cc->quant_strength);w->bytes[11]=cc->swing;
    }else w->bytes[220]=120;
    unsigned count=0;
    for(unsigned i=0;i<PV_TRACKS;i++){
        const st_track *t=&tracks[i];uint8_t *p=w->bytes+12+34*i;
        p[0]=t->mode;p[1]=t->channel;p[2]=t->enabled;p[3]=t->gate;p[4]=t->root;p[5]=t->note;
        if(t->attenuation>100||t->delay_ms>PV_OFFSET_MAX||t->pan< -100||t->pan>100||t->transpose< -PV_TRANSPOSE_MAX||t->transpose>PV_TRANSPOSE_MAX)return -1;
        p[6]=t->attenuation;p[7]=t->delay_ms;p[8]=(uint8_t)(t->pan+100);p[9]=(uint8_t)(t->transpose+PV_TRANSPOSE_MAX);
        if(!fx_valid(&t->fx)||t->quantize>PV_TIMING_MAX||t->sync>PV_TIMING_MAX)return -1;
        w->bytes[SP_V6_HEADER+2u*i]=t->quantize;w->bytes[SP_V6_HEADER+2u*i+1u]=t->sync;
        memcpy(p+10,&t->fx,24);
        for(unsigned n=0;n<128;n++){
            if(!pv_note_valid(&t->notes[n]))return -1;
            memcpy(w->bytes+SP_V5_HEADER+5u*(i*128u+n),&t->notes[n],5);
        }
        }
    /* Copy complete banks first; MAP/CLASSIC may reuse but cannot alter them. */
    for(unsigned pass=0;pass<2;pass++)for(unsigned i=0;i<PV_TRACKS;i++){
        const st_track *t=&tracks[i];
        for(unsigned kind=pass?0:SP_MULTI;kind<=(pass?SP_CLASSIC:SP_MULTI);kind++){
            pv_map_ref ref=kind<128?t->map[kind]:t->classic;
            if(kind==SP_MULTI?!t->instrument:!ref.cluster)continue;
            uint8_t *record=w->bytes+header+count*SP_RECORD;
            unsigned previous=0;
            for(;previous<count;previous++){
                uint8_t *old=w->bytes+header+previous*SP_RECORD;
                if(same_source(tracks,old,kind,ref,t->instrument)){memcpy(record,old,SP_RECORD);record[0]=(uint8_t)i;record[1]=(uint8_t)kind;record[3]=0;break;}
            }
            if(previous==count){
                int x=plan_record(v,cat,record,i,kind,ref,t->instrument,&cp);
                if(x)return x;
            }
            count++;
        }
    }
    if(progress)progress(ctx,SP_COPYING,0);
    cp.next=cp.total;
    if(mf_write_begin(v,write,sync))return -1;
    int result=-1;
    if(mf_mkdir(v,cat->root,"PROJECTS",&projects)||mf_mkdir(v,projects.cluster,name,&dir))goto done;
    for(unsigned i=0;i<count;i++){
        uint8_t *r=w->bytes+header+i*SP_RECORD;
        if(r[3]){
            int x=copy_record(v,dir.cluster,r,tracks,&cp);
            if(x){result=x;goto done;}
        }
        r[3]=0;
    }
    if(cp.done!=cp.total)goto done;
    if(!replace&&from&&from[0]){
        mf_entry old;if(mf_find_dir(v,projects.cluster,from,&old)!=1||mp_copy_banks(v,old.cluster,dir.cluster)||sg_copy_files(v,old.cluster,dir.cluster)||sl_copy_files(v,old.cluster,dir.cluster)||pr_copy_files(v,old.cluster,dir.cluster))goto done;
    }
    if(progress)progress(ctx,SP_FINALIZING,99);
    uint32_t len=header+count*SP_RECORD+4;
    put32(w->bytes+4,len);put32(w->bytes+len-4,crc(w->bytes,len-4));
    /* Resolve the new state before publishing it. */
    st_catalog active=*cat;active.category[ST_PROJECTS]=projects.cluster;
    if(decode(v,&active,dir.cluster,w,len,&active))goto done;
    if(mf_put(v,dir.cluster,filename,len,memory_read,w->bytes,replace,&e))goto done;
    result=0;
done:
    if(mf_write_end(v))return -1;
    if(mf_find_dir(v,cat->root,"PROJECTS",&projects)==1)cat->category[ST_PROJECTS]=projects.cluster;
    if(!result){
        cat->category[ST_PROJECTS]=projects.cluster;
        int rc=sp_load(v,cat,name,w,tracks,cat);
        if(!rc&&progress)progress(ctx,SP_COMPLETE,100);
        return rc;
    }
    return result;
}

int sp_save_sequence(mf_volume *v,st_catalog *cat,const char *name,int replace,sp_work *w,st_track *tracks,mf_sector_fn write,int (*sync)(void *),sp_progress progress,void *ctx,const fx_eq *eq,const cc_bank *cc,const sq_bank *seq){
    return sp_save_sequence_from(v,cat,name,replace,w,tracks,write,sync,progress,ctx,eq,cc,seq,0,(1u<<SQ_PATTERNS)-1u);
}
int sp_save_full(mf_volume *v,st_catalog *cat,const char *name,int replace,sp_work *w,st_track *tracks,mf_sector_fn write,int (*sync)(void *),sp_progress progress,void *ctx,const fx_eq *eq,const cc_bank *cc){return sp_save_sequence(v,cat,name,replace,w,tracks,write,sync,progress,ctx,eq,cc,0);}
int sp_save_fx(mf_volume *v,st_catalog *cat,const char *name,int replace,sp_work *w,st_track *tracks,mf_sector_fn write,int (*sync)(void *),sp_progress progress,void *ctx,const fx_eq *eq){return sp_save_full(v,cat,name,replace,w,tracks,write,sync,progress,ctx,eq,0);}
int sp_save(mf_volume *v,st_catalog *cat,const char *name,int replace,sp_work *w,st_track *tracks,mf_sector_fn write,int (*sync)(void *),sp_progress progress,void *ctx){return sp_save_fx(v,cat,name,replace,w,tracks,write,sync,progress,ctx,0);}

/* Explicit create-only MIDI export within a previously saved project.
 * No changes to its manifest, samples, or any external library path. */
int sp_export_midi_meter(mf_volume *v,const st_catalog *cat,const char *project,const sq_bank *bank,unsigned pattern,unsigned bpm,unsigned beats,unsigned unit,
                   const uint8_t channels[SQ_TRACKS],uint8_t *scratch,uint32_t capacity,mf_sector_fn write,int (*sync)(void *),char filename[13]){
    if(!sp_name_ok(project)||!cat->category[ST_PROJECTS]||pattern>=SQ_PATTERNS)return -1;
    mf_entry dir,e;char manifest[13];manifest_name(project,manifest);
    if(mf_find_dir(v,cat->category[ST_PROJECTS],project,&dir)!=1||mf_find_file(v,dir.cluster,manifest,&e)!=1)return -1;
    int bytes=sq_midi_export_meter(bank,pattern,bpm,beats,unit,channels,scratch,capacity);if(bytes<=0)return -1;
    char name[13]="P01_0001.MID";
    name[1]=(char)('0'+(pattern+1u)/10u);name[2]=(char)('0'+(pattern+1u)%10u);
    unsigned greatest=0,kind;mf_dir d;
    if(mf_open_dir(v,dir.cluster,&d))return -1;
    int rc;
    while((rc=mf_mut_next(&d,&e,&kind))==1){
        const char *n=e.name;
        if((n[0]!='P'&&n[0]!='p')||n[1]!=name[1]||n[2]!=name[2]||n[3]!='_')continue;
        unsigned number=0,i=4;
        for(;i<8&&n[i]>='0'&&n[i]<='9';i++)number=number*10u+(unsigned)(n[i]-'0');
        if(i==8&&n[8]=='.'&&(n[9]=='M'||n[9]=='m')&&(n[10]=='I'||n[10]=='i')&&(n[11]=='D'||n[11]=='d')&&!n[12]&&number>greatest)greatest=number;
    }
    if(rc<0||greatest==9999u)return -1;
    unsigned number=greatest+1u;
    for(unsigned i=8;i>4;){name[--i]=(char)('0'+number%10u);number/=10u;}
    if(mf_mut_find(v,dir.cluster,name,&e,&kind)!=0)return -1;
    rc=mf_write_begin(v,write,sync);if(rc)return rc;
    rc=mf_put(v,dir.cluster,name,(uint32_t)bytes,memory_read,scratch,0,&e);
    if(mf_write_end(v))return -1;
    if(!rc)memcpy(filename,name,sizeof name);
    return rc;
}

int sp_export_midi(mf_volume *v,const st_catalog *cat,const char *project,const sq_bank *bank,unsigned pattern,unsigned bpm,
                   const uint8_t channels[SQ_TRACKS],uint8_t *scratch,uint32_t capacity,mf_sector_fn write,int (*sync)(void *),char filename[13]){
    return sp_export_midi_meter(v,cat,project,bank,pattern,bpm,4,4,channels,scratch,capacity,write,sync,filename);
}
