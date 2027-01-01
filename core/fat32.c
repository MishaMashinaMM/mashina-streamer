/* SPDX-License-Identifier: GPL-3.0-only
 * Read-only FAT32 geometry based on MASHINA LOADER's usb_storage_fat.h.
 * Separate FAT/data caches and forward seek are specific to STREAM.
 */
#include "fat32.h"
#include <string.h>
#define MF_NONE UINT32_MAX
static uint16_t le16(const uint8_t *p){return (uint16_t)(p[0]|(uint16_t)p[1]<<8);}
static uint32_t le32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static int cached_sector(mf_volume *v,uint32_t lba,uint32_t *cached,uint8_t *buf){
    if(lba>=v->blocks)return -1;
    if(*cached==lba)return 0;
    *cached=MF_NONE;
    uint32_t t=v->ticks?v->ticks(v->ctx):0;
    int rc=v->read(v->ctx,lba,buf);
    if(v->ticks){
        uint32_t dt=v->ticks(v->ctx)-t;
        if(dt>v->max_read_ticks)v->max_read_ticks=dt;
    }
    v->reads++;
    if(rc){v->errors++;return -1;}
    *cached=lba;
    return 0;
}
static int sector(mf_volume *v,uint32_t lba,int fat){
    return cached_sector(v,lba,fat?&v->fat_cached:&v->data_cached,fat?v->fat:v->data);
}
static int cluster_ok(mf_volume *v,uint32_t c){return c>=2&&c<=v->max_cluster;}
static uint32_t data_lba(mf_volume *v,uint32_t c){return v->data_lba+(c-2u)*v->spc;}
static int boot(mf_volume *v,uint32_t part,uint32_t length){
    if(sector(v,part,0))return -1;
    const uint8_t *b=v->data;
    if(b[510]!=0x55||b[511]!=0xaa||le16(b+11)!=512||le16(b+17)||le16(b+22))return -1;
    uint32_t spc=b[13],reserved=le16(b+14),copies=b[16],fat=le32(b+36),total=le32(b+32);
    if(!spc||spc>128||(spc&(spc-1))||!reserved||!copies||copies>2||!fat||
       !total||total>length||reserved>=total||fat>(total-reserved)/copies)return -1;
    uint32_t rel=reserved+copies*fat,clusters=(total-rel)/spc;
    if(clusters<65525||clusters>0x0fffffed||fat<=(clusters+1)/128)return -1;
    uint32_t flags=le16(b+40),active=(flags&128)?flags&15:0,root=le32(b+44)&0x0fffffff;
    if(active>=copies||root<2||root>clusters+1)return -1;
    v->part=part;v->limit=part+total;v->fat_base=part+reserved;v->copies=copies;v->mirrored=!(flags&128);
    v->fsinfo=le16(b+48);v->backup=le16(b+50);
    if(v->fsinfo>=reserved)v->fsinfo=0;
    if(v->backup>=reserved||v->fsinfo>=reserved-v->backup)v->backup=0;
    v->fat_lba=part+reserved+active*fat;v->data_lba=part+rel;
    v->fat_sectors=fat;v->spc=spc;v->max_cluster=clusters+1;v->root=root;
    return 0;
}
int mf_mount(mf_volume *v,mf_sector_fn read,mf_ticks_fn ticks,void *ctx,uint32_t blocks){
    if(!v||!read||!blocks)return -1;
    memset(v,0,sizeof *v);v->read=read;v->ticks=ticks;v->ctx=ctx;v->blocks=blocks;
    v->data_cached=v->fat_cached=MF_NONE;
    if(!boot(v,0,blocks))return 0;
    if(sector(v,0,0)||v->data[510]!=0x55||v->data[511]!=0xaa)return -1;
    /* Standard MBR, FAT32 primary partitions only. */
    for(unsigned i=0;i<4;i++){
        const uint8_t *e=v->data+446+16*i;
        if(e[4]!=0x0b&&e[4]!=0x0c)continue;
        uint32_t p=le32(e+8),n=le32(e+12);
        if(p&&p<blocks&&n&&n<=blocks-p&&!boot(v,p,n))return 0;
        if(sector(v,0,0))return -1;
    }
    return -1;
}
static int next_cached(mf_volume *v,uint32_t c,uint32_t *n,mf_fat_cache *cache){
    if(!cluster_ok(v,c)||c/128>=v->fat_sectors)return -1;
    uint32_t lba=v->fat_lba+c/128;
    if(cache?cached_sector(v,lba,&cache->lba,cache->data):sector(v,lba,1))return -1;
    *n=le32((cache?cache->data:v->fat)+(c%128)*4)&0x0fffffff;
    if(*n>=0x0ffffff8)return 0;
    return cluster_ok(v,*n)?1:-1;
}
static int next(mf_volume *v,uint32_t c,uint32_t *n){return next_cached(v,c,n,0);}
/* Brent cycle detector, O(1) state, no additional sector reads. */
static int cycle(uint32_t c,uint32_t *anchor,uint32_t *power,uint32_t *len){
    if(c==*anchor)return -1;
    if(++*len==*power){*anchor=c;*power*=2;*len=0;}
    return 0;
}
int mf_open_dir(mf_volume *v,uint32_t cluster,mf_dir *d){
    if(!cluster_ok(v,cluster))return -1;
    memset(d,0,sizeof *d);d->v=v;d->cluster=d->cycle_anchor=cluster;d->cycle_power=1;
    return 0;
}
void mf_root(mf_volume *v,mf_dir *d){(void)mf_open_dir(v,v->root,d);}
static unsigned upper(unsigned c){return c>='a'&&c<='z'?c-'a'+'A':c;}
static int same_name(const char *a,const char *b){
    while(*a&&*b&&upper((uint8_t)*a)==upper((uint8_t)*b)){a++;b++;}
    return !*a&&!*b;
}
static uint8_t short_checksum(const uint8_t *e){
    uint8_t sum=0;
    for(unsigned i=0;i<11;i++)sum=(uint8_t)((sum>>1)|(sum<<7))+e[i];
    return sum;
}
typedef struct {uint32_t c,i;} dir_pos;
typedef struct {dir_pos sf,lf[2];unsigned n,attr;} mf_locator;
static int legal_name(const char *);
static int next_entry_ex(mf_dir *d,mf_entry *entry,unsigned want_dir,mf_locator *loc){
    mf_volume *v=d->v;
    /* Every call consumes complete LFN/SFN groups. Never trust orphaned or
       invalid LFN slots; use the short alias in that case. */
    char lfn[23]={0};unsigned pending=0,valid=0,chksum=0,seen=0,nlf=0;dir_pos lf[2];
    static const uint8_t positions[13]={1,3,5,7,9,14,16,18,20,22,24,28,30};
    while(!d->done){
        if(d->index==16*v->spc){
            uint32_t n;int rc=next(v,d->cluster,&n);
            if(rc<=0){d->done=1;return rc;}
            if(++d->steps>=v->max_cluster||cycle(n,&d->cycle_anchor,&d->cycle_power,&d->cycle_len)){d->done=1;return -1;}
            d->cluster=n;d->index=0;
        }
        uint32_t i=d->index++;
        if(sector(v,data_lba(v,d->cluster)+i/16,0)){d->done=1;return -1;}
        const uint8_t *e=v->data+(i%16)*32;
        if(!e[0]){d->done=1;return 0;}
        if(e[0]==0xe5){valid=seen=0;continue;}
        if(e[11]==0x0f){
            unsigned ord=e[0]&0x1f;
            if(e[0]&0x40){memset(lfn,0,sizeof lfn);valid=ord>=1&&ord<=2;pending=ord;chksum=e[13];nlf=0;}
            seen=1;
            if(!valid||ord!=pending||!ord||(e[0]&0xa0)||e[12]||le16(e+26)||e[13]!=chksum){valid=0;continue;}
            for(unsigned k=0;k<13;k++){
                unsigned at=(ord-1u)*13u+k;uint16_t c=le16(e+positions[k]);
                if(c==0||c==0xffff){if(at<sizeof lfn)lfn[at]=0;continue;}
                if(at>=sizeof lfn-1u||c<32||c>126||c=='/'||c==92){valid=0;break;}
                lfn[at]=(char)c;
            }
            if(nlf<2)lf[nlf++]=(dir_pos){d->cluster,i};
            pending--;continue;
        }
        int use_lfn=valid&&!pending&&chksum==short_checksum(e)&&lfn[0];
        unsigned had_lfn=seen;valid=seen=0;
        if(e[0]=='.'||(e[11]&0x08))continue;
        if(want_dir!=3&&!!(e[11]&0x10)!=(want_dir==1))continue;
        if(want_dir==3&&had_lfn&&!use_lfn)return -1; /* never mutate an unsupported alias */
        if(want_dir==0&&(e[11]&0x06||memcmp(e+8,"WAV",3)))continue;
        uint32_t c=((uint32_t)le16(e+20)<<16|le16(e+26))&0x0fffffff,size=le32(e+28);
        if(want_dir==3){if((e[11]&16)?(!cluster_ok(v,c)||size):((size||c)&&!cluster_ok(v,c)))return -1;}
        else if(want_dir!=2&&(!cluster_ok(v,c)||(want_dir==0&&size<44)))continue;
        if(loc){loc->sf=(dir_pos){d->cluster,i};loc->n=use_lfn?nlf:0;loc->attr=e[11];for(unsigned j=0;j<loc->n;j++)loc->lf[j]=lf[j];}
        memset(entry,0,sizeof *entry);entry->cluster=c;entry->size=size;
        if(use_lfn){memcpy(entry->name,lfn,sizeof lfn);return want_dir==3&&!legal_name(entry->name)?-1:1;}
        unsigned j=0;for(unsigned k=0;k<8&&e[k]!=' ';k++)entry->name[j++]=(char)e[k];
        if(e[8]!=' '){entry->name[j++]='.';for(unsigned k=8;k<11&&e[k]!=' ';k++)entry->name[j++]=(char)e[k];}
        return want_dir==3&&!legal_name(entry->name)?-1:1;
    }
    return 0;
}
static int next_entry(mf_dir *d,mf_entry *e,unsigned want_dir){return next_entry_ex(d,e,want_dir,0);}
int mf_next_wav(mf_dir *d,mf_entry *entry){return next_entry(d,entry,0);}
int mf_next_dir(mf_dir *d,mf_entry *entry){return next_entry(d,entry,1);}
int mf_find_dir(mf_volume *v,uint32_t parent,const char *name,mf_entry *entry){
    mf_dir d;if(mf_open_dir(v,parent,&d))return -1;
    int rc;while((rc=mf_next_dir(&d,entry))==1)if(same_name(name,entry->name))return 1;
    return rc;
}
int mf_open(mf_volume *v,mf_file *f,const mf_entry *e){
    if(!v||!f||!e||!cluster_ok(v,e->cluster)||!e->size)return -1;
    memset(f,0,sizeof *f);f->v=v;f->entry=*e;f->cluster=f->cycle_anchor=e->cluster;f->cycle_power=1;
    return 0;
}
int mf_seek_step(mf_file *f,uint32_t off,unsigned hops){
    if(!f||!f->v||f->failed||off>=f->entry.size)return -1;
    mf_volume *v=f->v;uint32_t target=off/(v->spc*512u);
    if(target<f->cluster_index){
        f->cluster=f->cycle_anchor=f->entry.cluster;f->cluster_index=f->cycle_len=0;f->cycle_power=1;
    }
    while(f->cluster_index<target&&hops--){
        uint32_t c;
        if(next_cached(v,f->cluster,&c,f->cache)!=1||cycle(c,&f->cycle_anchor,&f->cycle_power,&f->cycle_len)){
            f->failed=1;return -1;
        }
        f->cluster=c;f->cluster_index++;
    }
    return f->cluster_index<target;
}
int mf_read_at(void *ctx,uint32_t off,uint8_t *out,uint32_t n){
    mf_file *f=ctx;mf_volume *v=f->v;
    if(f->failed||off>f->entry.size||n>f->entry.size-off)return -1;
    uint32_t cs=v->spc*512u;
    if(off/cs<f->cluster_index){
        f->cluster=f->cycle_anchor=f->entry.cluster;f->cluster_index=f->cycle_len=0;f->cycle_power=1;
    }
    while(n){
        while(f->cluster_index<off/cs){
            uint32_t c;
            if(next_cached(v,f->cluster,&c,f->cache)!=1||cycle(c,&f->cycle_anchor,&f->cycle_power,&f->cycle_len))goto fail;
            f->cluster=c;f->cluster_index++;
        }
        if(sector(v,data_lba(v,f->cluster)+(off%cs)/512u,0))goto fail;
        uint32_t at=off%512u,z=512u-at;
        if(z>n)z=n;
        memcpy(out,v->data+at,z);out+=z;off+=z;n-=z;
    }
    return 0;
fail:
    f->failed=1;return -1;
}

