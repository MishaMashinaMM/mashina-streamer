/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_RECORD_CAPTURE_H
#define STREAMER_RECORD_CAPTURE_H
#include "fat32.h"
#include "usb_host.h"
#define SR_RING_BYTES 57344u
#define SR_MAX_SECONDS 120u
typedef struct {
    mf_record file;
    uint32_t in_rate,out_rate,phase,accepted,read,write,used,peak,packets,limit;
    unsigned channels,bytes,gain,pos,failed,full;
    const int16_t *filter;
    int16_t history[48],previous;
    uint8_t ring[SR_RING_BYTES];
} sr_capture;
/* file is already opened by the caller; resets conversion and bounded ring,
   not the writer. Gain 0..200 percent, source UAC1 PCM16/24. */
int sr_capture_init(sr_capture *s,const uh_audio *a,uint32_t rate,unsigned gain,uint32_t limit);
/* One completed USB packet; no storage calls here. */
int sr_capture_packet(sr_capture *s,const uint8_t *data,unsigned n);
/* Drain at most one sector; push may occur reentrantly in storage callback
   but ring bytes currently being written are not released until success. */
int sr_capture_drain(sr_capture *s,unsigned final);
#endif
