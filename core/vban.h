/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_VBAN_H
#define STREAMER_VBAN_H
#include "record_capture.h"
/* Standard VBAN audio over UDP. Independent wire parser based on the public
   VB-Audio protocol specification; no proprietary SDK or code required. */
#define VB_PORT 6980u
#define VB_HEADER 28u
#define VB_MAX_FRAMES 256u
#define VB_MAX_PCM (VB_MAX_FRAMES*2u*2u)
#define VB_MAX_PACKET (VB_HEADER+VB_MAX_PCM)
#define VB_REORDER 8u
#define VB_GAP_MS 100u
#define VB_IDLE_MS 1500u
typedef struct {
    uint32_t rate,sequence;
    unsigned channels,frames,bytes;
    char name[17];
    const uint8_t *pcm; /* view valid only until the input buffer is reused */
} vb_packet;
/* PCM16 mono/stereo at STREAMER-supported input rates only. */
int vb_parse(const uint8_t *data,unsigned len,vb_packet *p);
typedef struct {
    uint32_t sequence;
    uint16_t bytes;
    uint8_t present;
    uint8_t pcm[VB_MAX_PCM];
} vb_slot;
typedef struct {
    sr_capture *capture;
    uint32_t source_ip,next,last_rx,gap_at;
    unsigned locked,gap,queued;
    uint32_t accepted,duplicates,reordered,ignored,invalid,missing;
    char name[17];
    vb_slot slots[VB_REORDER];
} vb_receiver;
/* Capture file and conversion are initialized by caller before recording.
   Name must be 1..16 printable ASCII bytes (NULL allows first valid stream).
   Lock to IP and stream name, exact negotiated PCM16 input configuration. */
int vb_receiver_init(vb_receiver *r,sr_capture *capture,const char *name);
/* Feed only from foreground transport. No storage/LCD/heap access.
   1 = accepted or queued, 0 = ignored, -1 = interrupted/error.
   A lost packet is never replaced with fabricated PCM. */
int vb_receiver_push(vb_receiver *r,uint32_t source_ip,const uint8_t *data,unsigned len,uint32_t now_ms);
/* Call after draining pending network frames; wrap-safe millisecond timer.
   No timeout before the first valid packet or after the capture is full. */
int vb_receiver_poll(vb_receiver *r,uint32_t now_ms);
#endif
