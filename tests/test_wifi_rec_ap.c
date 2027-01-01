/* SPDX-License-Identifier: GPL-3.0-only */
#include "wifi_rec_ap.h"
#include "wifi_rx.h"
#include "vban_tx.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static sw_ap ap;
static sr_capture cap;
static mf_volume vol;
static uint8_t frame[1536],sent[1536],pmk[32],tk[16];
static const uint8_t mac[6]={2,1,2,3,4,5},phone[6]={2,9,8,7,6,5};
static unsigned sent_n,sent_slot,sent_count,keys,clears,entropy;
static int send(void *ctx,const uint8_t *p,unsigned n,unsigned slot){(void)ctx;assert(n<=sizeof sent);memcpy(sent,p,n);sent_n=n;sent_slot=slot;sent_count++;return 0;}
static int key(void *ctx,unsigned slot,const uint8_t *m,const uint8_t *k){(void)ctx;assert(slot<=4);if(slot){assert(slot==1&&!memcmp(m,phone,6));memcpy(tk,k,16);}keys++;return 0;}
static void clear(void *ctx,unsigned slot){(void)ctx;(void)slot;clears++;}
static void rnd(uint8_t *p,uint8_t n){while(n--)*p++=(uint8_t)++entropy;}
static void header(unsigned type,unsigned flags){memset(frame,0,sizeof frame);frame[0]=(uint8_t)type;frame[1]=(uint8_t)flags;memcpy(frame+4,mac,6);memcpy(frame+10,phone,6);memcpy(frame+16,mac,6);}
static void be16(uint8_t *p,unsigned n){p[0]=(uint8_t)(n>>8);p[1]=(uint8_t)n;}
static void be32(uint8_t *p,uint32_t n){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(n>>(24-8*i));}
static unsigned udp(unsigned port,uint32_t src,uint32_t dst,const uint8_t *p,unsigned n){
    header(8,0x41);const uint8_t llc[]={0xaa,0xaa,3,0,0,0,8,0};memcpy(frame+24,llc,8);
    frame[32]=0x45;be16(frame+34,28+n);frame[40]=64;frame[41]=17;
    be32(frame+44,src);be32(frame+48,dst);be16(frame+52,port==67?68:6980);be16(frame+54,port);be16(frame+56,8+n);
    memcpy(frame+60,p,n);return 60+n;
}
static void eapol(unsigned m4,const struct wifi_sta_ptk *ptk,const uint8_t snonce[32],unsigned corrupt){
    header(8,1);const uint8_t llc[]={0xaa,0xaa,3,0,0,0,0x88,0x8e};memcpy(frame+24,llc,8);
    uint8_t *e=frame+32; e[0]=1;e[1]=3;be16(e+2,95);e[4]=2;be16(e+5,m4?0x030a:0x010a);be16(e+7,16);
    memcpy(e+9,sent+32+9,8);if(!m4)memcpy(e+17,snonce,32);
    uint8_t digest[20];wc_hmac_sha1(ptk->kck,16,e,99,digest);memcpy(e+81,digest,16);if(corrupt)e[81]^=1;
    sw_rx(&ap,frame,131,0,m4?26000:25000);
}
static void rx_desc(void){
    uint8_t raw[4096]={0},*f=0;unsigned len=0,wcid=0,dec=0;
    raw[4]=3;raw[6]=30;raw[20]=0x88;
    raw[48]=0x12;raw[49]=0x34;raw[50]=0x56;raw[51]=0x78;
    /* n=48, trailer at 52, decrypted and 2 byte pad */
    be32(raw+52,0x14000);
    assert(!sw_rx_decode(raw,48,&f,&len,&wcid,&dec)&&f==raw+20&&len==30&&wcid==3&&dec);
    assert(f[26]==0x12&&f[27]==0x34&&f[28]==0x56&&f[29]==0x78);
    be32(raw+52,0x14200);assert(sw_rx_decode(raw,48,&f,&len,&wcid,&dec)<0);
    be32(raw+52,0x14100);assert(sw_rx_decode(raw,48,&f,&len,&wcid,&dec)<0);
    be32(raw+52,0);assert(!sw_rx_decode(raw,48,&f,&len,&wcid,&dec)&&!dec);
    assert(sw_rx_decode(raw,0,&f,&len,&wcid,&dec)<0);
    assert(sw_rx_decode(raw,49,&f,&len,&wcid,&dec)<0);
    assert(sw_rx_decode(raw,4092,&f,&len,&wcid,&dec)<0);
    raw[6]=33;assert(sw_rx_decode(raw,48,&f,&len,&wcid,&dec)<0);
}
int main(void){
    rx_desc();
    sw_radio radio={send,key,clear,rnd,0};
    struct wc_pmk_job job;
    wc_pmk_begin(&job,"password",(const uint8_t *)"IEEE",4);
    while(!wc_pmk_step(&job,16,pmk)){}
    /* RFC 3394 section 4.1: the AP-specific AES key-wrap is linked and correct. */
    const uint8_t kek[16]={0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f};
    const uint8_t plain[16]={0x00,0x11,0x22,0x33,0x44,0x55,0x66,0x77,0x88,0x99,0xaa,0xbb,0xcc,0xdd,0xee,0xff};
    const uint8_t wrapped[24]={0x1f,0xa6,0x8b,0x0a,0x81,0x12,0xb4,0x47,0xae,0xf3,0x4b,0xd8,0xfb,0x5a,0x7b,0x82,0x9d,0x3e,0x86,0x23,0x71,0xd2,0xcf,0xe5};
    uint8_t actual[24];
    wc_aes_wrap(kek,plain,sizeof plain,actual);
    assert(!memcmp(wrapped,actual,sizeof actual));
    const uint8_t expected[]={0xf4,0x2c,0x6f,0xc5,0x2d,0xf0,0xeb,0xef,0x9e,0xbb,0x4b,0x90,0xb3,0x8a,0x5f,0x90,0x2e,0x83,0xfe,0x1b,0x13,0x5a,0x70,0xe2,0x3a,0xed,0x76,0x2e,0x97,0x10,0xa1,0x2e};
    assert(!memcmp(pmk,expected,32));
    assert(!sw_start(&ap,&radio,mac,"STREAMER",pmk,0)&&keys==1);
    sw_poll(&ap,0);assert(sent[0]==0x80&&sent_slot==8);
    header(0xb0,0);frame[26]=1;sw_rx(&ap,frame,30,0,1000);assert(sent[0]==0xb0&&sent[28]==0);
    header(0,0);frame[28]=0;frame[29]=8;memcpy(frame+30,"STREAMER",8);
    sw_rx(&ap,frame,38,0,2000);assert(sent[0]==0x10&&ap.pending[0]);
    sw_poll(&ap,22000);assert(sent_slot==8&&sent_n==131&&ap.hs[0].state==WIFI_AP_STATE_WAIT_M2);
    uint8_t snonce[32];memset(snonce,0x55,32);struct wifi_sta_ptk ptk;
    wifi_sta_derive_ptk(pmk,phone,mac,snonce,sent+49,(uint8_t *)&ptk);
    eapol(0,&ptk,snonce,1);assert(ap.hs[0].state==WIFI_AP_STATE_WAIT_M2);
    eapol(0,&ptk,snonce,0);assert(ap.hs[0].state==WIFI_AP_STATE_WAIT_M4&&sent_n==187);
    eapol(1,&ptk,snonce,0);assert(ap.keyed[0]&&keys==2&&!memcmp(tk,ptk.tk,16));
    uint8_t bootp[244]={1,1,6};memcpy(bootp+28,phone,6);memcpy(bootp+236,"\x63\x82\x53\x63",4);bootp[240]=53;bootp[241]=1;bootp[242]=1;bootp[243]=255;
    unsigned n=udp(67,0,0xffffffffu,bootp,sizeof bootp),before=sent_count;
    sw_rx(&ap,frame,n,0,27000);assert(sent_count==before);
    sw_rx(&ap,frame,n-1,1,27000);assert(sent_count==before); /* truncated UDP */
    sw_rx(&ap,frame,n,1,28000);assert(sent_count==before+1&&sent_slot==1&&sent[60+16]==192&&sent[60+19]==2);
    uint8_t request[250];memcpy(request,bootp,243);request[242]=3;
    request[243]=50;request[244]=4;be32(request+245,0xc0a80402);request[249]=255;
    n=udp(67,0,0xffffffffu,request,sizeof request);
    sw_rx(&ap,frame,n,1,28500);
    assert(sent[60+242]==5&&sent[60+19]==2); /* ACK */
    for(unsigned j=60+240;j<sent_n&&sent[j]!=255;){
        assert(sent[j]!=3&&sent[j]!=6);j+=2u+sent[j+1];
    }
    /* Sender uses the actual authenticated DHCP peer and pairwise slot,
       without relying on ARP cache population by unrelated inbound packets. */
    static vb_tx outgoing;vb_tx_init(&outgoing,0);
    int32_t pcm[VB_TX_HALF*2]={0};pcm[0]=0x123400;pcm[1]=-0x123400;
    assert(!vb_tx_push_half(&outgoing,pcm)&&vb_tx_push_half(&outgoing,pcm)==1);
    const uint8_t *vp=vb_tx_peek(&outgoing);unsigned k=0;
    assert(!sw_vban_frame(&ap,0xc0a80403,vp,VB_TX_PACKET,&k));
    assert(!sw_vban_frame(&ap,0xffffffffu,vp,VB_TX_PACKET,&k));
    ap.keyed[0]=0;assert(!sw_vban_frame(&ap,0xc0a80402,vp,VB_TX_PACKET,&k));ap.keyed[0]=1;
    assert(sw_vban_frame(&ap,0xc0a80402,vp,VB_TX_PACKET,&k)==60+VB_TX_PACKET&&k==1);
    assert((ap.tx[1]&0x43u)==0x42u&&!memcmp(ap.tx+4,phone,6)&&!memcmp(ap.tx+10,mac,6));
    assert(!memcmp(ap.tx+44,"\xc0\xa8\x04\x01\xc0\xa8\x04\x02",8)&&ap.tx[54]==(6980>>8)&&ap.tx[55]==(6980&255));
    assert(!memcmp(ap.tx+60,vp,VB_TX_PACKET));
    assert(!vb_tx_consume(&outgoing));
    cap.file.v=&vol;cap.file.size=44;
    assert(!sw_arm(&ap,&cap,44100,100,10000,0,0,0,0,5));
    uint8_t vban[28+512]={0};memcpy(vban,"VBAN",4);vban[4]=16;vban[5]=255;vban[7]=1;memcpy(vban+8,"STREAMER",8);
    for(unsigned i=28;i<sizeof vban;i+=2)vban[i]=17;
    n=udp(6980,0xc0a80402,SW_IP,vban,sizeof vban);
    sw_rx(&ap,frame,n,0,29000);assert(!ap.negotiated);
    sw_rx(&ap,frame,n-1,1,29000);assert(!ap.negotiated);
    frame[38]=0x20;sw_rx(&ap,frame,n,1,29000);assert(!ap.negotiated);frame[38]=0;
    sw_rx(&ap,frame,n,1,30000);assert(ap.negotiated&&cap.accepted==512&&cap.ring[0]==17);
    vban[24]=1;n=udp(6980,0xc0a80402,SW_IP,vban,sizeof vban);
    sw_rx(&ap,frame,n,1,36000);assert(cap.accepted==1024);
    sw_disarm(&ap);sw_rx(&ap,frame,n,1,42000);assert(cap.accepted==1024);
    sw_stop(&ap);assert(!ap.active&&clears>=5);
    puts("WPA2 PMK vector, AP authentication, MIC rejection, key install, DHCP, authenticated VBAN ingress and outbound 44.1 kHz routing, disarm PASS");
}
