/* SPDX-License-Identifier: GPL-3.0-only */
#include "record.h"
#include "record_capture.h"
#include "vban.h"
#include "wav.h"
#include "usb_perf.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define FAT 32u
#define FATSZ 520u
#define DATA (FAT+2*FATSZ)
#define BLOCKS (DATA+66000u)
static uint8_t (*image)[512];
static unsigned writes,fail_at,corrupt_at,batches,verify_reads,verify_allowed,verify_progress,verify_calls,verify_fail_at;
static uint32_t checksums[SR_MAX_CHECKSUMS],bench_time,bench_step;
static mf_record_run runs[MF_RECORD_RUN_CAP];
static uint32_t bench_ticks(void *ctx){(void)ctx;return bench_time;}
static mf_volume v;
static sr_capture streaming;
static sr_capture *inject,*interrupt_on_write;
static uint8_t inject_packet[96];
static void le(uint8_t *p,uint32_t x,unsigned n){while(n--){*p++=(uint8_t)x;x>>=8;}}
static uint32_t r32(const uint8_t *p){return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static int rd(void *ctx,uint32_t lba,uint8_t *b){(void)ctx;if(lba>=BLOCKS)return -1;memcpy(b,image[lba],512);return 0;}
static int wr(void *ctx,uint32_t lba,uint8_t *b){(void)ctx;if(lba>=BLOCKS)return -1;if(++writes==fail_at)return -1;memcpy(image[lba],b,512);if(writes==corrupt_at)image[lba][100]^=1;if(inject){sr_capture *s=inject;inject=0;assert(!sr_capture_packet(s,inject_packet,sizeof inject_packet));}if(interrupt_on_write){sr_capture_fail(interrupt_on_write,SR_FAIL_DEADLINE);interrupt_on_write=0;}return 0;}
static int batch_cb(void *ctx,uint32_t lba,const uint8_t *b,unsigned count){
    uint8_t checked[512];assert(count==MF_RECORD_BATCH_SECTORS);batches++;
    for(unsigned i=0;i<count;i++)if(wr(ctx,lba+i,(uint8_t *)b+512u*i))return -1;
    for(unsigned i=0;i<count;i++)if(rd(ctx,lba+i,checked)||memcmp(checked,b+512u*i,512))return -1;
    return 0;
}
static int deferred_write(void *ctx,uint32_t lba,const uint8_t *b,unsigned count){
    assert(count==MF_RECORD_BATCH_SECTORS&&!verify_allowed);batches++;bench_time+=bench_step;
    for(unsigned i=0;i<count;i++)if(wr(ctx,lba+i,(uint8_t *)b+512u*i))return -1;
    return 0;
}
static int deferred_read(void *ctx,uint32_t lba,uint8_t *b,unsigned count){
    assert(verify_allowed&&count==MF_RECORD_BATCH_SECTORS);
    if(++verify_reads==verify_fail_at)return -1;
    for(unsigned i=0;i<count;i++)if(rd(ctx,lba+i,b+512u*i))return -1;
    return 0;
}
static void progress_cb(void *ctx,unsigned percent){
    (void)ctx;assert(verify_allowed&&percent<=100&&(!verify_calls||percent>verify_progress));
    verify_progress=percent;verify_calls++;
}
static void reset_verify(void){verify_reads=verify_allowed=verify_progress=verify_calls=verify_fail_at=0;}
static int set_deferred(mf_record *r){return mf_record_set_deferred(r,deferred_write,deferred_read,checksums,SR_MAX_CHECKSUMS,progress_cb);}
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
static unsigned rng_calls;
static void fake_random(uint8_t *p,uint8_t n){rng_calls++;for(unsigned i=0;i<n;i++)p[i]=(uint8_t)(i+17u*rng_calls);}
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
    assert(!mf_record_set_batch(&rec,batch_cb));
    uint32_t first=rec.first,reserved=rec.reserved;
    assert(reserved>128&&fat(first)==first+1&&fat(first+reserved-1)==0x0fffffffu);
    assert(mf_find_file(&v,dir,name,&e)==0);
    uint8_t pcm[2222],out[2222];for(unsigned i=0;i<sizeof pcm;i++)pcm[i]=(uint8_t)(i*7u);
    unsigned before=writes;
    for(unsigned i=0;i<sizeof pcm;){unsigned n=sizeof pcm-i;if(n>154)n=154;assert(!mf_record_append(&rec,pcm+i,n));i+=n;}
    assert(batches==1&&writes==before+4&&mf_record_set_batch(&rec,batch_cb)<0);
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
    assert(!mf_record_set_batch(&rec,batch_cb));
    assert(!mf_record_append(&rec,pcm,468)&&!mf_record_finish(&rec,&e)&&e.size==512);
    assert(!mf_open(&v,&f,&e)&&!mw_parse(mf_read_at,&f,e.size,&w)&&w.data_bytes==468);
    assert(!sr_next_name(&v,dir,name)&&!mf_record_open(&v,&rec,dir,name,11025,1800));
    assert(!mf_record_set_batch(&rec,batch_cb));
    before=writes;assert(!mf_record_append(&rec,pcm,1300)&&writes==before);
    assert(!mf_record_finish(&rec,&e)&&!mf_open(&v,&f,&e)&&!mw_parse(mf_read_at,&f,e.size,&w)&&w.data_bytes==1300);
    assert(!mf_read_at(&f,w.data_offset,out,1300)&&!memcmp(pcm,out,1300));
    assert(!mf_put(&v,dir,"rec999.wav",48,pattern,0,0,&e));
    assert(!sr_next_name(&v,dir,name)&&!strcmp(name,"rec1000.wav"));
    assert(!mf_record_open(&v,&rec,dir,name,44100,1024u));
    assert(!mf_record_abort(&rec));
    assert(!mf_write_end(&v));clean();
    /* End-to-end: emulate 48 kHz stereo PCM24 capture to 22.05 kHz PCM16.
       Interleave an audio packet with a physical sector write and check
       exact frame count, valid WAV and constant DC once FIR settles. */
    assert(!mf_write_begin(&v,wr,sync_cb));
    assert(!mf_record_open(&v,&streaming.file,dir,name,22050,200000));
    uh_audio a={.rate=48000,.channels=2,.bytes=3};
    assert(!sr_capture_init(&streaming,&a,22050,100,200000));
    uint8_t stereo[288];
    for(unsigned i=0;i<48;i++){le(stereo+6*i,10000u*256u,3);le(stereo+6*i+3,20000u*256u,3);}
    for(unsigned i=0;i<1000;i++){
        assert(!sr_capture_packet(&streaming,stereo,sizeof stereo));
        int rc;while((rc=sr_capture_drain(&streaming,0))>0){}assert(!rc);
    }
    assert(streaming.accepted==44100&&streaming.packets==1000&&streaming.used<512);
    while(sr_capture_drain(&streaming,1)>0){}
    assert(!streaming.used&&!mf_record_finish(&streaming.file,&e));
    assert(!mf_open(&v,&f,&e)&&!mw_parse(mf_read_at,&f,e.size,&w)&&w.data_bytes==44100&&w.sample_rate==22050);
    assert(!mf_read_at(&f,w.data_offset+2048,out,512));
    for(unsigned i=0;i<512;i+=2)assert((unsigned)(out[i]|out[i+1]<<8)==15000u);
    assert(!sr_next_name(&v,dir,name)&&!mf_record_open(&v,&streaming.file,dir,name,44100,400000));
    a=(uh_audio){.rate=48000,.channels=1,.bytes=2};
    reset_verify();assert(!set_deferred(&streaming.file));
    assert(!sr_capture_init(&streaming,&a,44100,200,400000));
    for(unsigned i=0;i<48;i++)le(inject_packet+2*i,20000,2);
    for(unsigned i=0;i<24;i++)assert(!sr_capture_packet(&streaming,inject_packet,sizeof inject_packet));
    unsigned accepted=streaming.accepted;inject=&streaming;
    assert(sr_capture_drain(&streaming,0)==1&&!inject&&streaming.accepted>accepted);
    assert(streaming.used==streaming.accepted-MF_RECORD_BATCH_BYTES);
    for(unsigned i=0;i<3000;i++){
        assert(!sr_capture_packet(&streaming,inject_packet,sizeof inject_packet));
        while(sr_capture_drain(&streaming,0)>0){}
    }
    while(sr_capture_drain(&streaming,1)>0){}
    assert(streaming.packets==3025&&streaming.accepted==2u*(3025u*44100u/1000u)&&streaming.accepted>SR_RING_BYTES&&streaming.read==streaming.accepted%SR_RING_BYTES&&streaming.write==streaming.read);
    uint32_t expected_batches=(streaming.accepted+44u)/MF_RECORD_BATCH_BYTES;
    assert(streaming.file.checksum_count==expected_batches&&!verify_reads&&!verify_calls);
    assert(!mf_find_file(&v,dir,name,&e));
    verify_allowed=1;
    assert(!mf_record_finish(&streaming.file,&e)&&!mf_open(&v,&f,&e)&&!mw_parse(mf_read_at,&f,e.size,&w)&&w.data_bytes==streaming.accepted);
    assert(verify_reads==expected_batches&&verify_progress==100&&verify_calls>1);
    assert(!mf_read_at(&f,w.data_offset+2048,out,512));
    for(unsigned i=0;i<512;i+=2)assert((unsigned)(out[i]|out[i+1]<<8)==32767u);
    assert(!sr_next_name(&v,dir,name));
    assert(!mf_write_end(&v));clean();
    /* Interrupted capture: retain precisely the contiguous accepted PCM,
       including the unflushed tail. No more audio or live storage drains;
       after a terminal stop, verify and publish the exact prefix. */
    assert(!mf_write_begin(&v,wr,sync_cb));
    assert(!mf_record_open(&v,&streaming.file,dir,name,44100,200000));
    reset_verify();assert(!set_deferred(&streaming.file));
    a=(uh_audio){.rate=44100,.channels=1,.bytes=2};
    assert(!sr_capture_init(&streaming,&a,44100,100,200000));
    uint8_t real[88];for(unsigned i=0;i<44;i++)le(real+2*i,1234,2);
    for(unsigned i=0;i<39;i++)assert(!sr_capture_packet(&streaming,real,sizeof real));
    /* Mic misses a frame during WRITE data; the already issued BOT command
       still completes successfully before the valid prefix is drained. */
    interrupt_on_write=&streaming;
    assert(sr_capture_drain(&streaming,0)==1&&!interrupt_on_write);
    assert(streaming.file.checksum_count==1&&streaming.used&&streaming.accepted==39u*88u);
    assert(streaming.failed==SR_FAIL_DEADLINE);
    assert(sr_capture_can_salvage(&streaming)&&sr_capture_drain(&streaming,0)<0);
    assert(sr_capture_packet(&streaming,real,sizeof real)<0);
    assert(streaming.accepted==39u*88u&&!mf_find_file(&v,dir,name,&e));
    /* Fail closed for a nonterminal owner/MSC or a later writer error. */
    streaming.failed=SR_FAIL_MSC;assert(!sr_capture_can_salvage(&streaming)&&sr_capture_drain(&streaming,1)<0);
    streaming.failed=SR_FAIL_DEADLINE;v.write_failed=1;assert(!sr_capture_can_salvage(&streaming));v.write_failed=0;
    streaming.accepted+=2;assert(!sr_capture_can_salvage(&streaming));streaming.accepted-=2;
    while(sr_capture_drain(&streaming,1)>0){}
    assert(!streaming.used&&streaming.failed==SR_FAIL_DEADLINE);
    verify_allowed=1;assert(!mf_record_finish(&streaming.file,&e));
    assert(!mf_open(&v,&f,&e)&&!mw_parse(mf_read_at,&f,e.size,&w)&&w.data_bytes==39u*88u&&w.sample_rate==44100);
    for(unsigned off=0;off<w.data_bytes;off+=sizeof real){
        assert(!mf_read_at(&f,w.data_offset+off,out,sizeof real)&&!memcmp(real,out,sizeof real));
    }
    assert(!mf_write_end(&v));clean();assert(!sr_next_name(&v,dir,name));
    /* Restore the prior test input and ensure fresh capture clears fault. */
    a=(uh_audio){.rate=48000,.channels=1,.bytes=2};
    /* Production RAM-first path: short PCM is never written until STOP.
       Long capture hands off once, leaving at least 32 KiB for ingress. */
    assert(!mf_write_begin(&v,wr,sync_cb));
    assert(!mf_record_open(&v,&streaming.file,dir,name,44100,400000u));
    reset_verify();assert(!set_deferred(&streaming.file));
    a=(uh_audio){.rate=44100,.channels=1,.bytes=2};
    assert(!sr_capture_init(&streaming,&a,44100,100,400000u));
    before=writes;
    for(unsigned i=0;i<1000;i++){
        assert(!sr_capture_packet(&streaming,real,sizeof real));
        assert(!sr_capture_drain_live(&streaming));
    }
    assert(!sr_capture_stream_ready(&streaming)&&streaming.accepted==88000u&&writes==before);
    while(sr_capture_drain(&streaming,1)>0){}
    assert(!streaming.used&&writes>before);
    verify_allowed=1;assert(!mf_record_finish(&streaming.file,&e)&&e.size==88044u);
    assert(!mf_open(&v,&f,&e)&&!mw_parse(mf_read_at,&f,e.size,&w)&&w.data_bytes==88000u);
    assert(!mf_read_at(&f,w.data_offset+87912u,out,sizeof real)&&!memcmp(real,out,sizeof real));
    assert(!sr_next_name(&v,dir,name));
    assert(!mf_record_open(&v,&streaming.file,dir,name,44100,400000u));
    reset_verify();assert(!set_deferred(&streaming.file));
    assert(!sr_capture_init(&streaming,&a,44100,100,400000u));before=writes;
    while(streaming.accepted+sizeof real<SR_STREAM_START_BYTES){
        assert(!sr_capture_packet(&streaming,real,sizeof real)&&!sr_capture_drain_live(&streaming));
    }
    assert(writes==before&&streaming.used==streaming.accepted&&!sr_capture_stream_ready(&streaming));
    assert(!sr_capture_packet(&streaming,real,sizeof real)&&sr_capture_stream_ready(&streaming));
    assert(streaming.used<SR_RING_BYTES&&sr_capture_drain_live(&streaming)==1&&writes==before+4u);
    while(streaming.used>=MF_RECORD_BATCH_BYTES)assert(sr_capture_drain_live(&streaming)==1);
    assert(sr_capture_stream_ready(&streaming)&&streaming.used<MF_RECORD_BATCH_BYTES);
    for(unsigned i=0;i<1000;i++){
        assert(!sr_capture_packet(&streaming,real,sizeof real)&&sr_capture_drain_live(&streaming)>=0);
    }
    while(sr_capture_drain(&streaming,1)>0){}
    verify_allowed=1;assert(!mf_record_finish(&streaming.file,&e)&&e.size==streaming.accepted+44u);
    assert(!mf_open(&v,&f,&e)&&!mw_parse(mf_read_at,&f,e.size,&w)&&w.data_bytes==streaming.accepted);
    assert(!mf_read_at(&f,w.data_offset+w.data_bytes-sizeof real,out,sizeof real)&&!memcmp(real,out,sizeof real));
    assert(!mf_write_end(&v));clean();assert(!sr_next_name(&v,dir,name));
    a=(uh_audio){.rate=48000,.channels=1,.bytes=2};
    /* PCM resampling, cap, overrun and malformed frames before any publish. */
    assert(!sr_capture_init(&streaming,&a,11025,100,22050));
    for(unsigned i=0;i<1000;i++)assert(!sr_capture_packet(&streaming,inject_packet,sizeof inject_packet));
    assert(streaming.full&&streaming.accepted==22050);
    assert(!sr_capture_init(&streaming,&a,44100,100,SR_RING_BYTES+4096u));
    unsigned packet=0;while(!streaming.failed&&packet++<SR_RING_BYTES/88u+10u)(void)sr_capture_packet(&streaming,inject_packet,sizeof inject_packet);
    assert(streaming.failed==SR_FAIL_RING&&streaming.used==SR_RING_BYTES&&streaming.accepted==SR_RING_BYTES);
    assert(!sr_capture_init(&streaming,&a,44100,100,200000));
    assert(sr_capture_packet(&streaming,inject_packet,5)<0&&streaming.failed==SR_FAIL_PACKET);
    sr_capture_fail(&streaming,SR_FAIL_STOP);assert(streaming.failed==SR_FAIL_PACKET);
    assert(!sr_capture_init(&streaming,&a,44100,100,200000));
    assert(!sr_capture_packet(&streaming,inject_packet,24)&&streaming.packets==1);
    assert(sr_capture_packet(&streaming,inject_packet,24)<0&&streaming.failed==SR_FAIL_CADENCE);
    /* Validate every supported input/output rate against exact fractional
       packet cadence, both signs and subframe widths. */
    const uint32_t inputs[]={11025,16000,22050,32000,44100,48000},outputs[]={11025,22050,44100};
    for(unsigned i=0;i<6;i++)for(unsigned j=0;j<3;j++){
        a=(uh_audio){.rate=inputs[i],.channels=1,.bytes=3};
        assert(!sr_capture_init(&streaming,&a,outputs[j],100,200000));
        uint8_t neg[150];for(unsigned k=0;k<50;k++)le(neg+k*3,((uint32_t)-12345*256u)&0xffffffu,3);
        for(unsigned fno=0;fno<100;fno++){
            unsigned count=(fno+1u)*a.rate/1000u-fno*a.rate/1000u;
            assert(!sr_capture_packet(&streaming,neg,count*3u));
        }
        assert(streaming.accepted==2u*((a.rate/10u)*outputs[j]/a.rate));
        assert(streaming.accepted>1000);
        unsigned off=streaming.accepted-2;
        assert((uint16_t)(streaming.ring[off]|streaming.ring[off+1]<<8)==(uint16_t)-12345);
    }
    a=(uh_audio){.rate=48000,.channels=1,.bytes=2};
    assert(!sr_capture_init(&streaming,&a,11025,100,200000));
    for(unsigned i=0;i<48;i++)le(inject_packet+2*i,(uint16_t)(i&1?20000:-20000),2);
    for(unsigned i=0;i<100;i++)assert(!sr_capture_packet(&streaming,inject_packet,sizeof inject_packet));
    for(unsigned i=1000;i<streaming.accepted;i+=2){
        uint16_t u=(uint16_t)(streaming.ring[i]|streaming.ring[i+1]<<8);
        int x=u<32768?u:(int)u-65536;assert(x>=-5&&x<=5);
    }
    puts("capture PCM24 stereo/downmix, exact-rate FIR, gain clip, concurrent ring drain, bounded cap and failure PASS");
    /* Readback failure leaves filesystem dirty and does not publish a WAV. */
    assert(!mf_write_begin(&v,wr,sync_cb));
    assert(!mf_record_open(&v,&rec,dir,name,44100,1024u));
    corrupt_at=writes+1;assert(mf_record_append(&rec,pcm,512)<0&&v.write_failed);
    assert(mf_record_finish(&rec,&e)<0&&mf_find_file(&v,dir,name,&e)==0);
    assert(mf_write_end(&v)<0&&mf_write_begin(&v,wr,sync_cb)<0);
    free(image);writes=corrupt_at=0;setup();
    assert(!mf_write_begin(&v,wr,sync_cb));
    assert(!mf_record_open(&v,&rec,v.root,"rec001.wav",44100,4096u));
    assert(!mf_record_set_batch(&rec,batch_cb));
    corrupt_at=writes+3;
    assert(mf_record_append(&rec,pcm,sizeof pcm)<0&&v.write_failed);
    assert(mf_record_finish(&rec,&e)<0&&mf_find_file(&v,v.root,"rec001.wav",&e)==0);
    assert(mf_write_end(&v)<0);
    free(image);writes=corrupt_at=0;setup();
    assert(!mf_write_begin(&v,wr,sync_cb));
    /* The entire cap must fit the table, no switch from deferred to immediate mode. */
    assert(mf_record_open(&v,&rec,v.root,"rec001.wav",44100,UINT32_MAX-45u)==-2);
    assert(!mf_record_open(&v,&rec,v.root,"rec001.wav",44100,4096u));
    reset_verify();
    assert(mf_record_set_deferred(&rec,deferred_write,deferred_read,checksums,1,progress_cb)<0);
    assert(!set_deferred(&rec)&&mf_record_set_batch(&rec,batch_cb)<0);
    assert(!mf_record_append(&rec,pcm,sizeof pcm)&&rec.checksum_count==1&&!verify_reads);
    assert(!mf_record_abort(&rec)&&!verify_reads&&mf_find_file(&v,v.root,"rec001.wav",&e)==0);
    /* Subsector, exact sector, partial batch, exact batch, and batch+tail:
       verify complete output including the PCM in the first rewritten sector. */
    const unsigned lengths[]={10,468,1300,2004,2222};
    const char *const names[]={"rec001.wav","rec002.wav","rec003.wav","rec004.wav","rec005.wav"};
    for(unsigned i=0;i<sizeof lengths/sizeof lengths[0];i++){
        unsigned n=lengths[i],count=(n+44u)/MF_RECORD_BATCH_BYTES;
        assert(!mf_record_open(&v,&rec,v.root,names[i],22050,n));reset_verify();assert(!set_deferred(&rec));
        assert(!mf_record_append(&rec,pcm,n)&&rec.checksum_count==count&&!verify_reads);
        verify_allowed=1;assert(!mf_record_finish(&rec,&e)&&verify_reads==count&&verify_progress==100);
        assert(!mf_open(&v,&f,&e)&&!mw_parse(mf_read_at,&f,e.size,&w)&&w.data_bytes==n);
        assert(!mf_read_at(&f,w.data_offset,out,n)&&!memcmp(pcm,out,n));
    }
    /* Corrupt one successful WRITE, not detected while recording. STOP must
       detect the altered physical data, refuse publication and keep FAT dirty. */
    assert(!mf_record_open(&v,&rec,v.root,"rec006.wav",44100,4096u));reset_verify();assert(!set_deferred(&rec));
    corrupt_at=writes+3;
    assert(!mf_record_append(&rec,pcm,sizeof pcm)&&!v.write_failed&&rec.checksum_count==1&&!verify_reads);
    assert(mf_find_file(&v,v.root,"rec006.wav",&e)==0);
    verify_allowed=1;
    assert(mf_record_finish(&rec,&e)<0&&rec.verify_failed&&v.write_failed&&verify_reads==1&&verify_progress==0);
    assert(mf_find_file(&v,v.root,"rec006.wav",&e)==0&&mf_write_end(&v)<0);
    assert(!mf_mount(&v,rd,0,0,BLOCKS));before=writes;
    assert(mf_write_begin(&v,wr,sync_cb)==MF_WRITE_DIRTY&&writes==before);
    free(image);writes=corrupt_at=0;setup();assert(!mf_write_begin(&v,wr,sync_cb));
    assert(!mf_record_open(&v,&rec,v.root,"rec001.wav",44100,5000u));reset_verify();assert(!set_deferred(&rec));
    assert(!mf_record_append(&rec,pcm,sizeof pcm)&&!mf_record_append(&rec,pcm,sizeof pcm)&&rec.checksum_count==2);
    assert(!verify_reads);verify_allowed=1;verify_fail_at=2;
    assert(mf_record_finish(&rec,&e)<0&&rec.verify_failed&&v.write_failed&&verify_reads==2&&verify_progress==50);
    assert(!mf_find_file(&v,v.root,"rec001.wav",&e)&&mf_write_end(&v)<0);
    free(image);writes=corrupt_at=0;setup();assert(!mf_write_begin(&v,wr,sync_cb));
    assert(!mf_record_open(&v,&streaming.file,v.root,"rec001.wav",44100,5000u));reset_verify();assert(!set_deferred(&streaming.file));
    a=(uh_audio){.rate=44100,.channels=1,.bytes=2};
    assert(!sr_capture_init(&streaming,&a,44100,100,5000u));
    for(unsigned i=0;i<39;i++)assert(!sr_capture_packet(&streaming,real,sizeof real));
    interrupt_on_write=&streaming;fail_at=writes+2;
    assert(sr_capture_drain(&streaming,0)<0&&!interrupt_on_write&&streaming.failed==SR_FAIL_DEADLINE);
    assert(v.write_failed&&!sr_capture_can_salvage(&streaming)&&sr_capture_drain(&streaming,1)<0);
    assert(!mf_find_file(&v,v.root,"rec001.wav",&e)&&mf_write_end(&v)<0);
    free(image);writes=fail_at=corrupt_at=0;setup();assert(!mf_write_begin(&v,wr,sync_cb));
    /* Write benchmark: existing file unchanged, no named scratch file, whole
       reserved free extent released only after physical verification. */
    assert(!mf_put(&v,v.root,"keep.wav",1024,pattern,0,0,&e));mf_entry keep=e;
    assert(mf_record_open_scratch(&v,&rec,MF_SCRATCH_MAX_BYTES+MF_RECORD_BATCH_BYTES)<0);
    assert(mf_record_open_scratch(&v,&rec,1000)<0);
    assert(!mf_record_open_scratch(&v,&rec,MF_SCRATCH_MAX_BYTES));first=rec.first;reserved=rec.reserved;
    reset_verify();assert(!set_deferred(&rec));
    up_write_result result;bench_time=UINT32_MAX-10000u;bench_step=24000u;
    assert(!up_write_run(&rec,streaming.ring,bench_ticks,0,24,0,&result));
    assert(result.bytes==MF_SCRATCH_MAX_BYTES&&result.io.kbps==2048&&result.io.avg_us==1000&&result.io.peak_us==1000);
    assert(!verify_reads&&mf_record_finish(&rec,&e)<0&&fat(first)!=0);
    verify_allowed=1;assert(!mf_record_discard_verified(&rec)&&verify_reads==1024&&fat(first)==0&&fat(first+reserved-1)==0);
    assert(!mf_open(&v,&f,&keep)&&!mf_read_at(&f,0,out,1024));for(unsigned i=0;i<1024;i++)assert(out[i]==(uint8_t)i);
    /* Slow device stops only after an acknowledged batch, verifies the prefix,
       then releases the entire reservation. */
    assert(!mf_record_open_scratch(&v,&rec,MF_SCRATCH_MAX_BYTES));first=rec.first;reserved=rec.reserved;
    reset_verify();assert(!set_deferred(&rec));bench_step=24000000u;
    assert(up_write_run(&rec,streaming.ring,bench_ticks,0,24,0,&result)==1&&result.bytes==15u*MF_RECORD_BATCH_BYTES);
    verify_allowed=1;assert(!mf_record_discard_verified(&rec)&&verify_reads==15&&fat(first)==0&&fat(first+reserved-1)==0);
    assert(!mf_write_end(&v));clean();
    /* Corrupt scratch media must fail closed, never release an uncertain chain. */
    assert(!mf_write_begin(&v,wr,sync_cb));assert(!mf_record_open_scratch(&v,&rec,2u*MF_RECORD_BATCH_BYTES));first=rec.first;
    reset_verify();assert(!set_deferred(&rec));corrupt_at=writes+3;bench_step=24000u;
    assert(!up_write_run(&rec,streaming.ring,bench_ticks,0,24,0,&result));verify_allowed=1;
    assert(mf_record_discard_verified(&rec)<0&&v.write_failed&&fat(first)!=0&&mf_write_end(&v)<0);
    assert(!mf_mount(&v,rd,0,0,BLOCKS)&&mf_write_begin(&v,wr,sync_cb)==MF_WRITE_DIRTY);
    free(image);writes=fail_at=corrupt_at=0;setup();assert(!mf_write_begin(&v,wr,sync_cb));
    /* Armed pre-roll repeatedly wraps the existing ring without writing.
       Trigger, keep exactly 10 ms of preceding audio, then stop after
       100 ms of quiet; trailing trim crosses previously written batches. */
    a=(uh_audio){.rate=44100,.channels=1,.bytes=2};
    uint8_t quiet[88],loud[88];for(unsigned i=0;i<88;i+=2){le(quiet+i,10,2);le(loud+i,10000,2);}
    assert(!mf_record_open(&v,&streaming.file,v.root,"trig.wav",44100,20000));
    reset_verify();assert(!set_deferred(&streaming.file));
    assert(!sr_capture_init(&streaming,&a,44100,100,20000));
    assert(!sr_capture_configure(&streaming,15,10,100,2,5));
    before=writes;
    for(unsigned i=0;i<3000;i++){assert(!sr_capture_packet(&streaming,quiet,sizeof quiet));assert(!sr_capture_drain_live(&streaming));}
    assert(!streaming.started&&!streaming.accepted&&streaming.used==882&&writes==before);
    assert(!sr_capture_packet(&streaming,loud,sizeof loud));
    assert(streaming.started&&streaming.accepted==970&&sr_capture_keep_bytes(&streaming)==970);
    for(unsigned i=0;i<101;i++)assert(!sr_capture_packet(&streaming,quiet,sizeof quiet));
    assert(streaming.full&&streaming.auto_stopped&&streaming.accepted==9790&&sr_capture_keep_bytes(&streaming)==970);
    while(sr_capture_drain(&streaming,1)>0){}
    verify_allowed=1;assert(!mf_record_finish_length(&streaming.file,&e,970)&&verify_reads==4&&e.size==1014);
    assert(!mf_open(&v,&f,&e)&&!mw_parse(mf_read_at,&f,e.size,&w)&&w.data_bytes==970);
    assert(!mf_read_at(&f,w.data_offset,out,970));
    for(unsigned i=0;i<970;i+=2)assert((out[i]|out[i+1]<<8)==(i<882?10:10000));
    assert(!mf_record_open(&v,&streaming.file,v.root,"cancel.wav",44100,1000));first=streaming.file.first;
    assert(!sr_capture_init(&streaming,&a,44100,100,1000)&&!sr_capture_configure(&streaming,0,10,0,1,5));
    assert(!sr_capture_packet(&streaming,quiet,sizeof quiet)&&!streaming.started&&!streaming.accepted);
    assert(!sr_capture_drain(&streaming,1)&&!mf_record_abort(&streaming.file)&&!fat(first)&&!mf_find_file(&v,v.root,"cancel.wav",&e));
    /* Network PCM crosses the RAM-first handoff; a missing packet must
       retain exactly the contiguous prefix and verify every stored batch. */
    assert(!mf_record_open(&v,&streaming.file,v.root,"nettest.wav",44100,300000));
    reset_verify();assert(!set_deferred(&streaming.file));
    assert(!sr_capture_init_pcm(&streaming,44100,1,2,44100,100,300000));
    vb_receiver net;assert(!vb_receiver_init(&net,&streaming,"STREAMER"));
    uint8_t net_packet[VB_HEADER+512]={0};
    memcpy(net_packet,"VBAN",4);net_packet[4]=16;net_packet[5]=255;net_packet[7]=1;
    memcpy(net_packet+8,"STREAMER",8);
    before=batches;
    for(unsigned i=0;i<420;i++){
        le(net_packet+24,i,4);
        for(unsigned j=0;j<512;j+=2)le(net_packet+VB_HEADER+j,i,2);
        assert(vb_receiver_push(&net,1,net_packet,sizeof net_packet,i*6)==1);
        assert(sr_capture_drain_live(&streaming)>=0);
    }
    assert(batches>before&&!verify_reads&&streaming.accepted==420u*512u);
    le(net_packet+24,421,4);
    assert(vb_receiver_push(&net,1,net_packet,sizeof net_packet,2526)==1);
    assert(vb_receiver_poll(&net,2626)<0&&streaming.failed==SR_FAIL_NET_GAP);
    assert(sr_capture_can_salvage(&streaming));
    int net_rc;while((net_rc=sr_capture_drain(&streaming,1))>0){}
    assert(!net_rc&&!streaming.used);
    verify_allowed=1;
    assert(!mf_record_finish_length(&streaming.file,&e,sr_capture_keep_bytes(&streaming)));
    assert(verify_reads==(420u*512u+44u)/MF_RECORD_BATCH_BYTES&&verify_progress==100);
    assert(!mf_open(&v,&f,&e)&&!mw_parse(mf_read_at,&f,e.size,&w)&&w.data_bytes==420u*512u);
    for(unsigned i=0;i<420;i++){
        assert(!mf_read_at(&f,w.data_offset+i*512u,out,512));
        for(unsigned j=0;j<512;j+=2)assert((unsigned)(out[j]|out[j+1]<<8)==i);
    }
    assert(!mf_write_end(&v));clean();assert(!mf_write_begin(&v,wr,sync_cb));
    /* Trim below the header sector, and verify discarded complete batches
       too: damage even outside the retained prefix blocks publication. */
    assert(!mf_record_open(&v,&rec,v.root,"tiny.wav",44100,1000));
    reset_verify();assert(!set_deferred(&rec)&&!mf_record_append(&rec,pcm,100));
    verify_allowed=1;assert(!mf_record_finish_length(&rec,&e,20)&&e.size==64);
    assert(!mf_open(&v,&f,&e)&&!mw_parse(mf_read_at,&f,e.size,&w)&&w.data_bytes==20&&!mf_read_at(&f,44,out,20)&&!memcmp(out,pcm,20));
    assert(!mf_record_open(&v,&rec,v.root,"badtrim.wav",44100,5000));
    reset_verify();assert(!set_deferred(&rec));corrupt_at=writes+6;
    assert(!mf_record_append(&rec,pcm,2200)&&!mf_record_append(&rec,pcm,2200));
    verify_allowed=1;assert(mf_record_finish_length(&rec,&e,20)<0&&rec.verify_failed&&!mf_find_file(&v,v.root,"badtrim.wav",&e)&&mf_write_end(&v)<0);
    free(image);writes=fail_at=corrupt_at=0;setup();assert(!mf_write_begin(&v,wr,sync_cb));
    /* >120s at 11k, fragmented extension, readback and exact file size. */
    assert(!mf_record_open_stream(&v,&rec,v.root,"LONG.WAV",11025,runs,MF_RECORD_RUN_CAP));
    first=rec.first;reserved=rec.reserved;
    uint32_t obstacle=first+reserved;
    le(image[FAT+obstacle/128]+4*(obstacle%128),0x0fffffff,4);
    le(image[FAT+FATSZ+obstacle/128]+4*(obstacle%128),0x0fffffff,4);
    v.fat_cached=UINT32_MAX;
    reset_verify();assert(!mf_record_set_stream(&rec,deferred_write,deferred_read,progress_cb));
    for(unsigned i=0;i<1400;i++)assert(!mf_record_append(&rec,pcm,2048));
    assert(rec.reserved>reserved&&rec.size==1400u*2048u+44u);
    verify_allowed=1;assert(!mf_record_finish(&rec,&e)&&e.size==1400u*2048u+44u);
    assert(!mf_open(&v,&f,&e)&&!mw_parse(mf_read_at,&f,e.size,&w)&&w.data_bytes==1400u*2048u);
    assert(!mf_read_at(&f,44u+1100u*2048u,out,2048)&&!memcmp(out,pcm,2048));
    assert(fat(obstacle)==0x0fffffff);assert(!mf_write_end(&v));clean();
    free(image);writes=0;setup();assert(!mf_write_begin(&v,wr,sync_cb));
    assert(!mf_record_open_stream(&v,&rec,v.root,"FULL.WAV",11025,runs,MF_RECORD_RUN_CAP));first=rec.first;reserved=rec.reserved;
    /* Occupy all other clusters to exercise clean full, not failed I/O. */
    for(uint32_t c=first+reserved;c<=v.max_cluster;c++){
        le(image[FAT+c/128]+4*(c%128),0x0fffffff,4);
        le(image[FAT+FATSZ+c/128]+4*(c%128),0x0fffffff,4);
    }
    v.fat_cached=UINT32_MAX;
    reset_verify();assert(!mf_record_set_stream(&rec,deferred_write,deferred_read,progress_cb));
    int full=0;for(unsigned i=0;i<2000;i++){int rc=mf_record_append(&rec,pcm,2048);if(rc){assert(rc==-2);full=1;break;}}
    assert(full&&!v.write_failed&&!mf_record_abort(&rec)&&!fat(first)&&!fat(first+reserved-1));
    assert(!mf_find_file(&v,v.root,"FULL.WAV",&e)&&!mf_write_end(&v));clean();
    free(image);writes=0;setup();assert(!mf_write_begin(&v,wr,sync_cb));
    assert(!mf_mkdir(&v,v.root,"STREAMER",&root)&&!mf_write_end(&v));
    uint8_t mac[6],mac2[6];char pass[17],pass2[17];rng_calls=0;
    assert(!sr_wifi_identity(&v,root.cluster,fake_random,wr,sync_cb,mac,pass));
    assert(rng_calls==1&&strlen(pass)==16&&(mac[0]&3)==2);clean();before=writes;
    assert(!mf_mount(&v,rd,0,0,BLOCKS));
    assert(!sr_wifi_identity(&v,root.cluster,fake_random,wr,sync_cb,mac2,pass2));
    assert(!memcmp(mac,mac2,6)&&!strcmp(pass,pass2)&&rng_calls==1&&writes==before);
    assert(mf_find_file(&v,root.cluster,"WIFI.KEY",&e)==1);
    image[DATA+e.cluster-2][10]^=1;v.data_cached=UINT32_MAX;
    assert(sr_wifi_identity(&v,root.cluster,fake_random,wr,sync_cb,mac2,pass2)<0&&writes==before);
    assert(!mf_write_begin(&v,wr,sync_cb));
    assert(!sr_instrument_destination(&v,root.cluster,&samples,&dir,name,15,36)&&!strcmp(name,"note036.wav"));
    assert(!mf_put(&v,dir,name,48,pattern,0,0,&e));
    assert(sr_instrument_destination(&v,root.cluster,&samples,&dir,name,15,36)==-2);
    assert(!sr_instrument_destination(&v,root.cluster,&samples,&dir,name,15,37)&&!strcmp(name,"note037.wav"));
    assert(!mf_write_end(&v));clean();
    /* Corrupted chain link never frees an unrelated allocated file. */
    assert(!mf_write_begin(&v,wr,sync_cb));
    mf_entry foreign;assert(!mf_put(&v,v.root,"KEEP.WAV",2048,pattern,0,0,&foreign));
    assert(!mf_record_open_stream(&v,&rec,v.root,"BADLINK.WAV",11025,runs,MF_RECORD_RUN_CAP));
    first=rec.first;uint32_t original_fat=fat(foreign.cluster);
    le(image[FAT+first/128]+4*(first%128),foreign.cluster,4);
    le(image[FAT+FATSZ+first/128]+4*(first%128),foreign.cluster,4);v.fat_cached=UINT32_MAX;
    assert(mf_record_abort(&rec)<0&&v.write_failed&&fat(foreign.cluster)==original_fat&&mf_write_end(&v)<0);
    /* FAT32 max even PCM cannot wrap RIFF length or capture counter. */
    assert(MF_RECORD_MAX_PCM+44u==UINT32_MAX-1u);
    assert(!sr_capture_init_pcm(&streaming,44100,1,2,44100,100,MF_RECORD_MAX_PCM));
    streaming.accepted=MF_RECORD_MAX_PCM-2u;
    assert(!sr_capture_network(&streaming,pcm,2)&&streaming.full&&!streaming.auto_stopped&&streaming.accepted==MF_RECORD_MAX_PCM);
    free(image);puts("RAM-first capture, trigger/pre-roll, auto-stop, verified trim, scratch benchmark, FAT safety PASS");
}
