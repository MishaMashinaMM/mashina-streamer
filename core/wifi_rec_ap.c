/* SPDX-License-Identifier: GPL-3.0-only
 * AP orchestration adapted from SUM-1 s1_wifi_fm1.h, MPL-2.0, Henri David.
 * No hardware registers, flash, TCP/RPC, STA, BLE or storage operations. */
#include "wifi_rec_ap.h"
#include <string.h>

/* Exact modulo-32-bit milliseconds without a 64-bit division runtime. */
static uint32_t sw_ms(uint64_t us){
    if(!(us>>32))return (uint32_t)us/1000u;
    uint32_t q=0,r=0;
    for(unsigned i=0;i<64;i++){r=(r<<1)|(unsigned)(us>>63);us<<=1;q<<=1;if(r>=1000u){r-=1000u;q|=1;}}
    return q;
}
static int slot(sw_ap *s,const uint8_t *mac){
    struct wifi_ap_client *c=wifi_ap_find_client(&s->ap,mac);
    return c?(int)(c-s->ap.clients):-1;
}
static void drop(sw_ap *s,unsigned i){
    if(s->capture&&s->negotiated&&s->source_slot==i+1u)sr_capture_fail(s->capture,SR_FAIL_NET_TIMEOUT);
    s->radio.clear(s->radio.ctx,i+1u);
    s->keyed[i]=s->pending[i]=s->tries[i]=0;
    memset(&s->hs[i],0,sizeof s->hs[i]);
    for(unsigned j=0;j<WIFI_AP_DHCP_LEASES;j++)if(s->dhcp.leases[j].used&&
        !memcmp(s->dhcp.leases[j].mac,s->ap.clients[i].mac,6))s->dhcp.leases[j].used=0;
}
static int tx(sw_ap *s,unsigned n,unsigned k){
    return n&&n<=sizeof s->tx?s->radio.tx(s->radio.ctx,s->tx,n,k):-1;
}
static void udp(void *ctx,int64_t us,uint32_t src,uint16_t sport,uint32_t dst,uint16_t dport,const uint8_t *p,uint32_t n){
    (void)sport;sw_ap *s=ctx;
    if(!s->capture||s->capture->failed||s->capture->full||dst!=SW_IP||dport!=VB_PORT||!s->rx_slot)return;
    if(s->negotiated&&s->source_slot!=s->rx_slot)return;
    if(!s->negotiated){
        vb_packet v;
        if(vb_parse(p,n,&v)||memcmp(v.name,"STREAMER",9))return;
        if(sr_capture_init_pcm(s->capture,v.rate,v.channels,2,s->rate,s->gain,s->limit)||
           sr_capture_configure(s->capture,s->threshold,s->pre_ms,s->auto_ms,s->trim,s->silence)||
           vb_receiver_init(&s->receiver,s->capture,"STREAMER")){
            sr_capture_fail(s->capture,SR_FAIL_NET_FORMAT);return;
        }
        s->negotiated=1;s->source_slot=s->rx_slot;
    }
    (void)vb_receiver_push(&s->receiver,src,p,n,sw_ms((uint64_t)us));
}
static uint32_t dhcp(struct wifi_ip *ip,const uint8_t *mac,const uint8_t *p,uint32_t n,uint8_t *out){
    sw_ap *s=ip->ctx;uint8_t reply[WIFI_AP_DHCP_MSG_MAX];
    if(n<240u||memcmp(mac,p+28,6))return 0;
    unsigned size=wifi_ap_dhcp_reply(&s->dhcp,p,n,reply);
    return size?wifi_ip_reply_udp(ip,mac,0xFFFFFFFFu,67,68,reply,size,out):0;
}
int sw_start(sw_ap *s,const sw_radio *r,const uint8_t mac[6],const char *ssid,const uint8_t pmk[32],uint64_t now){
    if(!s||!r||!r->tx||!r->key||!r->clear||!r->random||!mac||(mac[0]&1)||!ssid||!pmk)return -1;
    unsigned n=0;while(n<=32&&ssid[n])n++;if(!n||n>32)return -1;
    memset(s,0,sizeof *s);s->radio=*r;
    wifi_ap_init(&s->ap,mac,pmk,r->random);
    wifi_ap_set_net(&s->ap,(const uint8_t *)ssid,n,SW_CHANNEL);
    static const uint8_t ip[]={192,168,4,1};
    wifi_ap_dhcp_init(&s->dhcp,ip);wifi_ip_ap_init(&s->ip,mac,SW_IP,r->random);
    s->ip.ctx=s;s->ip.protect=1;s->ip.udp_rx=udp;s->ip.udp_srv=dhcp;
    if(wifi_ip_bind(&s->ip,VB_PORT)||r->key(r->ctx,0,mac,s->ap.gtk)){
        r->clear(r->ctx,0);memset(s,0,sizeof *s);return -1;
    }
    s->active=1;s->beacon_at=now;return 0;
}
void sw_disarm(sw_ap *s){s->capture=0;s->receiver.capture=0;s->negotiated=s->source_slot=0;}
void sw_stop(sw_ap *s){
    if(!s||!s->active)return;
    sw_disarm(s);for(unsigned i=0;i<WIFI_AP_CLIENTS;i++)drop(s,i);
    s->radio.clear(s->radio.ctx,0);memset(s,0,sizeof *s);
}
int sw_arm(sw_ap *s,sr_capture *c,unsigned rate,unsigned gain,unsigned limit,unsigned threshold,unsigned pre_ms,unsigned auto_ms,unsigned trim,unsigned silence){
    if(!s||!s->active||s->capture||!c||!c->file.v||c->file.size!=44u)return -1;
    /* Validate settings up front; first actual packet resets source format. */
    if(sr_capture_init_pcm(c,44100,1,2,rate,gain,limit)||
       sr_capture_configure(c,threshold,pre_ms,auto_ms,trim,silence))return -1;
    s->capture=c;s->rate=rate;s->gain=gain;s->limit=limit;s->threshold=threshold;
    s->pre_ms=pre_ms;s->auto_ms=auto_ms;s->trim=trim;s->silence=silence;return 0;
}
static void eapol_tx(sw_ap *s,unsigned i,unsigned m3){
    uint8_t e[WIFI_AP_FRAME_MAX];
    unsigned n=m3?wifi_ap_build_m3(&s->hs[i],e):wifi_ap_build_m1(&s->hs[i],e);
    (void)tx(s,wifi_ap_encap_eapol(&s->ap,s->ap.clients[i].mac,e,n,s->tx),8);
}
void sw_rx(sw_ap *s,const uint8_t *f,unsigned n,unsigned verified,uint64_t us){
    if(!s||!s->active||!f||n<24||n>SW_FRAME_MAX)return;
    uint32_t now=sw_ms((uint64_t)us);
    unsigned sub=f[0]&0xFCu;int i=slot(s,f+10);
    if((f[0]&0x0Cu)==0){
        if((sub==0xB0||sub==0||sub==0xA0||sub==0xC0)&&memcmp(f+4,s->ap.mac,6))return;
        if(i>=0&&(sub==0xB0||sub==0xA0||sub==0xC0))drop(s,(unsigned)i);
        uint32_t len=0;
        if(wifi_ap_rx_mgmt(&s->ap,f,n,us,s->tx,&len)==1&&len){
            unsigned assoc=sub==0&&len>=30&&s->tx[26]==0&&s->tx[27]==0;
            (void)tx(s,len,8);
            if(assoc&&(i=slot(s,f+10))>=0){
                if(s->keyed[i])drop(s,(unsigned)i);
                s->hs[i]=s->ap;wifi_ap_start_client(&s->hs[i],f+10);
                s->pending[i]=1;s->tries[i]=0;s->due[i]=now+20;
            }
        }
        return;
    }
    if(i<0||(f[0]&0x7Cu)!=8||(f[1]&3)!=1||memcmp(f+4,s->ap.mac,6)||
       (f[1]&4)||(f[22]&15))return; /* reject MAC fragmentation */
    uint32_t en=0;const uint8_t *e=wifi_ap_unwrap_eapol(&s->ap,f,n,&en);
    if(e&&!s->keyed[i]&&s->pending[i]){
        struct wifi_ap *h=&s->hs[i];
        if(h->state==WIFI_AP_STATE_WAIT_M2&&!wifi_ap_rx_m2(h,e,en)){
            eapol_tx(s,(unsigned)i,1);s->tries[i]=1;s->due[i]=now+1000;
        }else if(h->state==WIFI_AP_STATE_WAIT_M4&&!wifi_ap_rx_m4(h,e,en)){
            if(!s->radio.key(s->radio.ctx,(unsigned)i+1u,f+10,h->ptk.tk)){
                s->keyed[i]=1;s->pending[i]=0;
            }else drop(s,(unsigned)i);
        }
        return;
    }
    if(!s->keyed[i]||!verified||!wifi_ip_early_filter(&s->ip,f,n))return;
    if(memcmp(f+16,s->ap.mac,6)&&!(f[16]&1u))return;
    s->rx_slot=(unsigned)i+1u;
    uint32_t len=0;
    if(wifi_ip_rx_frame(&s->ip,f,n,(int64_t)us,s->tx,&len)==1&&len)(void)tx(s,len,(unsigned)i+1u);
    s->rx_slot=0;
}
void sw_poll(sw_ap *s,uint64_t us){
    if(!s||!s->active)return;
    uint32_t now=sw_ms((uint64_t)us);
    if(us>=s->beacon_at){(void)tx(s,wifi_ap_build_beacon(&s->ap,us,s->tx),8);s->beacon_at=us+102400u;}
    for(unsigned i=0;i<WIFI_AP_CLIENTS;i++)if(s->pending[i]&&(int32_t)(now-s->due[i])>=0){
        if(++s->tries[i]>4){
            (void)tx(s,wifi_ap_build_deauth(&s->ap,s->ap.clients[i].mac,15,s->tx),8);
            drop(s,i);memset(&s->ap.clients[i],0,sizeof s->ap.clients[i]);
        }else{
            eapol_tx(s,i,s->hs[i].state==WIFI_AP_STATE_WAIT_M4);s->due[i]=now+1000u;
        }
    }
    if(s->capture&&s->negotiated)(void)vb_receiver_poll(&s->receiver,now);
}

unsigned sw_vban_frame(sw_ap *s,uint32_t dst,const uint8_t *packet,unsigned n,unsigned *key_slot){
    if(!s||!s->active||s->capture||!key_slot||(dst&0xffffff00u)!=(SW_IP&0xffffff00u))return 0;
    unsigned host=dst&255u;
    if(host<2u||host>=2u+WIFI_AP_DHCP_LEASES)return 0;
    const struct wifi_ap_dhcp_lease *lease=&s->dhcp.leases[host-2u];
    if(!lease->used)return 0;
    int i=slot(s,lease->mac);
    if(i<0||!s->keyed[i])return 0;
    vb_packet v;
    if(vb_parse(packet,n,&v)||v.rate!=44100||v.channels!=2||v.frames!=VB_MAX_FRAMES||strcmp(v.name,"STREAMER-OUT"))return 0;
    unsigned len=wifi_ip_reply_udp(&s->ip,lease->mac,dst,VB_PORT,VB_PORT,packet,n,s->tx);
    if(!len||len>sizeof s->tx)return 0;
    *key_slot=(unsigned)i+1u;return len;
}
