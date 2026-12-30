/* SPDX-License-Identifier: GPL-3.0-only */
#include "record.h"
#include "wav.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define FAT 32u
#define FATSZ 520u
#define DATA (FAT+2*FATSZ)
#define BLOCKS (DATA+66000u)
static uint8_t (*image)[512];
static unsigned writes,fail_at,corrupt_at;
static mf_volume v;
static void le(uint8_t *p,uint32_t x,unsigned n){while(n--){*p++=(uint8_t)x;x>>=8;}}
static uint32_t r32(const uint8_t *p){return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static int rd(void *ctx,uint32_t lba,uint8_t *b){(void)ctx;if(lba>=BLOCKS)return -1;memcpy(b,image[lba],512);return 0;}
static int wr(void *ctx,uint32_t lba,uint8_t *b){(void)ctx;if(lba>=BLOCKS)return -1;if(++writes==fail_at)return -1;memcpy(image[lba],b,512);if(writes==corrupt_at)image[lba][100]^=1;return 0;}
static int sync_cb(void *ctx){(void)ctx;return 0;}
static void setup(void){
    image=calloc(BLOCKS,512);assert(image);
    uint8_t *b=image[0];le(b+11,512,2);b[13]=1;le(b+14,FAT,2);b[16]=2;
    le(b+32,BLOCKS,4);le(b+36,FATSZ,4);le(b+44,2,4);le(b+48,1,2);le(b+50,6,2);b[510]=0x55;b[511]=0xaa;
    memcpy(image[6],b,512);b=image[1];le(b,0x41615252,4);le(b+484,0x61417272,4);le(b+488,65999,4);le(b+492,3,4);le(b+508,0xaa550000,4);memcpy(image[7],b,512);
    b=image[FAT];le(b,0x0ffffff8,4);le(b+4,0x0fffffff,4);le(b+8,0x0fffffff,4);memcpy(image[FAT+FATSZ],b,512);
    assert(!mf_mount(&v,rd,0,0,BLOCKS));
}
static int pattern(void *ctx,uint32_t off,uint8_t *b,uint32_t n){(void)ctx;for(unsigned i=0;i<n;i++)b[i]=(uint8_t)(off+i);return 0;}
static void clean(void){assert(!memcmp(image[FAT],image[FAT+FATSZ],FATSZ*512));assert(r32(image[FAT]+4)&0x08000000u);}
static uint32_t fat(uint32_t c){return r32(image[FAT+c/128]+(c%128)*4)&0x0fffffffu;}
int main(void){
    setup();mf_entry root,e;uint32_t samples,dir;char name[13];mf_record rec;
    assert(!mf_write_begin(&v,wr,sync_cb));
    assert(!mf_mkdir(&v,v.root,"STREAMER",&root));
    assert(!sr_destination(&v,root.cluster,&samples,&dir,name)&&!strcmp(name,"rec001.wav"));
    assert(!mf_put(&v,dir,"REC005.WAV",48,pattern,0,0,&e));
    assert(!mf_put(&v,dir,"garbage.wav",52,pattern,0,0,&e));
    assert(!sr_next_name(&v,dir,name)&&!strcmp(name,"rec006.wav"));
    assert(!mf_record_open(&v,&rec,dir,name,22050,200000));
    uint32_t first=rec.first,reserved=rec.reserved;
    assert(reserved>128&&fat(first)==first+1&&fat(first+reserved-1)==0x0fffffffu);
    assert(mf_find_file(&v,dir,name,&e)==0);
    uint8_t pcm[2222],out[2222];for(unsigned i=0;i<sizeof pcm;i++)pcm[i]=(uint8_t)(i*7u);
    unsigned before=writes;
    for(unsigned i=0;i<sizeof pcm;){unsigned n=sizeof pcm-i;if(n>154)n=154;assert(!mf_record_append(&rec,pcm+i,n));i+=n;}
    assert(writes>before&&mf_find_file(&v,dir,name,&e)==0); /* data physically written before stop */
    assert(!mf_record_finish(&rec,&e)&&!strcmp(e.name,"rec006.wav")&&e.size==sizeof pcm+44);
    uint32_t used=(e.size+511)/512;assert(fat(first+used-1)==0x0fffffffu&&fat(first+used)==0&&fat(first+reserved-1)==0);
    mf_file f;mw_wav w;assert(!mf_open(&v,&f,&e));assert(!mw_parse(mf_read_at,&f,e.size,&w)&&w.sample_rate==22050&&w.data_bytes==sizeof pcm);
    assert(!mf_read_at(&f,w.data_offset,out,sizeof out)&&!memcmp(pcm,out,sizeof pcm));
    assert(!sr_next_name(&v,dir,name)&&!strcmp(name,"rec007.wav"));
    assert(!mf_record_open(&v,&rec,dir,name,44100,480));
    assert(mf_record_append(&rec,pcm,482)<0);
    assert(!mf_record_append(&rec,pcm,10)&&!mf_record_finish(&rec,&e));
    assert(!mf_open(&v,&f,&e)&&!mw_parse(mf_read_at,&f,e.size,&w)&&w.data_bytes==10&&w.sample_rate==44100);
    assert(!sr_next_name(&v,dir,name)&&!strcmp(name,"rec008.wav"));
    assert(!mf_record_open(&v,&rec,dir,name,11025,10000));first=rec.first;
    assert(!mf_record_append(&rec,pcm,1000)&&!mf_record_abort(&rec)&&fat(first)==0);
    assert(mf_find_file(&v,dir,name,&e)==0);
    assert(!mf_record_open(&v,&rec,dir,name,11025,468));
    assert(!mf_record_append(&rec,pcm,468)&&!mf_record_finish(&rec,&e)&&e.size==512);
    assert(!mf_open(&v,&f,&e)&&!mw_parse(mf_read_at,&f,e.size,&w)&&w.data_bytes==468);
    assert(!mf_put(&v,dir,"rec999.wav",48,pattern,0,0,&e));
    assert(!sr_next_name(&v,dir,name)&&!strcmp(name,"rec1000.wav"));
    assert(!mf_record_open(&v,&rec,dir,name,44100,1024u));
    assert(!mf_record_abort(&rec));
    assert(!mf_write_end(&v));clean();
    /* Readback failure leaves filesystem dirty and does not publish a WAV. */
    assert(!mf_write_begin(&v,wr,sync_cb));
    assert(!mf_record_open(&v,&rec,dir,name,44100,1024u));
    corrupt_at=writes+1;assert(mf_record_append(&rec,pcm,512)<0&&v.write_failed);
    assert(mf_record_finish(&rec,&e)<0&&mf_find_file(&v,dir,name,&e)==0);
    assert(mf_write_end(&v)<0&&mf_write_begin(&v,wr,sync_cb)<0);
    free(image);puts("direct recording: reserved extent, incremental checked writes, PCM16 WAV, sequence, abort, error safety PASS");
}
