/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_USB_HOST_H
#define STREAMER_USB_HOST_H
#include <stdint.h>
typedef struct {uint8_t address,mps,configuration,port,iface,in,out;} uh_msc;
typedef struct {
    uint32_t rate;
    uint16_t packet;
    uint8_t address,mps,configuration,port,iface,alt,ep,channels,bytes,frequency_control;
} uh_audio;
typedef struct {uh_msc msc;uh_audio audio;uint8_t hub_address,hub_mps,hub_ports;} uh_devices;
/* Control returns actual transferred bytes or negative on failure. */
typedef int (*uh_control)(void *,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,uint8_t *,unsigned);
typedef void (*uh_wait)(void *,unsigned);
/* For audio activation only, callback may return UH_CTL_STALL for a
   proven terminal EP0 STALL. Generic errors/timeouts stay negative. */
enum {UH_CTL_STALL=-2};
enum {UH_ACT_OK,UH_ACT_ALT,UH_ACT_SET_RATE,UH_ACT_GET_RATE,UH_ACT_RATE_MISMATCH};
unsigned uh_audio_activate(const uh_audio *a,uh_control ctl,void *ctx);
/* Parse a complete configuration descriptor. Preserve address/port/MPS fields. */
int uh_parse_config(const uint8_t *,unsigned,uh_msc *,uh_audio *);
/* Root reset is performed by the caller. Enumerate root or one powered FS hub.
   Scratch is caller-owned, used only while performance is stopped. */
int uh_discover(uh_devices *,uh_control,uh_wait,void *,uint8_t *,unsigned);
/* SOF-aware single-owner transport arbitration. One audio packet per observed
   frame; bulk requests may only start in the remaining bounded frame window.
   No cancellation: an in-flight packet owns the SIE until terminal completion.
   A missed audio frame latches failure and prevents new requests. */
typedef struct {
    uint32_t edge_us,seen_us;
    uint16_t frame,bulk_window_us;
    uint8_t observed,audio_done,owner,failed;
} uh_schedule;
#define UH_BULK_WINDOW_US 500u /* start only during first half of observed SOF */
/* Recording-only pacing; queued PCM is still retained until acknowledged. */
#define UH_RECORD_PRESSURE_BYTES (32u*1024u)
unsigned uh_record_bulk_window(unsigned queued,unsigned last_bulk_us);
unsigned uh_record_write_pause(unsigned queued,unsigned last_bulk_us);
enum {UH_WAIT,UH_AUDIO,UH_BULK,UH_ERROR};
enum {UH_FAULT_NONE,UH_FAULT_GAP,UH_FAULT_DEADLINE,UH_FAULT_FROZEN,UH_FAULT_TERMINAL};
void uh_schedule_reset(uh_schedule *s);
unsigned uh_schedule_next(uh_schedule *s,unsigned frame,uint32_t now_us,unsigned bulk_pending);
int uh_schedule_complete(uh_schedule *s,unsigned owner,unsigned frame,uint32_t now_us,int ok);
#endif
