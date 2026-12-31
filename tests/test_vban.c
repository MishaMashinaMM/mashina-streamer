/* SPDX-License-Identifier: GPL-3.0-only */
#include "vban.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static sr_capture c,reference;
static vb_receiver r;
static uint8_t packet[VB_MAX_PACKET];
static unsigned make(uint32_t seq,unsigned rate_idx,unsigned channels,unsigned frames,int16_t sample,const char *name){
    memset(packet,0,sizeof packet);memcpy(packet,"VBAN",4);
    packet[4]=(uint8_t)rate_idx;packet[5]=(uint8_t)(frames-1);packet[6]=(uint8_t)(channels-1);packet[7]=1;
    memcpy(packet+8,name,strlen(name));
    for(unsigned i=0;i<4;i++)packet[24+i]=(uint8_t)(seq>>(8*i));
    for(unsigned i=0;i<frames*channels;i++){packet[28+2*i]=(uint8_t)sample;packet[29+2*i]=(uint8_t)((uint16_t)sample>>8);}
    return 28+frames*channels*2;
}
static int send(uint32_t ip,uint32_t seq,unsigned idx,unsigned ch,unsigned frames,int16_t v,uint32_t now,const char *name){
    unsigned n=make(seq,idx,ch,frames,v,name);return vb_receiver_push(&r,ip,packet,n,now);
}
static void reset(unsigned in,unsigned ch,unsigned out,const char *name){
    assert(!sr_capture_init_pcm(&c,in,ch,2,out,100,100000));
    assert(!vb_receiver_init(&r,&c,name));
}
static int16_t at(unsigned n){
    uint32_t i=(c.read+2*n)%SR_RING_BYTES;
    return (int16_t)((unsigned)c.ring[i]|(unsigned)c.ring[i+1]<<8);
}
int main(void){
    vb_packet p;
    unsigned n=make(0x12345678,16,2,256,-2345,"1234567890123456");
    assert(n==VB_MAX_PACKET&&!vb_parse(packet,n,&p));
    assert(p.rate==44100&&p.channels==2&&p.frames==256&&p.bytes==1024&&p.sequence==0x12345678&&!strcmp(p.name,"1234567890123456"));
    assert(vb_parse(packet,n-1,&p)<0&&vb_parse(packet,n+1,&p)<0);
    for(unsigned i=0;i<VB_HEADER;i++)assert(vb_parse(packet,i,&p)<0);
    packet[7]=0x11;assert(vb_parse(packet,n,&p)<0);packet[7]=1;
    packet[4]=0x30;assert(vb_parse(packet,n,&p)<0);packet[4]=16;
    packet[6]=2;assert(vb_parse(packet,n,&p)<0);packet[6]=1;
    packet[8]=1;assert(vb_parse(packet,n,&p)<0);
    const unsigned idx[]={3,8,9,14,15,16},rates[]={48000,16000,32000,11025,22050,44100};
    for(unsigned i=0;i<6;i++){n=make(i,idx[i],1,17,12,"S");assert(!vb_parse(packet,n,&p)&&p.rate==rates[i]);}
    reset(44100,1,44100,"STREAMER");
    assert(!vb_receiver_poll(&r,100000)); /* till first packet: wait for input */
    assert(!send(1,0,16,1,256,123,1,"OTHER"));
    assert(!send(1,0,3,1,256,123,2,"STREAMER"));
    assert(send(1,UINT32_MAX-1,16,1,256,100,3,"STREAMER")==1);
    assert(!send(2,UINT32_MAX,16,1,256,777,4,"STREAMER"));
    assert(send(1,0,16,1,256,300,5,"STREAMER")==1); /* delayed earlier packet */
    assert(!send(1,0,16,1,256,333,6,"STREAMER"));
    assert(c.used==512&&r.queued==1);
    assert(send(1,UINT32_MAX,16,1,256,200,7,"STREAMER")==1);
    assert(c.used==1536&&r.next==1&&!r.queued&&r.reordered==1&&r.duplicates==1&&r.ignored==3);
    for(unsigned i=0;i<768;i++)assert(at(i)==(i<256?100:i<512?200:300));
    assert(!send(1,0,16,1,256,111,8,"STREAMER"));
    assert(send(1,1,16,1,19,-1234,9,"STREAMER")==1);
    assert(at(768)==-1234&&c.used==1574);
    /* Format changes, loss and source timeout retain the exact contiguous prefix. */
    assert(send(1,2,3,1,256,44,10,"STREAMER")<0&&c.failed==SR_FAIL_NET_FORMAT&&c.used==1574);
    reset(44100,1,44100,0);
    assert(send(1,10,16,1,256,100,UINT32_MAX-50,"ANY")==1);
    assert(send(1,12,16,1,256,300,UINT32_MAX-20,"ANY")==1);
    assert(!vb_receiver_poll(&r,30));
    assert(vb_receiver_poll(&r,100)<0&&c.failed==SR_FAIL_NET_GAP&&c.used==512&&r.missing==1);
    reset(44100,1,44100,0);
    assert(send(1,100,16,1,256,100,0,"ANY")==1);
    assert(send(1,100+VB_REORDER+2,16,1,256,100,1,"ANY")<0&&c.failed==SR_FAIL_NET_GAP);
    reset(44100,1,44100,0);
    assert(send(1,1,16,1,256,100,0,"ANY")==1);
    assert(!vb_receiver_poll(&r,VB_IDLE_MS-1));
    assert(vb_receiver_poll(&r,VB_IDLE_MS)<0&&c.failed==SR_FAIL_NET_TIMEOUT);
    /* Exact PCM output at all three destination rates, independent of how
       network blocks are packetized. USB's original cadence stays strict. */
    for(unsigned j=0;j<3;j++){
        unsigned out=(unsigned[]){11025,22050,44100}[j];
        reset(48000,2,out,"STREAMER");
        assert(!sr_capture_init_pcm(&reference,48000,2,2,out,100,100000));
        for(unsigned i=0;i<100;i++){
            assert(send(1,i,3,2,240,(int16_t)(100+i),i/5,"STREAMER")==1);
            for(unsigned k=0;k<5;k++)assert(!sr_capture_packet(&reference,packet+VB_HEADER+k*192,192));
        }
        assert(c.accepted==2*(24000*out/48000)&&c.accepted==reference.accepted&&!memcmp(c.ring,reference.ring,c.used));
    }
    reset(44100,1,44100,0);
    assert(!sr_capture_configure(&c,11,10,100,3,5));
    for(unsigned i=0;i<4;i++)assert(send(1,i,16,1,256,0,i,"S")==1);
    assert(!c.started&&c.used==882);
    assert(send(1,4,16,1,256,5000,4,"S")==1&&c.started&&c.accepted==1394);
    for(unsigned i=5;i<30&&!c.full;i++)assert(send(1,i,16,1,256,0,i,"S")==1);
    assert(c.full&&c.auto_stopped&&sr_capture_keep_bytes(&c)==1394);
    assert(!vb_receiver_poll(&r,100000));
    reset(44100,1,44100,0);
    assert(sr_capture_packet(&c,packet+VB_HEADER,512)<0&&c.failed==SR_FAIL_PACKET);
    puts("VBAN parser, source lock, 32-bit sequence wrap, reorder, duplicate/loss/timeout, exact PCM/resampling, trigger/pre-roll/auto-trim PASS");
}
