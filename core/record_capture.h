/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_RECORD_CAPTURE_H
#define STREAMER_RECORD_CAPTURE_H
#include "fat32.h"
#include "usb_host.h"
#define SR_RING_BYTES (224u*1024u)
/* Leave 32 KiB for incoming PCM while the first live batch is outstanding. */
#define SR_STREAM_START_BYTES (SR_RING_BYTES-32u*1024u)
#define SR_MAX_CHECKSUMS (MF_SCRATCH_MAX_BYTES/MF_RECORD_BATCH_BYTES)
_Static_assert(SR_RING_BYTES%MF_RECORD_BATCH_BYTES==0,"ring must hold whole recording batches");
enum {SR_FAIL_NONE,SR_FAIL_PACKET,SR_FAIL_CADENCE,SR_FAIL_RING,SR_FAIL_WRITE,SR_FAIL_ALT,SR_FAIL_SET_RATE,SR_FAIL_GET_RATE,SR_FAIL_RATE_MISMATCH,SR_FAIL_EP4,SR_FAIL_AUDIO_CSR,SR_FAIL_AUDIO_TIMEOUT,SR_FAIL_SOF_GAP,SR_FAIL_DEADLINE,SR_FAIL_SOF_FROZEN,SR_FAIL_MSC,SR_FAIL_STOP,SR_FAIL_VERIFY,SR_FAIL_NET_GAP,SR_FAIL_NET_TIMEOUT,SR_FAIL_NET_FORMAT,SR_FAIL_STORAGE_FULL,SR_FAIL_FILE_LIMIT};
typedef struct {
    mf_record file;
    uint32_t in_rate,out_rate,phase,accepted,read,write,used,peak,packets,limit;
    unsigned channels,bytes,gain,pos,failed,full;
    uint32_t pre_bytes,quiet_bytes,last_loud,quiet_run;
    uint16_t trigger_level,silence_level;
    uint8_t started,auto_stopped,trim_end;
    const int16_t *filter;
    int16_t history[48],previous;
    uint8_t ring[SR_RING_BYTES];
} sr_capture;
static inline void sr_capture_fail(sr_capture *s,unsigned reason){if(!s->failed)s->failed=reason;}
const char *sr_capture_failure(unsigned reason);
const char *sr_capture_interruption(unsigned reason);
/* A contiguous real PCM prefix may be finalized after the caller has
   confirmed capture stop and no outstanding/failed storage transaction. */
int sr_capture_can_salvage(const sr_capture *s);
/* file is already opened by the caller; resets conversion and bounded ring,
   not the writer. Gain 0..200 percent, source UAC1 PCM16/24. */
int sr_capture_init(sr_capture *s,const uh_audio *a,uint32_t rate,unsigned gain,uint32_t limit);
/* Transport-independent PCM initialization; USB wrapper preserves its rules. */
int sr_capture_init_pcm(sr_capture *s,uint32_t input_rate,unsigned channels,unsigned bytes,
                        uint32_t rate,unsigned gain,uint32_t limit);
/* Ordered network PCM, up to 256 frames. No USB frame-cadence assumption.
   Caller verifies packet sequence and format before feeding. */
int sr_capture_network(sr_capture *s,const uint8_t *data,unsigned n);
/* 1..19 = -60..-6 dBFS in 3 dB steps, 0 = OFF. */
#define SR_LEVEL_STEPS 19u
unsigned sr_level(unsigned index);
/* Configure immediately after init, before receiving packets. Trim bits:
   1=start (wait for silence level if no trigger), 2=end. Intentional
   pre-roll precedes a triggered start, and counts toward recording limit. */
int sr_capture_configure(sr_capture *s,unsigned trigger,unsigned pre_ms,unsigned auto_ms,unsigned trim,unsigned silence);
uint32_t sr_capture_keep_bytes(const sr_capture *s);
/* One completed USB packet; no storage calls here. */
int sr_capture_packet(sr_capture *s,const uint8_t *data,unsigned n);
/* Drain at most one acknowledged batch (or checked sector); push may occur reentrantly in storage callback
   but ring bytes currently being written are not released until success.
   Final drain of an eligible interrupted prefix requires capture stopped. */
int sr_capture_drain(sr_capture *s,unsigned final);
/* Monotonic handoff; short recordings never write PCM until capture stops. */
int sr_capture_stream_ready(const sr_capture *s);
int sr_capture_drain_live(sr_capture *s);
#endif