int mf_next_file(mf_dir *d,mf_entry *e){return next_entry(d,e,2);}
int mf_find_file(mf_volume *v,uint32_t parent,const char *name,mf_entry *e){
    mf_dir d;if(mf_open_dir(v,parent,&d))return -1;
    int rc;while((rc=mf_next_file(&d,e))==1)if(same_name(name,e->name))return 1;
    return rc;
}
/* Foreground FAT32 writer: allocate new chains, never modify existing payload.
   Directory entry is published only after data and FAT synchronization. */
static void put16(uint8_t *p,uint32_t n){p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8);}
static void put32(uint8_t *p,uint32_t n){put16(p,n);put16(p+2,n>>16);}
static int write_bad(mf_volume *v){v->write_failed=1;return -1;}
static int write_block(mf_volume *v,uint32_t lba,uint8_t *buf){
    if(!v->writing||v->write_failed||lba<v->part||lba>=v->limit)return write_bad(v);
    v->data_cached=v->fat_cached=MF_NONE;
    if(v->write(v->ctx,lba,buf))return write_bad(v);
    /* The transport invalidates its cached read before each WRITE. */
    uint8_t check[512];
    if(v->read(v->ctx,lba,check)||memcmp(check,buf,512))return write_bad(v);
    return 0;
}
static int flush(mf_volume *v){return v->write_failed||v->sync(v->ctx)?write_bad(v):0;}
static int fat_set(mf_volume *v,uint32_t c,uint32_t n){
    if(c<1||c>v->max_cluster)return write_bad(v);
    uint32_t lba=v->fat_lba+c/128,off=(c%128)*4;
    uint8_t b[512];
    if(sector(v,lba,1))return write_bad(v);
    memcpy(b,v->fat,512);uint32_t old=le32(b+off);
    if(v->mirrored&&v->copies==2){
        if(sector(v,v->fat_base+v->fat_sectors+c/128,1)||memcmp(b,v->fat,512))return write_bad(v);
    }
    put32(b+off,(old&0xf0000000)|(n&0x0fffffff));
    if(write_block(v,lba,b))return -1;
    if(v->mirrored&&v->copies==2&&write_block(v,v->fat_base+v->fat_sectors+c/128,b))return -1;
    return 0;
}
static int fsinfo_unknown(mf_volume *v,uint32_t rel){
    if(!rel)return 0;
    uint32_t lba=v->part+rel;
    if(sector(v,lba,0))return write_bad(v);
    if(le32(v->data)!=0x41615252u||le32(v->data+484)!=0x61417272u||le32(v->data+508)!=0xaa550000u)return 0;
    put32(v->data+488,MF_NONE);put32(v->data+492,MF_NONE);
    return write_block(v,lba,v->data);
}
int mf_write_begin(mf_volume *v,mf_sector_fn write,int (*sync)(void *)){
    if(!write||!sync||v->writing||v->write_failed||sector(v,v->fat_lba,1))return -1;
    uint32_t flags=le32(v->fat+4)&0x0fffffff;
    if((flags&0x0c000000)!=0x0c000000)return MF_WRITE_DIRTY; /* repair on PC */
    if(sync(v->ctx))return -1;
    v->write=write;v->sync=sync;v->writing=1;v->alloc_hint=2;
    if(fat_set(v,1,flags&~0x08000000u)||fsinfo_unknown(v,v->fsinfo)||
       (v->backup&&v->fsinfo&&fsinfo_unknown(v,v->backup+v->fsinfo))||flush(v)){v->writing=0;return -1;}
    return 0;
}
int mf_write_end(mf_volume *v){
    if(!v->writing)return -1;
    int rc=-1;
    if(!v->write_failed&&!flush(v)&&!sector(v,v->fat_lba,1)){
        uint32_t flags=le32(v->fat+4)&0x0fffffff;
        if(!fat_set(v,1,flags|0x08000000u)&&!flush(v))rc=0;
    }
    v->writing=0;if(rc)v->write_failed=1;return rc;
}
static int allocate(mf_volume *v,uint32_t *out){
    uint32_t c=v->alloc_hint;
    for(uint32_t i=0;i<v->max_cluster-1;i++){
        if(sector(v,v->fat_lba+c/128,1))return write_bad(v);
        if(!(le32(v->fat+(c%128)*4)&0x0fffffff)){
            if(fat_set(v,c,0x0fffffff))return -1;
            *out=c;v->alloc_hint=c==v->max_cluster?2:c+1;return 0;
        }
        c=c==v->max_cluster?2:c+1;
    }
    return -1;
}
static int zero_cluster(mf_volume *v,uint32_t c){
    uint8_t b[512]={0};
    for(uint32_t i=0;i<v->spc;i++)if(write_block(v,data_lba(v,c)+i,b))return -1;
    return 0;
}
static int free_chain(mf_volume *v,uint32_t c){
    for(uint32_t i=0;i<v->max_cluster;i++){
        uint32_t n;int rc=next(v,c,&n);
        if(rc<0||fat_set(v,c,0))return write_bad(v);
        if(!rc){v->alloc_hint=2;return 0;}
        c=n;
    }
    return write_bad(v);
}
static int pos_next(mf_volume *v,dir_pos *p,int grow){
    if(++p->i<16*v->spc)return 1;
    uint32_t n;int rc=next(v,p->c,&n);
    if(rc==0&&grow){
        if(allocate(v,&n))return v->write_failed?-1:MF_NO_SPACE;
        if(zero_cluster(v,n)||fat_set(v,p->c,n))return write_bad(v);
        rc=1;
    }
    if(rc==1){p->c=n;p->i=0;}return rc;
}
static int slot_read(mf_volume *v,dir_pos p,uint8_t *e){
    if(sector(v,data_lba(v,p.c)+p.i/16,0))return write_bad(v);
    memcpy(e,v->data+(p.i%16)*32,32);return 0;
}
static int slot_write(mf_volume *v,dir_pos p,const uint8_t *e){
    uint32_t lba=data_lba(v,p.c)+p.i/16;
    if(sector(v,lba,0))return write_bad(v);
    memcpy(v->data+(p.i%16)*32,e,32);return write_block(v,lba,v->data);
}
static int legal_name(const char *s){
    unsigned n=0;
    if(!*s||*s=='.'||*s==' ')return 0;
    while(s[n]){
        unsigned c=(uint8_t)s[n++];
        if(n>22||c<32||c>126||c=='"'||c=='*'||c=='/'||c==':'||c=='<'||c=='>'||c=='?'||c==92||c=='|')return 0;
    }
    return s[n-1]!='.'&&s[n-1]!=' ';
}
static int raw_name(mf_volume *v,uint32_t parent,const uint8_t alias[11]){
    dir_pos p={parent,0};uint8_t e[32];
    for(uint32_t i=0;i<v->max_cluster;i++){
        for(;p.i<16*v->spc;p.i++){
            if(slot_read(v,p,e))return -1;
            if(!e[0])return 0;
            if(e[0]!=0xe5&&e[11]!=15&&!memcmp(e,alias,11))return 1;
        }
        uint32_t n;int rc=next(v,p.c,&n);if(rc<=0)return rc;p.c=n;p.i=0;
    }
    return -1;
}
static int alias_make(mf_volume *v,uint32_t parent,const char *name,uint8_t a[11],unsigned *lfn){
    unsigned n=0,dot=0;while(name[n]){if(name[n]=='.')dot=n;n++;}
    unsigned base=dot?dot:n,ext=dot?n-dot-1:0;
    memset(a,' ',11);
    int simple=base<=8&&ext<=3;
    for(unsigned i=0;i<n&&simple;i++){
        unsigned c=(uint8_t)name[i];
        if(i==dot&&dot)continue;
        if(!((c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'))simple=0;
        else a[i<base?i:8+i-dot-1]=(uint8_t)c;
    }
    if(simple){int rc=raw_name(v,parent,a);if(rc<0)return -1;if(!rc){*lfn=0;return 0;} }
    memset(a,' ',11);if(ext<=3)for(unsigned i=0;i<ext;i++)a[8+i]=(uint8_t)upper((uint8_t)name[dot+1+i]);
    a[0]='~';uint32_t h=2166136261u;for(unsigned j=0;j<n;j++)h=(h^(uint8_t)name[j])*16777619u;
    for(uint32_t k=0;k<9999999;k++){
        uint32_t x=(h%9999999u+k)%9999999u+1;for(int i=7;i>=1;i--){a[i]=(uint8_t)('0'+x%10);x/=10;}
        int rc=raw_name(v,parent,a);if(rc<0)return -1;if(!rc){*lfn=(n+12)/13;return 0;}
    }
    return -1;
}
static void entry_make(uint8_t e[32],const uint8_t alias[11],unsigned attr,uint32_t c,uint32_t size){
    memset(e,0,32);memcpy(e,alias,11);e[11]=(uint8_t)attr;
    put16(e+20,c>>16);put16(e+26,c);put32(e+28,size);
    put16(e+16,0x21);put16(e+18,0x21);put16(e+24,0x21);
}
/* Append at the logical end (never reuse a deleted LFN chain). Keep a zero
   terminator beyond the group before publishing, including across clusters. */
static int append_entry(mf_volume *v,uint32_t parent,const char *name,unsigned attr,uint32_t c,uint32_t size){
    uint8_t alias[11],e[32];unsigned lfn;
    if(alias_make(v,parent,name,alias,&lfn))return -1;
    dir_pos p={parent,0};uint32_t steps=0;
    for(;;){
        if(slot_read(v,p,e))return -1;
        if(!e[0])break;
        if(++steps/(16*v->spc)>=v->max_cluster)return write_bad(v);
        int rc=pos_next(v,&p,1);if(rc!=1)return rc==MF_NO_SPACE?rc:write_bad(v);
    }
    dir_pos slots[4];slots[0]=p;
    for(unsigned j=1;j<=lfn+1;j++){int rc=pos_next(v,&p,1);if(rc!=1)return rc==MF_NO_SPACE?rc:write_bad(v);slots[j]=p;}
    memset(e,0,32);for(unsigned j=lfn+1;j>0;j--)if(slot_write(v,slots[j],e))return -1;
    static const uint8_t offsets[13]={1,3,5,7,9,14,16,18,20,22,24,28,30};
    unsigned len=0;while(name[len])len++;
    for(unsigned j=0;j<lfn;j++){
        unsigned ord=lfn-j;memset(e,0,32);e[0]=(uint8_t)(ord|(j?0:0x40));e[11]=15;e[13]=short_checksum(alias);
        for(unsigned k=0;k<13;k++){unsigned at=(ord-1)*13+k;put16(e+offsets[k],at<len?(uint8_t)name[at]:at==len?0:0xffff);}
        if(slot_write(v,slots[j],e))return -1;
    }
    entry_make(e,alias,attr,c,size);
    return flush(v)||slot_write(v,slots[lfn],e)||flush(v)?-1:0;
}
int mf_mkdir(mf_volume *v,uint32_t parent,const char *name,mf_entry *out){
    if(!v->writing||!legal_name(name)||!cluster_ok(v,parent))return -1;
    int rc=mf_find_dir(v,parent,name,out);if(rc)return rc==1?0:-1;
    if(mf_find_file(v,parent,name,out)!=0)return -1;
    uint32_t c;if(allocate(v,&c))return v->write_failed?-1:MF_NO_SPACE;
    if(zero_cluster(v,c))return -1;
    uint8_t b[512]={0};
    entry_make(b,(const uint8_t *)".          ",16,c,0);
    entry_make(b+32,(const uint8_t *)"..         ",16,parent==v->root?0:parent,0);
    if(write_block(v,data_lba(v,c),b)||flush(v))return write_bad(v);
    int publish=append_entry(v,parent,name,16,c,0);
    if(publish==MF_NO_SPACE){if(free_chain(v,c))return -1;return MF_NO_SPACE;}
    if(publish)return write_bad(v);
    return mf_find_dir(v,parent,name,out)==1?0:write_bad(v);
}
int mf_put(mf_volume *v,uint32_t parent,const char *name,uint32_t size,mf_source_fn source,void *ctx,int replace,mf_entry *out){
    if(!v->writing||!legal_name(name)||!size||!source||!cluster_ok(v,parent))return -1;
    mf_dir d;if(mf_open_dir(v,parent,&d))return -1;
    mf_entry old;int rc;unsigned found=0;dir_pos oldpos={0,0};
    while((rc=mf_next_file(&d,&old))==1)if(same_name(name,old.name)){found=1;oldpos=(dir_pos){d.cluster,d.index-1};break;}
    if(rc<0||(found&&!replace)||mf_find_dir(v,parent,name,out)!=0)return -1;
    uint32_t head=0,tail=0,off=0;uint8_t b[512];int failure=-1;
    while(off<size){
        uint32_t c;if(allocate(v,&c)){failure=v->write_failed?-1:MF_NO_SPACE;goto fail;}
        if(!head)head=c;else if(fat_set(v,tail,c))return -1;
        tail=c;
        for(uint32_t i=0;i<v->spc&&off<size;i++){
            uint32_t n=size-off;if(n>512)n=512;
            memset(b,0,512);if(source(ctx,off,b,n))goto fail;
            if(write_block(v,data_lba(v,c)+i,b))return -1;
            off+=n;
        }
    }
    if(flush(v))return -1;
    if(found){
        uint8_t e[32];if(slot_read(v,oldpos,e))return -1;
        put16(e+20,head>>16);put16(e+26,head);put32(e+28,size);
        if(slot_write(v,oldpos,e)||flush(v))return -1;
        if(old.cluster&&free_chain(v,old.cluster))return -1;
    }else{
        int publish=append_entry(v,parent,name,32,head,size);
        if(publish==MF_NO_SPACE){failure=publish;goto fail;}
        if(publish)return write_bad(v);
    }
    return mf_find_file(v,parent,name,out)==1?0:write_bad(v);
fail:
    if(head&&!v->write_failed&&free_chain(v,head))return -1;
    return failure;
}

/* Strict, exact-identity operations for the SEL file manager. */
int mf_mut_legal(const char *name){return name&&legal_name(name);}
int mf_mut_next(mf_dir *d,mf_entry *e,unsigned *dir){
    mf_locator l;int rc=next_entry_ex(d,e,3,&l);if(rc==1)*dir=!!(l.attr&16);return rc;
}
static int mut_locate(mf_volume *v,uint32_t parent,const char *name,mf_entry *out,mf_locator *l){
    mf_dir d;if(mf_open_dir(v,parent,&d))return -1;
    int rc;while((rc=next_entry_ex(&d,out,3,l))==1)if(same_name(name,out->name))return 1;
    return rc;
}
int mf_mut_find(mf_volume *v,uint32_t parent,const char *name,mf_entry *out,unsigned *dir){
    mf_locator l;int rc=mut_locate(v,parent,name,out,&l);if(rc==1)*dir=!!(l.attr&16);return rc;
}
static int identity(mf_volume *v,uint32_t parent,const mf_entry *e,unsigned dir,mf_locator *l){
    mf_entry found;
    return mut_locate(v,parent,e->name,&found,l)==1&&found.cluster==e->cluster&&found.size==e->size&&!!(l->attr&16)==!!dir?0:-1;
}
int mf_mut_parent(mf_volume *v,uint32_t c,uint32_t *parent){
    if(!cluster_ok(v,c)||c==v->root)return -1;
    if(sector(v,data_lba(v,c),0))return -1;
    const uint8_t *p=v->data,*q=p+32;
    uint32_t self=((uint32_t)le16(p+20)<<16|le16(p+26))&0x0fffffffu;
    uint32_t par=((uint32_t)le16(q+20)<<16|le16(q+26))&0x0fffffffu;
    if(memcmp(p,".          ",11)||memcmp(q,"..         ",11)||!(p[11]&16)||!(q[11]&16)||self!=c)return -1;
    if(!par)par=v->root;
    if(!cluster_ok(v,par)||par==c)return -1;
    *parent=par;return 0;
}
/* Validate the whole owned chain, including mirrored FAT entries, before
   unlinking any directory reference. A clean flag is not a full fsck. */
static int mut_chain(mf_volume *v,uint32_t c,uint32_t size,unsigned dir){
    if(!c)return !dir&&!size?0:-1;
    uint32_t bytes=v->spc*512u,expected=size/bytes+!!(size%bytes),anchor=c,power=1,len=0;
    if(!dir&&!expected)return -1;
    for(uint32_t n=1;n<=v->max_cluster;n++){
        if(!cluster_ok(v,c))return -1;
        uint32_t nextc;int rc=next(v,c,&nextc);if(rc<0)return -1;
        if(v->mirrored&&v->copies==2){
            uint32_t lba=v->fat_base+v->fat_sectors+c/128;
            if(sector(v,lba,1)||(le32(v->fat+(c%128)*4)&0x0fffffffu)!=nextc)return -1;
        }
        if(!rc)return dir||n==expected?0:-1;
        if((!dir&&n>=expected)||cycle(nextc,&anchor,&power,&len))return -1;
        c=nextc;
    }
    return -1;
}
/* Worst-case LFN/SFN publication slots needed for a metadata rename
   batch. Existing unused directory tail counts toward the requirement.
   No FAT allocation occurs during this preflight. */
int mf_mut_name_clusters(mf_volume *v,uint32_t parent,unsigned slots,uint32_t *need){
    *need=0;if(!slots)return 0;
    if(mut_chain(v,parent,0,1))return -1;
    /* Include the end marker following the last new entry. */
    slots++;dir_pos p={parent,0};uint32_t steps=0;unsigned empty=0;uint8_t e[32];
    for(;;){
        if(sector(v,data_lba(v,p.c)+p.i/16,0))return -1;
        e[0]=v->data[(p.i%16)*32];
        if(!e[0])empty=1;
        if(empty&&!--slots)return 0;
        if(++steps/(16*v->spc)>=v->max_cluster)return -1;
        int rc=pos_next(v,&p,0);if(rc<0)return -1;
        if(!rc){*need=slots/(16u*v->spc)+!!(slots%(16u*v->spc));return 0;}
    }
}
int mf_mut_has_free(mf_volume *v,uint32_t need){
    if(!need)return 1;
    /* Read and compare whole mirrored sectors, not one USB read per FAT entry. */
    uint8_t b[512];
    for(uint32_t c=2;c<=v->max_cluster;){
        if(sector(v,v->fat_lba+c/128u,1))return -1;
        memcpy(b,v->fat,512);
        if(v->mirrored&&v->copies==2&&(sector(v,v->fat_base+v->fat_sectors+c/128u,1)||memcmp(b,v->fat,512)))return -1;
        unsigned end=128u-c%128u;
        for(unsigned i=0;i<end&&c<=v->max_cluster;i++,c++)if(!(le32(b+4u*(c%128u))&0x0fffffffu)&&!--need)return 1;
    }
    return 0;
}
int mf_mut_validate(mf_volume *v,uint32_t parent,const mf_entry *e,unsigned dir){
    mf_locator l;if(identity(v,parent,e,dir,&l)||mut_chain(v,e->cluster,e->size,dir))return -1;
    if(dir){uint32_t p;if(mf_mut_parent(v,e->cluster,&p)||p!=parent)return -1;}
    return 0;
}
static int unlink_slots(mf_volume *v,const mf_locator *l){
    uint8_t e[32];
    /* First remove the published SFN, then its validated LFN slots. */
    if(slot_read(v,l->sf,e))return -1;
    e[0]=0xe5;if(slot_write(v,l->sf,e)||flush(v))return -1;
    for(unsigned i=0;i<l->n;i++){
        if(slot_read(v,l->lf[i],e))return -1;
        e[0]=0xe5;if(slot_write(v,l->lf[i],e))return -1;
    }
    return flush(v);
}
int mf_mut_remove(mf_volume *v,uint32_t parent,const mf_entry *e,unsigned dir){
    mf_locator l;if(!v->writing||v->write_failed||identity(v,parent,e,dir,&l)||mf_mut_validate(v,parent,e,dir))return -1;
    if(dir){mf_dir d;mf_entry child;unsigned kind;if(mf_open_dir(v,e->cluster,&d)||mf_mut_next(&d,&child,&kind)!=0)return -1;}
    if(unlink_slots(v,&l)||(e->cluster&&free_chain(v,e->cluster))||flush(v))return write_bad(v);
    return 0;
}
int mf_mut_rename(mf_volume *v,uint32_t parent,const mf_entry *e,unsigned dir,const char *name,mf_entry *out){
    mf_locator old;if(!v->writing||v->write_failed||!legal_name(name)||identity(v,parent,e,dir,&old)||mf_mut_validate(v,parent,e,dir))return -1;
    if(same_name(name,e->name)){*out=*e;return 0;}
    mf_entry conflict;unsigned kind;if(mf_mut_find(v,parent,name,&conflict,&kind)!=0)return -1;
    /* Only the name changes; the old chain is never freed. The dirty flag
       remains set if publication/unlink is interrupted (PC repair needed). */
    int publish=append_entry(v,parent,name,old.attr,e->cluster,e->size);
    if(publish==MF_NO_SPACE)return publish;
    if(publish||unlink_slots(v,&old))return write_bad(v);
    if(mf_mut_find(v,parent,name,out,&kind)!=1||kind!=dir||out->cluster!=e->cluster||out->size!=e->size)return write_bad(v);
    return 0;
}
typedef struct {mf_file file;mf_copy_progress_fn progress;void *ctx;} mut_copy_source;
static int mut_copy_read(void *ctx,uint32_t off,uint8_t *buf,uint32_t n){
    mut_copy_source *s=ctx;int rc=mf_read_at(&s->file,off,buf,n);
    if(!rc&&s->progress)s->progress(s->ctx,off+n);
    return rc;
}
int mf_mut_copy(mf_volume *v,uint32_t parent,const mf_entry *e,uint32_t dest,const char *name,int replace,mf_entry *out,mf_copy_progress_fn progress,void *ctx){
    if(!v->writing||v->write_failed||!legal_name(name)||mf_mut_validate(v,parent,e,0))return -1;
    mf_entry old;unsigned dir;int found=mf_mut_find(v,dest,name,&old,&dir);
    if(found<0||(found&&(dir||!replace||(old.cluster==e->cluster&&old.cluster)||mf_mut_validate(v,dest,&old,0))))return -1;
    if(parent==dest&&same_name(name,e->name))return -1;
    if(!e->size){
        /* Preserve legitimate empty files too. */
        if(found){
            mf_locator l;uint8_t raw[32];
            if(identity(v,dest,&old,0,&l)||slot_read(v,l.sf,raw))return -1;
            put16(raw+20,0);put16(raw+26,0);put32(raw+28,0);
            if(slot_write(v,l.sf,raw)||flush(v)||(old.cluster&&free_chain(v,old.cluster)))return write_bad(v);
        }else{int publish=append_entry(v,dest,name,32,0,0);if(publish)return publish==MF_NO_SPACE?publish:write_bad(v);}
        return mf_mut_find(v,dest,name,out,&dir)==1&&!dir?0:write_bad(v);
    }
    mut_copy_source src={.progress=progress,.ctx=ctx};if(mf_open(v,&src.file,e))return -1;
    return mf_put(v,dest,name,e->size,mut_copy_read,&src,replace,out);
}

/* Exclusive recording extent: reserve a contiguous run before capture so
   audio-time writes never need FAT allocation or directory traversal.
   Reuse the checked writer (including physical sector readback). No existing
   file is modified or published until the final header is written and synced. */
static int record_extent(mf_volume *v,uint32_t first,uint32_t count,unsigned reserve){
    for(uint32_t c=first,left=count;left;){
        uint32_t n=128u-c%128u;if(n>left)n=left;
        uint32_t lba=v->fat_lba+c/128u;uint8_t b[512];
        if(sector(v,lba,1))return write_bad(v);
        memcpy(b,v->fat,512);
        if(v->mirrored&&v->copies==2){
            if(sector(v,v->fat_base+v->fat_sectors+c/128u,1)||memcmp(b,v->fat,512))return write_bad(v);
        }
        for(uint32_t i=0;i<n;i++){
            uint8_t *p=b+4u*((c+i)%128u);
            uint32_t old=le32(p),expected=left-i==1u?0x0fffffffu:c+i+1u;
            if((old&0x0fffffffu)!=(reserve?0u:expected))return write_bad(v);
            put32(p,(old&0xf0000000u)|(reserve?expected:0u));
        }
        if(write_block(v,lba,b))return -1;
        if(v->mirrored&&v->copies==2&&write_block(v,v->fat_base+v->fat_sectors+c/128u,b))return -1;
        c+=n;left-=n;
    }
    return 0;
}
static int record_find_extent(mf_volume *v,uint32_t need,uint32_t *first){
    uint32_t run=0;
    for(uint32_t c=2;c<=v->max_cluster;c++){
        if(sector(v,v->fat_lba+c/128u,1))return write_bad(v);
        if(le32(v->fat+4u*(c%128u))&0x0fffffffu)run=0;
        else if(++run==need){*first=c+1u-need;return 0;}
    }
    return -2; /* insufficient contiguous free space, no extent changes */
}
static int record_unique(mf_volume *v,uint32_t parent,const char *name){
    mf_entry e;
    return mf_find_file(v,parent,name,&e)==0&&mf_find_dir(v,parent,name,&e)==0;
}
static int record_reserve(mf_volume *v,mf_record *r,uint32_t max_pcm){
    uint32_t size=max_pcm+44u,cs=v->spc*512u,need=size/cs+!!(size%cs),first;
    if(need>v->max_cluster-1u)return -2;
    int rc=record_find_extent(v,need,&first);if(rc)return rc;
    if(record_extent(v,first,need,1)||flush(v))return -1;
    memset(r,0,sizeof *r);r->v=v;r->first=first;r->reserved=need;r->limit=max_pcm;r->size=44u;
    return 0;
}
int mf_record_open(mf_volume *v,mf_record *r,uint32_t parent,const char *name,uint32_t rate,uint32_t max_pcm){
    if(!v||!r||!name||!v->writing||v->write_failed||!cluster_ok(v,parent)||!legal_name(name)||
       (rate!=11025&&rate!=22050&&rate!=44100)||!max_pcm||(max_pcm&1u)||max_pcm>UINT32_MAX-44u||
       !record_unique(v,parent,name))return -1;
    unsigned name_len=0;while(name[name_len])name_len++;if(name_len>=sizeof r->name)return -1;
    int rc=record_reserve(v,r,max_pcm);if(rc)return rc;
    r->parent=parent;r->rate=rate;memcpy(r->name,name,name_len+1u);return 0;
}
/* Grow in bounded, batch-aligned extents. Search begins after the last
   allocation; never reserve allocated clusters or modify other chains. */
static int record_grow(mf_record *r,uint32_t need){
    mf_volume *v=r->v;
    if(!r->run_cap)return -2;
    uint32_t unit=v->spc>=MF_RECORD_BATCH_SECTORS?1u:MF_RECORD_BATCH_SECTORS/v->spc;
    uint32_t goal=(2u*1024u*1024u)/(v->spc*512u);
    if(r->grow_limit&&goal>r->grow_limit)goal=r->grow_limit;
    if(goal<unit)goal=unit;
    uint32_t run=0,first=0,c=v->alloc_hint;
    uint32_t scan=v->max_cluster-1u;if(r->grow_limit&&scan>256u)scan=256u;
    for(uint32_t i=0;i<scan;i++){
        if(sector(v,v->fat_lba+c/128u,1))return write_bad(v);
        if(!(le32(v->fat+4u*(c%128u))&0x0fffffffu)){
            if(!run)first=c;
            run++;
            if(run>=goal)break;
        }else{
            if(run>=unit)break;
            run=0;
        }
        if(c==v->max_cluster){if(run>=unit)break;run=0;c=2;}else c++;
    }
    run-=run%unit;
    if(!run)return -2;
    unsigned merge=r->run_count&&r->tail+1u==first;
    if(!merge&&r->run_count==r->run_cap)return -2;
    if(record_extent(v,first,run,1))return -1;
    if(r->tail&&fat_set(v,r->tail,first))return -1;
    if(!r->first)r->first=first;
    if(merge)r->runs[r->run_count-1u].count+=run;else r->runs[r->run_count++]=(mf_record_run){first,run};
    r->tail=first+run-1u;r->reserved+=run;
    v->alloc_hint=r->tail==v->max_cluster?2:r->tail+1u;
    if(flush(v))return -1;
    return r->reserved>=need?0:1;
}
int mf_record_open_stream(mf_volume *v,mf_record *r,uint32_t parent,const char *name,uint32_t rate,mf_record_run *runs,unsigned cap){
    if(!v||!r||!name||!runs||!cap||!v->writing||v->write_failed||!cluster_ok(v,parent)||!legal_name(name)||
       (rate!=11025&&rate!=22050&&rate!=44100)||!record_unique(v,parent,name))return -1;
    unsigned len=0;while(name[len])len++;if(len>=sizeof r->name)return -1;
    /* Ensure directory terminator and worst-case LFN slots before capture,
       so final publication never needs to allocate when the volume is full. */
    dir_pos p={parent,0};uint8_t e[32];
    for(uint32_t i=0;;i++){
        if(slot_read(v,p,e))return write_bad(v);
        if(!e[0])break;
        if(i/(16u*v->spc)>=v->max_cluster||pos_next(v,&p,0)!=1)return write_bad(v);
    }
    /* A newly extended directory may be needed. Check free space explicitly
       before pos_next's allocating path. */
    for(unsigned i=0;i<3;i++){
        if(p.i+1u==16u*v->spc){
            uint32_t n;int rc=next(v,p.c,&n);
            if(rc<0)return write_bad(v);
            if(!rc){if(allocate(v,&n))return v->write_failed?-1:-2;
                if(zero_cluster(v,n)||fat_set(v,p.c,n))return -1;}
            p.c=n;p.i=0;
        }else p.i++;
    }
    memset(r,0,sizeof *r);r->v=v;r->parent=parent;r->rate=rate;r->limit=MF_RECORD_MAX_PCM;r->size=44u;r->streaming=1;r->runs=runs;r->run_cap=cap;
    memcpy(r->name,name,len+1u);
    int rc=record_grow(r,1);
    if(rc){if(!r->first)r->v=0;return rc;}
    return 0;
}
int mf_record_set_stream(mf_record *r,mf_record_write_fn write,mf_record_read_fn readback,mf_verify_progress_fn progress){
    if(!r||!r->streaming||!r->v||r->size!=44u||r->batch||!write||!readback)return -1;
    r->batch=write;r->readback=readback;r->verify_progress=progress;r->stream_crc=~0u;
    return 0;
}
int mf_record_open_scratch(mf_volume *v,mf_record *r,uint32_t bytes){
    if(!v||!r||!v->writing||v->write_failed||!bytes||bytes>MF_SCRATCH_MAX_BYTES||bytes%MF_RECORD_BATCH_BYTES)return -1;
    return record_reserve(v,r,bytes-44u);
}
int mf_record_set_batch(mf_record *r,mf_checked_blocks_fn fn){
    if(!r||!r->v||!r->parent||!r->v->writing||r->v->write_failed||r->size!=44u||r->batch||!fn)return -1;
    r->batch=fn;return 0;
}
int mf_record_set_deferred(mf_record *r,mf_record_write_fn write,mf_record_read_fn readback,
                           uint32_t *checksums,uint32_t capacity,mf_verify_progress_fn progress){
    if(!r||!r->v||!r->v->writing||r->v->write_failed||r->size!=44u||r->batch||
       !write||!readback||!checksums||capacity<(r->limit+44u)/MF_RECORD_BATCH_BYTES)return -1;
    r->readback=readback;r->checksums=checksums;r->checksum_cap=capacity;
    r->verify_progress=progress;r->checksum_count=0;r->batch=write;return 0;
}
/* IEEE CRC32, nibble table keeps code/ROM small and avoids bit-at-a-time
   work in the recording path. Include the entire physical batch. */
static uint32_t record_crc_update(uint32_t crc,const uint8_t *p){
    static const uint32_t table[16]={0,0x1db71064u,0x3b6e20c8u,0x26d930acu,
        0x76dc4190u,0x6b6b51f4u,0x4db26158u,0x5005713cu,
        0xedb88320u,0xf00f9344u,0xd6d6a3e8u,0xcb61b38cu,
        0x9b64c2b0u,0x86d3d2d4u,0xa00ae278u,0xbdbdf21cu};
    for(unsigned i=0;i<MF_RECORD_BATCH_BYTES;i++){
        crc^=p[i];crc=(crc>>4)^table[crc&15u];crc=(crc>>4)^table[crc&15u];
    }
    return crc;
}
static uint32_t record_crc32(const uint8_t *p){return ~record_crc_update(~0u,p);}
/* Translate only through our exclusive allocation descriptors. No FAT
   reads in the live batch path, and no following untrusted FAT links. */
static int record_sector_lba(mf_record *r,uint32_t off,uint32_t *lba){
    mf_volume *v=r->v;
    if(off>=r->reserved*v->spc)return write_bad(v);
    if(!r->streaming){*lba=data_lba(v,r->first)+off;return 0;}
    uint32_t idx=off/v->spc;
    if(idx<r->map_base){r->map_index=0;r->map_base=0;}
    while(r->map_index<r->run_count){
        mf_record_run *run=&r->runs[r->map_index];
        if(idx-r->map_base<run->count){*lba=data_lba(v,run->first+idx-r->map_base)+off%v->spc;return 0;}
        r->map_base+=run->count;r->map_index++;
    }
    return write_bad(v);
}
/* Confirm the allocated FAT links independently before publishing or
   releasing. A corrupt chain cannot cause a write to any unrelated file. */
static int record_validate_runs(mf_record *r){
    mf_volume *v=r->v;uint32_t sum=0;
    for(unsigned j=0;j<r->run_count;j++){
        mf_record_run *run=&r->runs[j];
        for(uint32_t off=0;off<run->count;){
            uint32_t c=run->first+off,n=128u-c%128u;if(n>run->count-off)n=run->count-off;
            uint32_t lba=v->fat_lba+c/128u;uint8_t primary[512];
            if(sector(v,lba,1))return write_bad(v);
            memcpy(primary,v->fat,512);
            if(v->mirrored&&v->copies==2&&(sector(v,v->fat_base+v->fat_sectors+c/128u,1)||memcmp(primary,v->fat,512)))return write_bad(v);
            for(uint32_t i=0;i<n;i++){
                uint32_t expected=off+i+1u<run->count?c+i+1u:j+1u<r->run_count?r->runs[j+1u].first:0x0fffffffu;
                if((le32(primary+4u*((c+i)%128u))&0x0fffffffu)!=expected)return write_bad(v);
            }
            off+=n;
        }
        sum+=run->count;
    }
    return sum==r->reserved?0:write_bad(v);
}
static int record_batch_lba(mf_record *r,uint32_t off,uint32_t *lba){
    mf_volume *v=r->v;const unsigned count=MF_RECORD_BATCH_SECTORS;
    uint32_t extent=r->reserved*v->spc,base,last;
    if(!v->writing||v->write_failed||off>=extent||count>extent-off||
       record_sector_lba(r,off,&base)||record_sector_lba(r,off+count-1u,&last)||
       last!=base+count-1u||base<v->data_lba||base>=v->limit||count>v->limit-base)return write_bad(v);
    *lba=base;return 0;
}
static int record_batch_write(mf_record *r,uint32_t off){
    mf_volume *v=r->v;uint32_t lba,crc=0;
    if(record_batch_lba(r,off,&lba))return -1;
    if(r->readback){
        if((!r->streaming&&r->checksum_count>=r->checksum_cap)||off/MF_RECORD_BATCH_SECTORS!=r->checksum_count||
           off%MF_RECORD_BATCH_SECTORS)return write_bad(v);
        crc=r->streaming?record_crc_update(r->stream_crc,r->sector):record_crc32(r->sector);
    }
    v->data_cached=v->fat_cached=MF_NONE;
    if(r->batch(v->ctx,lba,r->sector,MF_RECORD_BATCH_SECTORS))return write_bad(v);
    if(r->readback){if(r->streaming)r->stream_crc=crc;else r->checksums[r->checksum_count]=crc;r->checksum_count++;}
    return 0;
}
/* Capture is stopped by the caller before this runs. Verify only complete
   deferred batches; the remaining sectors still use exact readback.
   Preserve the verified first sector for the later WAV header update. */
static int record_verify(mf_record *r,uint8_t first_sector[512]){
    mf_volume *v=r->v;uint32_t count=r->size/MF_RECORD_BATCH_BYTES;
    if(count!=r->checksum_count||(!r->streaming&&count>r->checksum_cap))goto fail;
    uint32_t crc=~0u;
    if(r->verify_progress)r->verify_progress(v->ctx,0);
    if(flush(v))goto fail;
    unsigned last=0;
    for(uint32_t i=0;i<count;i++){
        uint32_t lba;
        if(record_batch_lba(r,i*MF_RECORD_BATCH_SECTORS,&lba))goto fail;
        v->data_cached=v->fat_cached=MF_NONE;
        if(r->readback(v->ctx,lba,r->sector,MF_RECORD_BATCH_SECTORS))goto fail;
        if(r->streaming)crc=record_crc_update(crc,r->sector);
        else if(record_crc32(r->sector)!=r->checksums[i])goto fail;
        if(!i&&first_sector)memcpy(first_sector,r->sector,512);
        unsigned pc=(i+1u)*100u/count;
        if(pc!=last){last=pc;if(r->verify_progress)r->verify_progress(v->ctx,pc);}
    }
    if(r->streaming&&crc!=r->stream_crc)goto fail;
    if(!count&&r->verify_progress)r->verify_progress(v->ctx,100);
    return 0;
fail:
    r->verify_failed=1;return write_bad(v);
}
int mf_record_append(mf_record *r,const uint8_t *pcm,uint32_t n){
    if(!r||!r->v||!r->v->writing||r->v->write_failed||(!r->parent&&!r->readback)||(!pcm&&n)||(n&1u)||n>r->limit-(r->size-44u))return -1;
    uint32_t bytes=r->batch?MF_RECORD_BATCH_BYTES:512u;
    if(r->streaming){
        if(!r->batch||!r->readback)return -1;
        uint32_t size=r->size+n,cs=r->v->spc*512u,need=size/cs+!!(size%cs);
        while(need>r->reserved){int rc=record_grow(r,need);if(rc<0)return rc;}
    }
    while(n){
        uint32_t at=r->size%bytes,k=bytes-at;if(k>n)k=n;
        memcpy(r->sector+at,pcm,k);r->size+=k;pcm+=k;n-=k;
        if(!(r->size%bytes)){
            uint32_t off=(r->size-bytes)/512u;
            if(r->batch?record_batch_write(r,off):write_block(r->v,data_lba(r->v,r->first)+off,r->sector))return -1;
        }
    }
    return 0;
}
/* Release or truncate our known reservations after verifying every link.
   Only recorded extents can ever be modified, even on malformed FAT media. */
static int record_trim_runs(mf_record *r,uint32_t keep){
    mf_volume *v=r->v;
    if(keep>r->reserved||record_validate_runs(r))return -1;
    for(unsigned i=0;i<r->run_count;i++){
        mf_record_run run=r->runs[i];
        uint32_t retained=keep<run.count?keep:run.count;keep-=retained;
        if(retained==run.count){
            if(!keep&&i+1u<r->run_count&&fat_set(v,run.first+retained-1u,0x0fffffffu))return -1;
            continue;
        }
        if(i+1u<r->run_count&&fat_set(v,run.first+run.count-1u,0x0fffffffu))return -1;
        if(retained&&fat_set(v,run.first+retained-1u,0x0fffffffu))return -1;
        if(record_extent(v,run.first+retained,run.count-retained,0))return -1;
    }
    v->alloc_hint=2;return 0;
}
static int record_release(mf_record *r){
    if(!r||!r->v)return -1;
    mf_volume *v=r->v;
    if(v->write_failed||!v->writing)return -1;
    int rc=r->streaming?record_trim_runs(r,0):record_extent(v,r->first,r->reserved,0);r->v=0;
    return rc||flush(v)?-1:0;
}
int mf_record_abort(mf_record *r){
    if(!r||!r->v)return -1;
    if(!r->parent&&r->size!=44u)return write_bad(r->v); /* scratch writes require verification */
    return record_release(r);
}
int mf_record_discard_verified(mf_record *r){
    if(!r||!r->v||r->parent||!r->readback||!r->v->writing||r->v->write_failed||
       r->size<MF_RECORD_BATCH_BYTES||r->size%MF_RECORD_BATCH_BYTES)return -1;
    if(record_verify(r,0))return -1;
    return record_release(r);
}
static void recording_header(uint8_t *b,uint32_t size,uint32_t rate,unsigned channels){
    memcpy(b,"RIFF",4);put32(b+4,size-8u);memcpy(b+8,"WAVEfmt ",8);put32(b+16,16);
    put16(b+20,1);put16(b+22,channels);put32(b+24,rate);put32(b+28,2u*rate*channels);
    put16(b+32,2u*channels);put16(b+34,16);memcpy(b+36,"data",4);put32(b+40,size-44u);
}
int mf_record_finish_header(mf_record *r,mf_entry *out,uint32_t keep_pcm,const uint8_t header[44]){
    if(!r||!r->v||!out||!r->parent||!header)return -1;
    mf_volume *v=r->v;
    if(!v->writing||v->write_failed||r->size<=44u||!keep_pcm||(keep_pcm&1u)||keep_pcm>r->size-44u||!record_unique(v,r->parent,r->name))return -1;
    if(r->streaming&&record_validate_runs(r))return -1;
    uint32_t bytes=r->batch?MF_RECORD_BATCH_BYTES:512u;
    uint32_t lba=data_lba(v,r->first),at=r->size%bytes;
    if(at){
        uint32_t padded=(at+511u)&~511u,start=(r->size-at)/512u;
        memset(r->sector+at,0,padded-at);
        if(r->size<512u)memcpy(r->sector,header,44);
        for(uint32_t i=0;i<padded;i+=512u){
            uint32_t tail_lba;if(record_sector_lba(r,start+i/512u,&tail_lba)||write_block(v,tail_lba,r->sector+i))return -1;
        }
    }
    uint8_t first_sector[512];
    if(r->readback){
        /* If no full batch exists, r->sector still contains the verified tail. */
        if(!r->checksum_count&&r->size>=512u)memcpy(first_sector,r->sector,512);
        if(record_verify(r,first_sector))return -1;
    }
    if(r->size>=512u){
        if(r->readback)memcpy(r->sector,first_sector,512);
        else{
            if(sector(v,lba,0))return write_bad(v);
            memcpy(r->sector,v->data,512);
        }
        memcpy(r->sector,header,44);
        if(write_block(v,lba,r->sector))return -1;
    }
    /* All original data/readback verified before shortening the chain. */
    r->size=keep_pcm+44u;
    uint32_t cs=v->spc*512u,used=r->size/cs+!!(r->size%cs);
    if(used<r->reserved){
        if(r->streaming){if(record_trim_runs(r,used))return -1;}else if(fat_set(v,r->first+used-1u,0x0fffffffu)||
           record_extent(v,r->first+used,r->reserved-used,0))return -1;
        r->reserved=used;
    }
    if(flush(v))return -1;
    /* From publication onward do not free the chain on error: an entry
       may already exist even if a readback or sync failed. */
    r->v=0;
    if(append_entry(v,r->parent,r->name,32,r->first,r->size))return write_bad(v);
    return mf_find_file(v,r->parent,r->name,out)==1?0:write_bad(v);
}

int mf_record_finish_length(mf_record *r,mf_entry *out,uint32_t keep_pcm){
    uint8_t h[44];if(!r||keep_pcm>UINT32_MAX-44u)return -1;recording_header(h,keep_pcm+44u,r->rate,1);return mf_record_finish_header(r,out,keep_pcm,h);
}
int mf_record_finish_stereo(mf_record *r,mf_entry *out){
    uint8_t h[44];if(!r||r->size<=44u||(r->size-44u)%4u)return -1;recording_header(h,r->size,r->rate,2);return mf_record_finish_header(r,out,r->size-44u,h);
}
int mf_record_finish(mf_record *r,mf_entry *out){return r&&r->size>=44u?mf_record_finish_length(r,out,r->size-44u):-1;}
