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
static int next_entry(mf_dir *d,mf_entry *entry,unsigned want_dir){
    mf_volume *v=d->v;
    /* Every call consumes complete LFN/SFN groups. Never trust orphaned or
       invalid LFN slots; use the short alias in that case. */
    char lfn[23]={0};unsigned pending=0,valid=0,chksum=0;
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
        if(e[0]==0xe5){valid=0;continue;}
        if(e[11]==0x0f){
            unsigned ord=e[0]&0x1f;
            if(e[0]&0x40){memset(lfn,0,sizeof lfn);valid=ord>=1&&ord<=2;pending=ord;chksum=e[13];}
            if(!valid||ord!=pending||!ord||(e[0]&0xa0)||e[12]||le16(e+26)||e[13]!=chksum){valid=0;continue;}
            for(unsigned k=0;k<13;k++){
                unsigned at=(ord-1u)*13u+k;uint16_t c=le16(e+positions[k]);
                if(c==0||c==0xffff){if(at<sizeof lfn)lfn[at]=0;continue;}
                if(at>=sizeof lfn-1u||c<32||c>126||c=='/'||c==92){valid=0;break;}
                lfn[at]=(char)c;
            }
            pending--;continue;
        }
        int use_lfn=valid&&!pending&&chksum==short_checksum(e)&&lfn[0];
        valid=0;
        if(e[0]=='.'||(e[11]&0x08)||!!(e[11]&0x10)!=want_dir)continue;
        if(!want_dir&&(e[11]&0x06||memcmp(e+8,"WAV",3)))continue;
        uint32_t c=((uint32_t)le16(e+20)<<16|le16(e+26))&0x0fffffff,size=le32(e+28);
        if(!cluster_ok(v,c)||(!want_dir&&size<44))continue;
        memset(entry,0,sizeof *entry);entry->cluster=c;entry->size=size;
        if(use_lfn){memcpy(entry->name,lfn,sizeof lfn);return 1;}
        unsigned j=0;for(unsigned k=0;k<8&&e[k]!=' ';k++)entry->name[j++]=(char)e[k];
        if(!want_dir)memcpy(entry->name+j,".WAV",5);
        return 1;
    }
    return 0;
}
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
