/* SPDX-License-Identifier: GPL-3.0-only */
#include "live_take.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define FAT 32u
#define FATSZ 520u
#define DATA (FAT+2*FATSZ)
#define BLOCKS (DATA+66000u)
static uint8_t (*disk)[512];
static mf_volume v;
static lt_work w;
static unsigned verify,reads,writes;
static void le(uint8_t *p,uint32_t n,unsigned bytes){while(bytes--){*p++=(uint8_t)n;n>>=8;}}
static uint32_t u32(const uint8_t *p){return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static int rd(void *ctx,uint32_t lba,uint8_t *p){(void)ctx;assert(lba<BLOCKS);memcpy(p,disk[lba],512);reads++;return 0;}
static int wr(void *ctx,uint32_t lba,uint8_t *p){(void)ctx;assert(lba<BLOCKS);memcpy(disk[lba],p,512);writes++;return 0;}
static int sync_cb(void *ctx){(void)ctx;return 0;}
static int batch(void *ctx,uint32_t lba,const uint8_t *p,unsigned count){assert(!verify&&count==4);for(unsigned a=0;a<count;a++)wr(ctx,lba+a,(uint8_t *)p+512*a);return 0;}
static int verify_batch(void *ctx,uint32_t lba,uint8_t *p,unsigned count){assert(verify&&count==4);for(unsigned a=0;a<count;a++)rd(ctx,lba+a,p+512*a);return 0;}
static void setup(void){
    disk=calloc(BLOCKS,512);assert(disk);uint8_t *b=disk[0];le(b+11,512,2);b[13]=1;le(b+14,FAT,2);b[16]=2;le(b+32,BLOCKS,4);le(b+36,FATSZ,4);le(b+44,2,4);b[510]=0x55;b[511]=0xaa;
    b=disk[FAT];le(b,0x0ffffff8,4);le(b+4,0x0fffffff,4);le(b+8,0x0fffffff,4);memcpy(disk[FAT+FATSZ],b,512);
    assert(!mf_mount(&v,rd,0,0,BLOCKS));
}
static int source(void *ctx,uint32_t off,uint8_t *p,uint32_t n){(void)ctx;for(unsigned j=0;j<n;j++)p[j]=(uint8_t)((off+j)*31u);return 0;}
static int byte_source(void *ctx,uint32_t off,uint8_t *p,uint32_t n){memcpy(p,(uint8_t *)ctx+off,n);return 0;}
static void check_source(mf_file *f,unsigned off){
    uint8_t b[64];assert(!mf_read_at(f,off,b,sizeof b));
    for(unsigned j=0;j<sizeof b;j++)assert(b[j]==(uint8_t)((off+j)*31u));
}
static void ring_test(void){
    lt_capture *c=&w.cap;memset(c,0,sizeof *c);
    lt_row row={.at=13,.cmd={{.op=PR_PLAY,.lane=1,.bank="A",.name="PAT"}}};
    c->event_rd=c->event_wr=UINT32_MAX-LT_EVENT_RING+1u;
    for(unsigned i=0;i<LT_EVENT_RING;i++){row.at=i;assert(!lt_event_push(c,&row));}
    assert(lt_event_push(c,&row)<0);c->event_rd++;row.at=99;assert(!lt_event_push(c,&row)&&c->event[0].at==99);
}
int main(void){
    ring_test();setup();
    mf_entry project,pat,arr,edited,copy,wav;
    assert(!mf_write_begin(&v,wr,sync_cb));assert(!mf_mkdir(&v,v.root,"TAKES",&project));assert(!mf_put(&v,v.root,"SOURCE.MPT",65536,source,0,0,&pat));assert(!mf_write_end(&v));
    mf_file src;assert(!mf_open(&v,&src,&pat));
    assert(!mf_write_begin(&v,wr,sync_cb));
    lt_capture *c=&w.cap;memset(c,0,sizeof *c);
    char base[9];assert(!lt_next_name(&v,project.cluster,base)&&!strcmp(base,"TAK00001"));
    assert(!mf_record_open_stream(&v,&c->mpr,project.cluster,"TAK00001.MPR",44100,c->runs,MF_RECORD_RUN_CAP));
    assert(!mf_record_set_stream(&c->mpr,batch,verify_batch,0));
    c->mpr.grow_limit=128;
    lt_info info={.count=18000,.end=54001,.mode=PR_SCENE,.beats=7,.unit=8,.bpm=137};
    /* Interleave playback-source reads and arrangement rows,
       grow the chain, and exceed both old row and reference ceilings. */
    for(unsigned i=0;i<info.count;i++){
        lt_row r={.at=i*3u,.cmd={{.op=PR_PLAY|LT_ONCE,.lane=(uint8_t)(i%6),.bank="BANK"},{.op=PR_STOP}}};
        snprintf(r.cmd[0].name,9,"P%07u",i%10000000u);uint8_t b[LT_ROW];assert(!lt_row_encode(&r,info.mode,b));
        assert(!mf_record_append(&c->mpr,b,sizeof b));
        if(!(i%8))check_source(&src,(i*17u)%65472u);
    }
    assert(c->mpr.reserved*512u>2u*1024u*1024u);
    assert(mf_find_file(&v,project.cluster,"TAK00001.MPR",&arr)==0);
    verify=1;uint8_t h[LT_HEADER];assert(!lt_header_encode(&info,h)&&!mf_record_finish_header(&c->mpr,&arr,info.count*LT_ROW,h));
    assert(!mf_write_end(&v));assert(!memcmp(disk[FAT],disk[FAT+FATSZ],FATSZ*512u));assert(u32(disk[FAT]+4)&0x08000000u);
    assert(!lt_next_name(&v,project.cluster,base)&&!strcmp(base,"TAK00002"));
    mf_file f;lt_info got;assert(!lt_open(&v,&f,&arr,&got)&&got.count==info.count&&got.end==info.end);
    lt_row row;assert(!lt_read_row(&f,&got,17000,&row)&&row.at==51000&&!strcmp(row.cmd[0].name,"P0017000")&&row.cmd[1].op==PR_STOP);
    uint8_t b[128];
    /* Copy-on-write row edit, then deletion with constant RAM across all rows. */
    row.at++;verify=0;assert(!mf_write_begin(&v,wr,sync_cb));
    assert(!lt_edit_copy(&v,project.cluster,"TAK00002",&f,&got,17000,LT_EDIT_ROW,&row,0,0,&edited));
    assert(!mf_write_end(&v)&&!lt_open(&v,&f,&edited,&got)&&!lt_read_row(&f,&got,17000,&row)&&row.at==51001);
    assert(!mf_write_begin(&v,wr,sync_cb));
    assert(!lt_edit_copy(&v,project.cluster,"TAK00002",&f,&got,17000,LT_EDIT_DELETE,&row,0,1,&edited));
    assert(!mf_write_end(&v)&&!lt_open(&v,&f,&edited,&got)&&got.count==17999&&!lt_read_row(&f,&got,17000,&row)&&row.at==51003);
    /* Project copy retains arrangement files and existing historical WAV files. */
    assert(!mf_write_begin(&v,wr,sync_cb));assert(!mf_mkdir(&v,v.root,"PROJECT2",&copy));
    assert(!mf_put(&v,project.cluster,"TAK00001.WAV",65536,source,0,0,&wav));
    assert(!pr_copy_files(&v,v.root,copy.cluster));assert(!mf_write_end(&v));mf_entry d;assert(mf_find_dir(&v,copy.cluster,"TAKES",&d)==1&&mf_find_file(&v,d.cluster,"TAK00001.WAV",&wav)==1&&mf_find_file(&v,d.cluster,"TAK00001.MPR",&arr)==1);
    /* Legacy MPR1 remains readable and can be saved as MPR2. */
    static pr_work legacy;pr_init(&legacy.take,PR_SONG,4,4,120);assert(pr_reference(&legacy.take,"A","B",0)==2);
    pr_event ev={.at=5,.cmd={2}};assert(!pr_append(&legacy.take,&ev));legacy.take.end=24;
    assert(!mf_write_begin(&v,wr,sync_cb)&&!pr_save(&v,project.cluster,"OLD",&legacy.take,legacy.wire,0,&arr)&&!mf_write_end(&v));
    assert(!lt_open(&v,&f,&arr,&got)&&got.legacy&&!lt_read_row(&f,&got,0,&row)&&row.at==5&&!strcmp(row.cmd[0].name,"B"));
    assert(!lt_row_encode(&row,PR_SONG,b));b[20]^=1;assert(lt_row_decode(&row,PR_SONG,b)<0);
    /* MPR3 preserves simultaneous launches/automation, ramps and release,
       and bulk deletion cannot alter another automation target or launches. */
    uint8_t mixed[LT_HEADER+4*LT_ROW];lt_info typed={.count=4,.end=200,.bpm=120,.beats=4,.unit=4,.mode=PR_SONG,.type=LT_BOTH};
    assert(!lt_header_encode(&typed,mixed)&&!memcmp(mixed,"MPR3",4));
    lt_row launch={.at=0,.cmd={{.op=PR_PLAY,.bank="A",.name="B"}}};
    assert(!lt_row_encode(&launch,typed.mode,mixed+LT_HEADER));
    lt_motion_row(&row,0,0,20);assert(!lt_motion_ramp(&row,60,96)&&!lt_row_encode(&row,typed.mode,mixed+LT_HEADER+LT_ROW));
    lt_motion_row(&row,0,1,10);assert(!lt_row_encode(&row,typed.mode,mixed+LT_HEADER+2*LT_ROW));
    lt_motion_row(&row,96,0,SG_AUTO_RELEASE);assert(!lt_row_encode(&row,typed.mode,mixed+LT_HEADER+3*LT_ROW));
    assert(!mf_write_begin(&v,wr,sync_cb)&&!mf_put(&v,project.cluster,"MIXED.MPR",sizeof mixed,byte_source,mixed,0,&arr)&&!mf_write_end(&v));
    assert(!lt_open(&v,&f,&arr,&got)&&got.type==LT_BOTH&&got.count==4);
    assert(!lt_read_row(&f,&got,1,&row)&&lt_is_motion(&row)&&lt_motion_length(&row)==96&&lt_motion_end_value(&row)==60);
    assert(!mf_write_begin(&v,wr,sync_cb)&&!lt_clear_copy(&v,project.cluster,"FILTERED",&f,&got,0,1,UINT32_MAX,0,&edited)&&!mf_write_end(&v));
    assert(!lt_open(&v,&f,&edited,&got)&&got.count==2&&!lt_read_row(&f,&got,0,&row)&&!lt_is_motion(&row));
    assert(!lt_read_row(&f,&got,1,&row)&&lt_is_motion(&row)&&row.cmd[0].lane==1);
    assert(!mf_write_begin(&v,wr,sync_cb)&&!lt_clear_copy(&v,project.cluster,"FILTERED",&f,&got,0,SG_AUTO_KEYS,UINT32_MAX,1,&edited)&&!mf_write_end(&v));
    assert(!lt_open(&v,&f,&edited,&got)&&got.count==1&&!lt_read_row(&f,&got,0,&row)&&!lt_is_motion(&row));
    puts("MPR3 mixed timestamp, linear and release payload, target/all clear PASS");
    free(disk);printf("live launch ring, simultaneous read/write, %u streamed events, names, edit/copy, legacy and CRC PASS\n",info.count);
    return 0;
}
