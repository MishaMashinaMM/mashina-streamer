/* SPDX-License-Identifier: GPL-3.0-only */
#include "library.h"
#include "sel_tree.h"
#include "../firmware/sel_idle.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define FAT 32u
#define FATSZ 520u
#define DATA (FAT+2*FATSZ)
#define BLOCKS (DATA+66000u)
static uint8_t (*image)[512];
static mf_volume v;
static st_catalog cat;
static st_track tracks[PV_TRACKS];
static lb_work work;
static unsigned writes,fail_write,progress,change_count,inject_copy_fault;
static uint32_t fail_lba=UINT32_MAX;
static void le(uint8_t *p,uint32_t n,unsigned len){while(len--){*p++=(uint8_t)n;n>>=8;}}
static uint32_t u32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static int rd(void *ctx,uint32_t lba,uint8_t *b){(void)ctx;if(lba>=BLOCKS||lba==fail_lba)return -1;memcpy(b,image[lba],512);return 0;}
static int wr(void *ctx,uint32_t lba,uint8_t *b){(void)ctx;if(lba>=BLOCKS)return -1;memcpy(image[lba],b,512);if(++writes==fail_write)image[lba][40]^=1;return 0;}
static int sync_cb(void *ctx){(void)ctx;return 0;}
static void setup(void){
    image=calloc(BLOCKS,512);assert(image);
    uint8_t *b=image[0];le(b+11,512,2);b[13]=1;le(b+14,FAT,2);b[16]=2;
    le(b+32,BLOCKS,4);le(b+36,FATSZ,4);le(b+44,2,4);le(b+48,1,2);le(b+50,6,2);b[510]=0x55;b[511]=0xaa;
    memcpy(image[6],b,512);b=image[1];le(b,0x41615252,4);le(b+484,0x61417272,4);le(b+488,65999,4);le(b+492,3,4);le(b+508,0xaa550000,4);memcpy(image[7],b,512);
    b=image[FAT];le(b,0x0ffffff8,4);le(b+4,0x0fffffff,4);le(b+8,0x0fffffff,4);memcpy(image[FAT+FATSZ],b,512);
    assert(!mf_mount(&v,rd,0,0,BLOCKS));
    memset(tracks,0,sizeof tracks);writes=fail_write=0;fail_lba=UINT32_MAX;
}
static void clean(void){assert(!v.writing&&!v.write_failed&&!memcmp(image[FAT],image[FAT+FATSZ],FATSZ*512));assert(u32(image[FAT]+4)&0x08000000u);}
static int audio(void *ctx,uint32_t off,uint8_t *dst,uint32_t n){
    unsigned pattern=*(unsigned *)ctx;uint8_t h[44]={0};memcpy(h,"RIFF",4);le(h+4,36+2048,4);
    memcpy(h+8,"WAVEfmt ",8);le(h+16,16,4);le(h+20,1,2);le(h+22,1,2);le(h+24,22050,4);le(h+28,44100,4);le(h+32,2,2);le(h+34,16,2);memcpy(h+36,"data",4);le(h+40,2048,4);
    for(unsigned i=0;i<n;i++,off++)dst[i]=off<44?h[off]:(uint8_t)(pattern+off);
    return 0;
}
static void samewav(const mf_entry *e,unsigned pattern){
    mf_file f;assert(!mf_open(&v,&f,e));uint8_t got[512],want[512];
    for(uint32_t off=0;off<e->size;){uint32_t n=e->size-off;if(n>512)n=512;
        assert(!mf_read_at(&f,off,got,n)&&!audio(&pattern,off,want,n)&&!memcmp(got,want,n));off+=n;}
}
static mf_entry mkdir_at(uint32_t p,const char *n){mf_entry e;assert(!mf_mkdir(&v,p,n,&e));return e;}
static mf_entry put_at(uint32_t p,const char *n,unsigned pattern){mf_entry e;assert(!mf_put(&v,p,n,2092,audio,&pattern,0,&e));return e;}
static lb_item item(uint32_t p,mf_entry e,unsigned dir){return (lb_item){e,p,dir};}
static lb_job job(unsigned op,lb_item source,uint32_t dest,const char *n){lb_job j={.source=source,.dest=dest,.op=op};if(n)memcpy(j.name,n,strlen(n)+1);return j;}
static void repair(void *ctx,const lb_item *a,const lb_item *b){(void)ctx;change_count++;lb_repair(&v,&cat,tracks,a,b);}
static void report(void *ctx,unsigned p){
    (void)ctx;assert(p<=100&&p>=progress);progress=p;
    if(inject_copy_fault&&p>0&&p<100){fail_write=writes+1;inject_copy_fault=0;}
}
static int run(lb_job j,const char *active){
    progress=change_count=0;lb_callbacks cb={repair,report,0};
    return lb_execute(&v,&cat,active,&j,&work,wr,sync_cb,&cb);
}
static mf_entry find(uint32_t p,const char *name,unsigned dir){
    mf_entry e;unsigned k;assert(mf_mut_find(&v,p,name,&e,&k)==1&&k==dir);return e;
}
static int absent(uint32_t p,const char *name){mf_entry e;unsigned k;return mf_mut_find(&v,p,name,&e,&k)==0;}
int main(void){
    int32_t dma[8]={0};
    assert(sel_usb_idle(0,0,0,0,0,dma,8));
    assert(!sel_usb_idle(1,0,0,0,0,dma,8)&&!sel_usb_idle(0,1,0,0,0,dma,8));
    assert(!sel_usb_idle(0,0,1,0,0,dma,8)&&!sel_usb_idle(0,0,0,1,0,dma,8)&&!sel_usb_idle(0,0,0,0,1,dma,8));
    dma[7]=-257;assert(!sel_usb_idle(0,0,0,0,0,dma,8));dma[7]=0;assert(sel_usb_idle(0,0,0,0,0,dma,8));
    setup();assert(!mf_write_begin(&v,wr,sync_cb));
    mf_entry root=mkdir_at(v.root,"STREAMER"),inst=mkdir_at(root.cluster,"INSTRUMENTS"),samples=mkdir_at(root.cluster,"SAMPLES"),projects=mkdir_at(root.cluster,"PROJECTS");
    mf_entry a=mkdir_at(samples.cluster,"ALPHA"),b=mkdir_at(samples.cluster,"BETA"),rec=mkdir_at(samples.cluster,"RECORDINGS"),nested=mkdir_at(a.cluster,"NESTED");
    mf_entry x=put_at(a.cluster,"original long.wav",17),y=put_at(b.cluster,"original long.wav",91);
    mf_entry nested_file=put_at(nested.cluster,"inner.wav",11);(void)nested_file;
    mf_entry piano=mkdir_at(inst.cluster,"PIANO_01"),p36=put_at(piano.cluster,"piano036.wav",36),p37=put_at(piano.cluster,"piano037.wav",37);
    mf_entry active=mkdir_at(projects.cluster,"ACTIVE"),inactive=mkdir_at(projects.cluster,"INACTIVE");
    mf_entry inner=mkdir_at(inactive.cluster,"SAMPLES"),saved=put_at(inner.cluster,"take.wav",5);(void)saved;
    mf_entry key=put_at(root.cluster,"WIFI.KEY",12);
    assert(!mf_write_end(&v));clean();assert(st_mount(&v,&cat)==1);
    tracks[0].map[36]=st_reference(ST_SAMPLES,b.cluster,&y);
    tracks[1].classic=st_reference(ST_SAMPLES,a.cluster,&x);
    tracks[2].instrument=piano.cluster;tracks[3].map[60]=st_reference(ST_INSTRUMENTS,piano.cluster,&p36);
    unsigned before=writes;
    lb_job j=job(LB_COPY,item(a.cluster,x,0),b.cluster,x.name);
    assert(run(j,"ACTIVE")==LB_COLLISION&&writes==before);
    j.replace=1;assert(!run(j,"ACTIVE")&&progress==100);mf_entry copied=find(b.cluster,x.name,0);
    assert(copied.cluster!=x.cluster&&copied.cluster!=y.cluster&&tracks[0].map[36].cluster==copied.cluster&&tracks[1].classic.cluster==x.cluster);
    samewav(&copied,17);samewav(&x,17);clean();
    /* A file move publishes a new chain, then removes the validated LFN/SFN. */
    j=job(LB_MOVE,item(a.cluster,x,0),b.cluster,"moved.wav");
    assert(!run(j,"ACTIVE"));mf_entry moved=find(b.cluster,"moved.wav",0);
    assert(absent(a.cluster,x.name)&&tracks[1].classic.cluster==moved.cluster&&st_folder(tracks[1].classic)==b.cluster);
    samewav(&moved,17);clean();
    j=job(LB_RENAME,item(b.cluster,moved,0),b.cluster,"ANOTHER LONG NAME.WAV");
    assert(!run(j,"ACTIVE"));mf_entry renamed=find(b.cluster,j.name,0);
    assert(renamed.cluster==moved.cluster&&absent(b.cluster,moved.name)&&tracks[1].classic.cluster==moved.cluster);samewav(&renamed,17);
    /* Occupied target cannot be silently replaced; explicit overwrite updates both refs. */
    j=job(LB_RENAME,item(b.cluster,renamed,0),b.cluster,copied.name);
    before=writes;assert(run(j,"ACTIVE")==LB_COLLISION&&writes==before);
    j.replace=1;assert(!run(j,"ACTIVE"));mf_entry over=find(b.cluster,copied.name,0);
    assert(tracks[0].map[36].cluster==over.cluster&&tracks[1].classic.cluster==over.cluster);
    assert(absent(b.cluster,renamed.name));clean();
    /* Recursive copy and move, including a nested directory. */
    j=job(LB_COPY,item(samples.cluster,a,1),b.cluster,a.name);
    assert(!run(j,"ACTIVE"));mf_entry copyfolder=find(b.cluster,a.name,1),copychild=find(copyfolder.cluster,nested.name,1);
    samewav(&(mf_entry){.cluster=find(copychild.cluster,"inner.wav",0).cluster,.size=2092},11);
    before=writes;j=job(LB_MOVE,item(samples.cluster,a,1),nested.cluster,a.name);
    assert(run(j,"ACTIVE")==LB_PROTECTED&&writes==before);
    j=job(LB_MOVE,item(samples.cluster,a,1),b.cluster,a.name);
    assert(run(j,"ACTIVE")==LB_COLLISION);j.replace=1;assert(!run(j,"ACTIVE")&&absent(samples.cluster,a.name));clean();
    /* Instrument folder rename uses new prefix; note shift preserves
       sample identity and follows order, including overlapping ranges. */
    j=job(LB_RENAME,item(inst.cluster,piano,1),inst.cluster,"REED-AA1");
    assert(!run(j,"ACTIVE"));mf_entry reed=find(inst.cluster,"REED-AA1",1);
    mf_entry r36=find(reed.cluster,"REED-036.WAV",0),r37=find(reed.cluster,"REED-037.WAV",0);
    assert(reed.cluster==piano.cluster&&r36.cluster==p36.cluster&&r37.cluster==p37.cluster&&tracks[2].instrument==reed.cluster&&tracks[3].map[60].cluster==r36.cluster);
    j=job(LB_RENUMBER,item(inst.cluster,reed,1),0,0);j.shift=1;
    assert(!run(j,"ACTIVE"));
    assert(find(reed.cluster,"REED-037.WAV",0).cluster==p36.cluster&&find(reed.cluster,"REED-038.WAV",0).cluster==p37.cluster);
    j.shift=-2;assert(!run(j,"ACTIVE"));
    assert(find(reed.cluster,"REED-035.WAV",0).cluster==p36.cluster&&find(reed.cluster,"REED-036.WAV",0).cluster==p37.cluster);
    before=writes;j.shift=100;assert(run(j,"ACTIVE")==LB_RANGE&&writes==before);
    clean();
    /* Duplicate MIDI note detection is read-only. */
    assert(!mf_write_begin(&v,wr,sync_cb));mf_entry dup=put_at(reed.cluster,"duplicate035.wav",1);assert(!mf_write_end(&v));
    before=writes;j.shift=1;assert(run(j,"ACTIVE")==LB_DUPLICATE&&writes==before);
    assert(!run(job(LB_DELETE,item(reed.cluster,dup,0),0,0),"ACTIVE"));
    /* Protected categories, output folders, persistent Wi-Fi key and
       active projects never enter a write transaction. */
    before=writes;
    assert(run(job(LB_DELETE,item(root.cluster,samples,1),0,0),"ACTIVE")==LB_PROTECTED);
    assert(run(job(LB_DELETE,item(samples.cluster,rec,1),0,0),"ACTIVE")==LB_PROTECTED);
    assert(run(job(LB_DELETE,item(root.cluster,key,0),0,0),"ACTIVE")==LB_PROTECTED);
    assert(run(job(LB_DELETE,item(projects.cluster,active,1),0,0),"active")==LB_PROTECTED);
    assert(run(job(LB_COPY,item(projects.cluster,inactive,1),b.cluster,inactive.name),"ACTIVE")==LB_PROTECTED);
    assert(writes==before);
    assert(!run(job(LB_DELETE,item(projects.cluster,inactive,1),0,0),"ACTIVE"));
    assert(absent(projects.cluster,"INACTIVE")&&find(projects.cluster,"ACTIVE",1).cluster==active.cluster);clean();
    /* Deleting a mapped WAV clears references; deleting instrument folder
       clears MULTI assignment and all remaining per-file refs. */
    assert(!run(job(LB_DELETE,item(b.cluster,over,0),0,0),"ACTIVE"));
    assert(!tracks[0].map[36].cluster&&!tracks[1].classic.cluster);
    assert(!run(job(LB_DELETE,item(inst.cluster,reed,1),0,0),"ACTIVE"));
    assert(!tracks[2].instrument&&!tracks[3].map[60].cluster);clean();
    /* New folder collision and clean-volume guard. */
    j=job(LB_NEW,(lb_item){0},samples.cluster,"ZOO");assert(!run(j,"ACTIVE"));
    before=writes;assert(run(j,"ACTIVE")==LB_COLLISION&&writes==before);
    le(image[FAT]+4,0x07ffffffu,4);le(image[FAT+FATSZ]+4,0x07ffffffu,4);v.fat_cached=UINT32_MAX;
    j=job(LB_NEW,(lb_item){0},samples.cluster,"DIRTY");assert(run(j,"ACTIVE")==LB_DIRTY&&writes==before);
    free(image);
    /* Disk full: a failed move never deletes the source, and an
       unpublished partial file chain is returned cleanly. */
    setup();assert(!mf_write_begin(&v,wr,sync_cb));root=mkdir_at(v.root,"STREAMER");samples=mkdir_at(root.cluster,"SAMPLES");
    a=mkdir_at(samples.cluster,"A");b=mkdir_at(samples.cluster,"B");x=put_at(a.cluster,"SOURCE.WAV",3);assert(!mf_write_end(&v));assert(st_mount(&v,&cat)==1);
    uint32_t spare=0;
    for(uint32_t c=2;c<=v.max_cluster;c++){
        uint8_t *entry=image[FAT+c/128]+(c%128)*4;
        if(!(u32(entry)&0x0fffffffu)){if(!spare)spare=c;else le(entry,0x0fffffff,4);}
    }
    memcpy(image[FAT+FATSZ],image[FAT],FATSZ*512);v.fat_cached=UINT32_MAX;
    j=job(LB_MOVE,item(a.cluster,x,0),b.cluster,x.name);assert(run(j,"")==LB_SPACE);
    assert(absent(b.cluster,x.name)&&find(a.cluster,x.name,0).cluster==x.cluster);
    assert(!(u32(image[FAT+spare/128]+(spare%128)*4)&0x0fffffffu));clean();
    free(image);
    /* Copy fault: source remains untouched even on an interrupted move. */
    setup();assert(!mf_write_begin(&v,wr,sync_cb));root=mkdir_at(v.root,"STREAMER");samples=mkdir_at(root.cluster,"SAMPLES");
    a=mkdir_at(samples.cluster,"A");b=mkdir_at(samples.cluster,"B");x=put_at(a.cluster,"SOURCE.WAV",3);assert(!mf_write_end(&v));assert(st_mount(&v,&cat)==1);
    inject_copy_fault=1;j=job(LB_MOVE,item(a.cluster,x,0),b.cluster,x.name);
    assert(run(j,"")==LB_DIRTY&&v.write_failed&&!v.writing);
    v.data_cached=v.fat_cached=UINT32_MAX;mf_entry original=find(a.cluster,x.name,0);assert(original.cluster==x.cluster);samewav(&original,3);
    free(image);
    puts("SEL verified copy/move/rename/delete, protected projects, instrument shifts, reference repair and write-fault source retention PASS");
}
