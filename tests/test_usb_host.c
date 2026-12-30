/* SPDX-License-Identifier: GPL-3.0-only */
#include "usb_host.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static const uint8_t stick[]={9,2,32,0,1,1,0,0x80,50,9,4,0,0,2,8,6,0x50,0,7,5,0x82,2,64,0,0,7,5,1,2,64,0,0};
static const uint8_t hub[]={9,2,25,0,1,1,0,0xe0,0,9,4,0,0,1,9,0,0,0,7,5,0x81,3,1,0,12};
static const uint8_t mic[]={
    9,2,73,0,2,3,0,0x80,50,
    9,4,0,0,0,1,1,0,0, /* AudioControl */
    9,4,2,0,0,1,2,0,0,
    9,4,2,1,1,1,2,0,0,
    7,0x24,1,1,1,1,0,
    14,0x24,2,1,2,3,24,2,0x44,0xac,0,0x80,0xbb,0,
    9,5,0x83,5,0x20,1,1,0,0,
    7,0x25,1,1,0,0,0
};
typedef struct {unsigned root,active,device[9],powered,reset,configured,wait,control,fail_reset,oversize;} mock;
static int ctl(void *ctx,unsigned addr,unsigned mps,unsigned rt,unsigned req,unsigned val,unsigned idx,uint8_t *b,unsigned n){
    mock *t=ctx;t->control++;
    assert(mps==8||mps==64);
    if(addr==1&&t->root==9&&(rt==0x23||rt==0xa3||rt==0xa0)){
        if(rt==0xa0){assert(req==6&&val==0x2900&&n==7);const uint8_t h[]={9,0x29,3,0,0,50,0};memcpy(b,h,7);return 7;}
        assert(idx>=1&&idx<=3);
        unsigned bit=1u<<idx;
        if(rt==0x23){assert(n==0);if(req==3&&val==8)t->powered|=bit;
            else if(req==3&&val==4){assert(t->powered==14);t->active=idx;t->reset|=bit;}
            else if(req==1&&val==20)t->reset&=~bit;
            else assert(req==1&&val==16);
            return 0;
        }
        assert(n==4&&req==0);
        memset(b,0,4);
        if(idx!=3){b[0]=1;b[1]=1;b[2]=1;if(t->reset&bit){b[0]=3;b[2]=t->fail_reset?0:16;}}
        return 4;
    }
    unsigned dev=addr?t->device[addr]:t->active==0?t->root:t->active==1?1:8;
    assert(dev);
    if(req==6&&rt==0x80&&val==0x100){uint8_t desc[18]={18,1,0,2,0,0,0,64};desc[4]=dev==9?9:0;desc[17]=1;
        assert(n==8||n==18);memcpy(b,desc,n);return n;}
    if(req==5&&rt==0){assert(!addr&&val<9&&!t->device[val]);t->device[val]=dev;return 0;}
    if(req==6&&rt==0x80&&val==0x200){
        const uint8_t *d=dev==9?hub:dev==1?mic:stick;unsigned size=dev==9?sizeof hub:dev==1?sizeof mic:sizeof stick;
        assert(n==9||n==size);memcpy(b,d,n);if(t->oversize){b[2]=0xff;b[3]=0x7f;}return n;
    }
    if(req==9&&rt==0){assert(addr&&val==(dev==1?3u:1u));t->configured|=1u<<addr;return 0;}
    assert(0);return -1;
}
static void wait_cb(void *ctx,unsigned ms){((mock *)ctx)->wait+=ms;}
typedef struct {int alt,set,get;uint32_t returned;unsigned calls;} activation_mock;
static int act_ctl(void *ctx,unsigned addr,unsigned mps,unsigned rt,unsigned req,unsigned val,unsigned idx,uint8_t *b,unsigned n){
    activation_mock *m=ctx;m->calls++;assert(addr==2&&mps==64);
    if(rt==1){assert(req==11&&val==1&&idx==2&&!n&&!b);return m->alt;}
    assert(n==3&&val==0x100&&idx==0x83);
    if(rt==0x22){assert(req==1&&b[0]==0x44&&b[1]==0xac&&!b[2]);return m->set;}
    assert(rt==0xa2&&req==0x81);
    if(m->get==3){b[0]=(uint8_t)m->returned;b[1]=(uint8_t)(m->returned>>8);b[2]=(uint8_t)(m->returned>>16);}
    return m->get;
}
int main(void){
    uh_msc m={0};uh_audio a={0};
    assert(!uh_parse_config(stick,sizeof stick,&m,&a)&&m.in==2&&m.out==1&&!a.ep);
    assert(!uh_parse_config(mic,sizeof mic,&m,&a)&&!m.in&&a.ep==3&&a.rate==44100&&a.iface==2&&a.alt==1&&a.channels==2&&a.bytes==3&&a.packet==288&&a.frequency_control);
    uint8_t b[sizeof mic];memcpy(b,mic,sizeof b);b[9]=0;assert(uh_parse_config(b,sizeof b,&m,&a)<0);
    memcpy(b,mic,sizeof b);b[34]=2; /* protocol UAC2, no capture */assert(!uh_parse_config(b,sizeof b,&m,&a)&&!a.ep);
    memcpy(b,mic,sizeof b);b[57+3]=2; /* bulk instead of ISO */assert(!uh_parse_config(b,sizeof b,&m,&a)&&!a.ep);
    assert(uh_parse_config(mic,sizeof mic-1,&m,&a)<0);
    uh_devices d;uint8_t scratch[128];mock t={.root=9};
    assert(!uh_discover(&d,ctl,wait_cb,&t,scratch,sizeof scratch));
    assert(d.hub_address==1&&d.hub_ports==3&&d.audio.address==2&&d.audio.port==1&&d.msc.address==3&&d.msc.port==2);
    assert(t.configured==14&&t.powered==14&&t.wait>=200);
    t=(mock){.root=8};assert(!uh_discover(&d,ctl,wait_cb,&t,scratch,sizeof scratch)&&d.msc.address==1&&!d.hub_address&&!d.audio.ep);
    t=(mock){.root=9,.fail_reset=1};assert(uh_discover(&d,ctl,wait_cb,&t,scratch,sizeof scratch)<0&&!d.msc.in);
    t=(mock){.root=8,.oversize=1};assert(uh_discover(&d,ctl,wait_cb,&t,scratch,sizeof scratch)<0&&!d.msc.in);
    a=(uh_audio){.rate=44100,.address=2,.mps=64,.iface=2,.alt=1,.ep=3,.frequency_control=1};
    activation_mock am={.set=3,.get=3,.returned=44100};
    assert(uh_audio_activate(&a,act_ctl,&am)==UH_ACT_OK&&am.calls==3);
    am=(activation_mock){.set=3,.get=UH_CTL_STALL};assert(uh_audio_activate(&a,act_ctl,&am)==UH_ACT_OK);
    am=(activation_mock){.set=UH_CTL_STALL,.get=3,.returned=44100};assert(uh_audio_activate(&a,act_ctl,&am)==UH_ACT_OK);
    am=(activation_mock){.set=UH_CTL_STALL,.get=UH_CTL_STALL};assert(uh_audio_activate(&a,act_ctl,&am)==UH_ACT_GET_RATE);
    am=(activation_mock){.set=-1,.get=3,.returned=44100};assert(uh_audio_activate(&a,act_ctl,&am)==UH_ACT_SET_RATE&&am.calls==2);
    am=(activation_mock){.set=3,.get=-1};assert(uh_audio_activate(&a,act_ctl,&am)==UH_ACT_GET_RATE);
    am=(activation_mock){.set=3,.get=3,.returned=48000};assert(uh_audio_activate(&a,act_ctl,&am)==UH_ACT_RATE_MISMATCH);
    am=(activation_mock){.alt=-1};assert(uh_audio_activate(&a,act_ctl,&am)==UH_ACT_ALT&&am.calls==1);
    a.frequency_control=0;am=(activation_mock){0};assert(uh_audio_activate(&a,act_ctl,&am)==UH_ACT_OK&&am.calls==1);
    puts("UAC activation ACK, terminal STALL compatibility, confirmed rate and transport failure PASS");
    assert(uh_record_bulk_window(0,308)==500);
    assert(uh_record_bulk_window(0,450)==400);
    assert(uh_record_bulk_window(UH_RECORD_PRESSURE_BYTES,450)==500);
    assert(uh_record_write_pause(0,308)==1000);
    assert(uh_record_write_pause(0,450)==2000);
    assert(!uh_record_write_pause(UH_RECORD_PRESSURE_BYTES,450));
    uh_schedule sc;uh_schedule_reset(&sc);
    assert(uh_schedule_next(&sc,0,0,0)==UH_WAIT);
    assert(uh_schedule_next(&sc,0,990,0)==UH_WAIT);
    assert(uh_schedule_next(&sc,1,1000,0)==UH_AUDIO);
    assert(!uh_schedule_complete(&sc,UH_AUDIO,1,1200,1));
    sc.bulk_window_us=(uint16_t)uh_record_bulk_window(0,450);
    assert(uh_schedule_next(&sc,1,1400,1)==UH_WAIT);
    sc.bulk_window_us=(uint16_t)uh_record_bulk_window(UH_RECORD_PRESSURE_BYTES,450);
    assert(uh_schedule_next(&sc,1,1400,1)==UH_BULK);
    assert(!uh_schedule_complete(&sc,UH_BULK,1,1450,1));
    uh_schedule_reset(&sc);assert(sc.bulk_window_us==500&&!sc.owner&&!sc.failed);
    assert(uh_schedule_next(&sc,2047,990,1)==UH_WAIT); /* wait for actual SOF edge */
    assert(uh_schedule_next(&sc,0,1000,1)==UH_AUDIO);
    assert(uh_schedule_next(&sc,0,1010,1)==UH_WAIT); /* don't seize active owner */
    assert(uh_schedule_complete(&sc,UH_BULK,0,1100,1)<0&&sc.owner==UH_AUDIO);
    assert(!uh_schedule_complete(&sc,UH_AUDIO,0,1220,1));
    assert(uh_schedule_next(&sc,0,1300,1)==UH_BULK);
    assert(uh_schedule_next(&sc,0,1990,1)==UH_WAIT);
    assert(uh_schedule_next(&sc,1,2050,1)==UH_WAIT); /* NAK in flight */
    assert(!uh_schedule_complete(&sc,UH_BULK,1,2060,1));
    assert(uh_schedule_next(&sc,1,2070,1)==UH_AUDIO);
    assert(!uh_schedule_complete(&sc,UH_AUDIO,1,2300,1));
    assert(uh_schedule_next(&sc,1,2489,1)==UH_BULK); /* 499 us since last pre-edge observation */
    assert(!uh_schedule_complete(&sc,UH_BULK,1,2490,1));
    assert(uh_schedule_next(&sc,1,2490,1)==UH_WAIT); /* wider 500 us guard starts here */
    assert(uh_schedule_next(&sc,1,2810,1)==UH_WAIT);
    assert(uh_schedule_next(&sc,1,2990,1)==UH_WAIT);
    assert(uh_schedule_next(&sc,2,3000,1)==UH_AUDIO);
    assert(!uh_schedule_complete(&sc,UH_AUDIO,2,3200,1));
    assert(uh_schedule_next(&sc,2,3210,1)==UH_BULK);
    assert(uh_schedule_next(&sc,5,6010,1)==UH_WAIT);
    assert(uh_schedule_complete(&sc,UH_BULK,5,6020,1)<0);
    assert(uh_schedule_next(&sc,5,6030,1)==UH_ERROR&&sc.failed==UH_FAULT_GAP);
    uh_schedule_reset(&sc);assert(uh_schedule_next(&sc,0,0xfffffff0u,1)==UH_WAIT);
    assert(uh_schedule_next(&sc,1,0x20u,1)==UH_AUDIO);
    assert(!uh_schedule_complete(&sc,UH_AUDIO,1,0x80u,1));
    assert(uh_schedule_next(&sc,1,0x100u,1)==UH_BULK);
    assert(uh_schedule_complete(&sc,UH_BULK,1,0x200u,0)<0);
    assert(uh_schedule_next(&sc,2,0x500u,1)==UH_ERROR);
    assert(sc.failed==UH_FAULT_TERMINAL);
    uh_schedule_reset(&sc);assert(uh_schedule_next(&sc,0,0,0)==UH_WAIT);
    assert(uh_schedule_next(&sc,3,3000,0)==UH_AUDIO&&!sc.failed); /* no recorded frames yet */
    assert(!uh_schedule_complete(&sc,UH_AUDIO,3,3200,1));
    uh_schedule_reset(&sc);assert(uh_schedule_next(&sc,0,0,0)==UH_WAIT);
    assert(uh_schedule_next(&sc,1,1000,0)==UH_AUDIO);
    assert(uh_schedule_next(&sc,2,2000,0)==UH_WAIT&&sc.failed==UH_FAULT_DEADLINE);
    assert(uh_schedule_complete(&sc,UH_AUDIO,2,2100,0)<0&&sc.failed==UH_FAULT_DEADLINE);
    uh_schedule_reset(&sc);assert(uh_schedule_next(&sc,0,0,0)==UH_WAIT);
    assert(uh_schedule_next(&sc,0,26000,0)==UH_ERROR&&sc.failed==UH_FAULT_FROZEN);
    puts("USB SOF wrap, audio priority, bulk ownership, deadline and failure PASS");
    puts("USB configuration bounds, UAC1 capture, direct MSC, powered hub enumeration and reset failure PASS");
}
