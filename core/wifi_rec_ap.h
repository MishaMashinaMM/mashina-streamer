/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAM_WIFI_REC_AP_H
#define STREAM_WIFI_REC_AP_H
#include "vban.h"
#include "wifi/wifi_ap.h"
#include "wifi/wifi_ap_dhcp.h"
#include "wifi/wifi_ip.h"
#define SW_IP 0xC0A80401u
#define SW_CHANNEL 6u
#define SW_FRAME_MAX 1536u
/* Radio adapter owns DMA and verifies CCMP integrity/replay. Slot 0 = group,
   1..4 pairwise, 8 = clear management/EAPOL. Calls are synchronous foreground,
   no callback may reenter sw_rx or sw_poll. */
typedef struct {
    int (*tx)(void *,const uint8_t *,unsigned,unsigned slot);
    int (*key)(void *,unsigned slot,const uint8_t mac[6],const uint8_t key[16]);
    void (*clear)(void *,unsigned slot);
    void (*random)(uint8_t *,uint8_t);
    void *ctx;
} sw_radio;
typedef struct {
    struct wifi_ap ap,hs[WIFI_AP_CLIENTS];
    struct wifi_ap_dhcp dhcp;
    struct wifi_ip ip;
    sw_radio radio;
    vb_receiver receiver;
    sr_capture *capture;
    uint64_t beacon_at;
    uint32_t due[WIFI_AP_CLIENTS];
    uint8_t keyed[WIFI_AP_CLIENTS],tries[WIFI_AP_CLIENTS],pending[WIFI_AP_CLIENTS];
    unsigned active,rx_slot,source_slot,negotiated;
    unsigned rate,gain,limit,threshold,pre_ms,auto_ms,trim,silence;
    uint8_t tx[SW_FRAME_MAX];
} sw_ap;
int sw_start(sw_ap *s,const sw_radio *radio,const uint8_t mac[6],const char *ssid,const uint8_t pmk[32],uint64_t now_us);
void sw_stop(sw_ap *s);
/* Arm only after reserving the WAV. First matching datagram initializes
   conversion. No data written before caller drains the existing writer. */
int sw_arm(sw_ap *s,sr_capture *capture,unsigned rate,unsigned gain,unsigned limit,unsigned threshold,unsigned pre_ms,unsigned auto_ms,unsigned trim,unsigned silence);
void sw_disarm(sw_ap *s);
/* Frame excludes RXWI/FCS/CCMP overhead. verified means authenticated by
   hardware with the corresponding pairwise key, not just Protected bit. */
void sw_rx(sw_ap *s,const uint8_t *frame,unsigned len,unsigned verified,uint64_t now_us);
void sw_poll(sw_ap *s,uint64_t now_us);
/* Build authenticated, fixed-quality VBAN unicast for a selected DHCP client.
   Returns plaintext MPDU length and pairwise hardware key slot. Does not send,
   block, use USB or change radio settings; caller copies before AP reuse. */
unsigned sw_vban_frame(sw_ap *,uint32_t dst_ip,const uint8_t *packet,unsigned len,unsigned *key_slot);
#endif
