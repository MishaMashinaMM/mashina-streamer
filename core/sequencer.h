/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAM_SEQUENCER_H
#define STREAM_SEQUENCER_H
#include <stdint.h>
#define SQ_PATTERNS 8u
#define SQ_SCENE_FIRST SQ_PATTERNS
#define SQ_STORAGE_PATTERNS (SQ_PATTERNS+2u)
#define SQ_SCENE_STOP 255u
#define SQ_TRACKS 6u
#define SQ_STEPS 64u
#define SQ_EVENTS 1024u /* per saved pattern */
#define SQ_POOL_EVENTS (3u*SQ_EVENTS)
#define SQ_BAR 16u
#define SQ_EDGE_MAX 17u /* physical simultaneous voice limit */
#define SQ_WIRE_SIZE (2u+SQ_PATTERNS*SQ_TRACKS+SQ_POOL_EVENTS*6u)
/* 1-based event indices, zero is empty. Fixed shared polyphonic event pool,
 * no per-step chord cap; all unused events available to any pattern. */
typedef struct {uint16_t next;uint8_t note,velocity,duration;} sq_note;
typedef struct {
    uint16_t head[SQ_STORAGE_PATTERNS][SQ_TRACKS][SQ_STEPS];
    sq_note event[SQ_POOL_EVENTS];
    uint16_t free,count,used[SQ_STORAGE_PATTERNS];
    uint8_t length[SQ_STORAGE_PATTERNS][SQ_TRACKS];
} sq_bank;
enum {SQ_OFF,SQ_ON,SQ_PREPARE,SQ_CLEAR_STAGE,SQ_STOP,SQ_CLEAR_TRACK};
typedef void (*sq_emit)(void *,unsigned kind,unsigned track,unsigned note,unsigned velocity);
typedef struct {
    const sq_bank *bank;
    volatile uint8_t running,armed,pattern,queued,prepared;
    volatile uint8_t division,chain,finite;
    volatile uint16_t remaining,queued_limit;
    volatile uint32_t launch_serial;
    volatile uint8_t scene,scene_active,scene_mask,scene_once,scene_queued_once;
    volatile uint8_t scene_slot[SQ_TRACKS],scene_key[SQ_TRACKS];
    uint8_t scene_queued_slot[SQ_TRACKS],scene_queued_key[SQ_TRACKS];
    volatile uint8_t step[SQ_TRACKS];
    uint8_t next[SQ_TRACKS];
    uint8_t release[SQ_TRACKS][128];
    volatile uint32_t dropped;
    uint32_t serial;
    uint8_t skip[SQ_TRACKS][128];
} sq_transport;
void sq_init(sq_bank *);
int sq_put(sq_bank *,unsigned pattern,unsigned track,unsigned step,unsigned note,unsigned velocity,unsigned duration);
int sq_remove(sq_bank *,unsigned pattern,unsigned track,unsigned step,unsigned note);
const sq_note *sq_get(const sq_bank *,unsigned pattern,unsigned track,unsigned step,unsigned note);
/* Find the most recent onset at or before the selected cell, including held bodies. */
const sq_note *sq_cover(const sq_bank *,unsigned pattern,unsigned track,unsigned step,unsigned note,unsigned *start);
int sq_length(sq_bank *,unsigned pattern,unsigned track,unsigned length);
/* All edits and transport operations belong to the audio owner, or
 * foreground with audio IRQ excluded. Clock edge is a sixteenth (0..127).
 * Start/change pattern on global bar boundaries; independent track lengths.
 * Release before retrigger; lookahead does not emit audio or touch USB. */
int sq_encode(const sq_bank *,uint8_t out[SQ_WIRE_SIZE]);
int sq_encode_mask(const sq_bank *,uint8_t out[SQ_WIRE_SIZE],unsigned);
int sq_decode(sq_bank *,const uint8_t in[SQ_WIRE_SIZE]);
int sq_decode_size(sq_bank *,const uint8_t *,unsigned);
typedef struct {uint32_t serial;uint8_t pattern,track,step,active;} sq_capture_note;
typedef struct {sq_capture_note note[2][128];volatile uint32_t dropped;} sq_capture;
/* Quantized overdub: keep original source/track/step through note-off.
 * The just-recorded upcoming hit is monitored live, not fired twice. */
int sq_record_on(sq_bank *,sq_transport *,sq_capture *,unsigned source,unsigned track,unsigned note,unsigned velocity,unsigned next);
void sq_record_off(sq_bank *,const sq_transport *,sq_capture *,unsigned source,unsigned note,unsigned next);
void sq_record_finish(sq_bank *,const sq_transport *,sq_capture *,unsigned next);
void sq_bind(sq_transport *,const sq_bank *);
void sq_start(sq_transport *,unsigned pattern);
void sq_request(sq_transport *,unsigned pattern,unsigned division,unsigned ticks,unsigned chain);
void sq_cancel_queue(sq_transport *);
void sq_stop(sq_transport *,sq_emit,void *);
void sq_tick(sq_transport *,unsigned grid,sq_emit,void *);
int sq_scene_request(sq_transport *,unsigned mask,const uint8_t slots[SQ_TRACKS],const uint8_t keys[SQ_TRACKS],unsigned once,unsigned division);
void sq_scene_tick(sq_transport *,unsigned grid,unsigned edge,sq_emit,void *);
int sq_midi_export(const sq_bank *,unsigned pattern,unsigned bpm,const uint8_t channel[SQ_TRACKS],uint8_t *out,uint32_t cap);
#endif
