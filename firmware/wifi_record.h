/* SPDX-License-Identifier: GPL-3.0-only
 * Foreground-only direct Wi-Fi recording. No flash/provisioning writes.
 * RF and WLC startup based on Felucca BSP and SUM-1, see UPSTREAM.md. */
#include "wifi_rec_ap.h"
#include "wifi_rx.h"
#include "wifi/wifi_crypto.h"
#define FM1_RF_WIFI_IQ 1
#include "fm1_radio.h"
#include "fm1_wifi.h"
#include "fm1_wifi_wlc.h"
static sw_ap wifi_ap_state __attribute__((section(".pool"),aligned(4)));
static uint32_t wifi_rx_dma[1024] __attribute__((aligned(4)));
static uint32_t wifi_tx_dma[392] __attribute__((aligned(4)));
static uint32_t wifi_bb[377] __attribute__((aligned(4)));
static unsigned record_source,wifi_initialized,wifi_identity_ready,wifi_fault,wifi_clients;
static int wifi_load_identity(void);
static uint8_t wifi_mac[6],wifi_pmk[32];
static char wifi_ssid[14]="STREAMER-0000",wifi_pass[17];
static uint32_t wifi_time_tick,wifi_time_rem;
static uint64_t wifi_time_us;
static uint64_t wifi_now(void){
    uint32_t t=fm1_ticks(),d=t-wifi_time_tick;
    wifi_time_tick=t;
    wifi_time_us+=d/FM1_TICKS_PER_US;
    wifi_time_rem+=d%FM1_TICKS_PER_US;
    if(wifi_time_rem>=FM1_TICKS_PER_US){wifi_time_rem-=FM1_TICKS_PER_US;wifi_time_us++;}
    return wifi_time_us;
}
static void wifi_random(uint8_t *p,uint8_t n){
    while(n){uint32_t v=fm1_ble_rng32();for(unsigned i=0;i<4&&n;i++,n--)*p++=(uint8_t)(v>>(8*i));}
}
static void wifi_fail(void){
    wifi_fault=1;
    if(wifi_ap_state.capture)sr_capture_fail(wifi_ap_state.capture,SR_FAIL_NET_TIMEOUT);
    fm1_wifi_mac_wr(0x1004,fm1_wifi_mac_rd(0x1004)&~12u);
    fm1_wifi_wr(FM1_WL_EN,fm1_wifi_rd(FM1_WL_EN)&~FM1_WL_EN_WIFI);
}
static int wifi_tx(void *ctx,const uint8_t *f,unsigned n,unsigned slot){
    (void)ctx;
    if(wifi_fault||n>SW_FRAME_MAX||n<24)return -1;
    if(wifi_out_active())return wifi_out_control(f,n,slot);
    fm1_wifi_tx_prepare(wifi_tx_dma,n,slot,!(f[4]&1));
    memcpy((uint8_t *)wifi_tx_dma+24,f,n);
    if(fm1_wifi_tx(wifi_tx_dma)){wifi_fail();return -1;}
    return 0;
}
static void wifi_clear(void *ctx,unsigned slot){
    (void)ctx;if(wifi_fault)return;
    if(!slot){fm1_wifi_mac_wr(FM1_WIFI_SKEY_MODE,0);fm1_wifi_key_wr(FM1_WIFI_SKEY(1),0);return;}
    fm1_wifi_mac_wr(FM1_WIFI_WCID_ATTR(slot),0);
    fm1_wifi_mac_wr(FM1_WIFI_IVEIV(slot),0);fm1_wifi_mac_wr(FM1_WIFI_IVEIV(slot)+4,0);
    fm1_wifi_key_wr(FM1_WIFI_PKEY(slot),0);
    fm1_wifi_mac_wr(FM1_WIFI_WCID_ADDR(slot),0);fm1_wifi_mac_wr(FM1_WIFI_WCID_ADDR(slot)+4,0);
}
static int wifi_key(void *ctx,unsigned slot,const uint8_t mac[6],const uint8_t key[16]){
    (void)ctx;if(wifi_fault)return -1;
    if(!slot){fm1_wifi_key_wr(FM1_WIFI_SKEY(1),key);fm1_wifi_mac_wr(FM1_WIFI_SKEY_MODE,FM1_WIFI_CIPHER_CCMP<<4);return 0;}
    fm1_wifi_addr_wr(FM1_WIFI_WCID_ADDR(slot),mac,0);
    fm1_wifi_key_wr(FM1_WIFI_PKEY(slot),key);
    fm1_wifi_mac_wr(FM1_WIFI_IVEIV(slot),0x20000001u);fm1_wifi_mac_wr(FM1_WIFI_IVEIV(slot)+4,0);
    fm1_wifi_mac_wr(FM1_WIFI_WCID_ATTR(slot),(FM1_WIFI_CIPHER_CCMP<<1)|1u);return 0;
}
static int wifi_dma_valid(const void *p,unsigned n){
    uintptr_t a=(uintptr_t)p;return a>=0x01c08000u&&a<0x01c20000u&&n<=0x01c20000u-a&&!(a&3u);
}
static int wifi_start(void){
    if(wifi_ap_state.active&&!wifi_fault)return 0;
    if(wifi_fault)return -1;
    if(!wifi_dma_valid(wifi_rx_dma,sizeof wifi_rx_dma)||!wifi_dma_valid(wifi_tx_dma,sizeof wifi_tx_dma)||!wifi_dma_valid(wifi_bb,sizeof wifi_bb)||!wifi_dma_valid(fm1_ble_pll_tbl,sizeof fm1_ble_pll_tbl))return -1;
    if(!wifi_initialized){
        static const uint8_t x106[16]={0x0b,0x0b},x107[16]={1,7,4,7,11,1,7},x108[128]={0},x187[256]={0};
        fm1_wdt_feed();fm1_ble_crumb_boot();fm1_rf_cal_on=1;fm1_ble_rf_init(x106,x107,x108,x187);fm1_wdt_feed();
        if(!fm1_ble_rf_stat.ran||fm1_ble_rf_stat.bad_op||!fm1_ble_rf_stat.burst){wifi_fault=1;return -1;}
        fm1_ble_bb_init((uint32_t)(uintptr_t)wifi_bb,sizeof wifi_bb);
        wifi_initialized=1;wifi_time_tick=fm1_ticks();
    }
    if(!wifi_identity_ready){
        if(wifi_load_identity())return -1;
        static const char hex[]="0123456789ABCDEF";
        for(unsigned i=0;i<4;i++)wifi_ssid[9+i]=hex[(wifi_mac[4+i/2]>>(4*(1-i%2)))&15];
        struct wc_pmk_job job;
        wc_pmk_begin(&job,wifi_pass,(const uint8_t *)wifi_ssid,13);
        while(!wc_pmk_step(&job,16,wifi_pmk))fm1_wdt_feed();
        wifi_identity_ready=1;
    }
    wifi_time_tick=fm1_ticks();
    fm1_wifi_up(fm1_wlc_hi,fm1_wlc_c,FM1_WLC_N);fm1_wifi_fallback_sdk();
    if(!fm1_wifi_is_up()){wifi_fail();return -1;}
    fm1_wifi_addr_wr(FM1_WIFI_ADDR_OWN,wifi_mac,0x00ff0000u);fm1_wifi_addr_wr(FM1_WIFI_ADDR_BSSID,wifi_mac,0);
    fm1_wifi_set_channel(SW_CHANNEL);fm1_wifi_mac_wr(FM1_WIFI_RX_FILTER,FM1_WIFI_RX_FILTER_STA&~(1u<<13));
    for(unsigned i=0;i<=4;i++)wifi_clear(0,i);
    wifi_clear(0,8);
    sw_radio radio={wifi_tx,wifi_key,wifi_clear,wifi_random,0};
    if(sw_start(&wifi_ap_state,&radio,wifi_mac,wifi_ssid,wifi_pmk,wifi_now())){wifi_fail();return -1;}
    fm1_wifi_mac_wr(0x1004,fm1_wifi_mac_rd(0x1004)|12u);
    /* Consume residual packets from a previous AP before accepting traffic. */
    for(unsigned i=0;i<16;i++){int32_t n=fm1_wifi_rx(wifi_rx_dma,FM1_WIFI_RX_MAX);if(n<0){wifi_fail();return -1;}if(!n)break;}
    return 0;
}
static void wifi_stop(void){
    if(!wifi_ap_state.active)return;
    sw_stop(&wifi_ap_state);wifi_clients=0;
    if(wifi_fault)return;
    fm1_wifi_mac_wr(0x1004,fm1_wifi_mac_rd(0x1004)&~12u);
    if(!wifi_fault)fm1_wifi_wr(FM1_WL_EN,fm1_wifi_rd(FM1_WL_EN)&~FM1_WL_EN_WIFI);
}
static void wifi_service(unsigned budget){
    if(!wifi_ap_state.active||wifi_fault)return;
    while(budget--){
        int32_t n=fm1_wifi_rx(wifi_rx_dma,FM1_WIFI_RX_MAX);
        if(n<0){wifi_fail();return;}if(!n)break;
        uint8_t *f;unsigned len,wcid,dec;
        if(sw_rx_decode((uint8_t *)wifi_rx_dma,(unsigned)n,&f,&len,&wcid,&dec))continue;
        unsigned verified=dec&&(f[1]&0x40u)&&wcid>=1&&wcid<=WIFI_AP_CLIENTS&&wifi_ap_state.keyed[wcid-1]&&!memcmp(f+10,wifi_ap_state.ap.clients[wcid-1].mac,6);
        sw_rx(&wifi_ap_state,f,len,verified,wifi_now());if(wifi_fault)return;
    }
    sw_poll(&wifi_ap_state,wifi_now());
    unsigned clients=0;for(unsigned i=0;i<WIFI_AP_CLIENTS;i++)clients+=!!wifi_ap_state.keyed[i];
    if(clients!=wifi_clients){wifi_clients=clients;dirty=1;}
}
/* USB transaction continues to terminal completion even if Wi-Fi fails. */
static void wifi_record_yield(void){if(!wifi_out_active()&&record_source&&(record_active||(buffering&&!wifi_ap_state.capture)))wifi_service(2);}
