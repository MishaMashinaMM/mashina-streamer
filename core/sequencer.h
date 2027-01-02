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
#define SQ_MAX_BAR 128u
/* All transport time is in sixteenths; BPM is quarter notes/minute. */
static inline unsigned sq_meter_valid(unsigned beats,unsigned unit){return beats>=1u&&beats<=16u&&(unit==2u||unit==4u||unit==8u||unit==16u);}
static inline unsigned sq_beat_ticks(unsigned unit){return unit==2u?8u:unit==8u?2u:unit==16u?1u:4u;}
static inline unsigned sq_bar_ticks(unsigned beats,unsigned unit){return sq_meter_valid(beats,unit)?beats*sq_beat_ticks(unit):SQ_BAR;}
static inline unsigned sq_round_bar(unsigned steps,unsigned bar){return ((steps+bar-1u)/bar)*bar;}
#define SQ_PHASES 24u /* 96 MIDI PPQN, 24 subdivisions per sixteenth */
#define SQ_AUTO_FIRST 128u
#define SQ_AUTO_TARGETS 26u /* 24 FX controls, track volume and pan */
#define SQ_AUTO_LINEAR 0x80u
#define SQ_AUTO_RELEASE 255u
/* Caller passes a nonzero mask. Portable bounded bit scan (no target-specific
 * runtime helper or table). */
static inline unsigned sq_first_bit(uint32_t x){
    unsigned n=0;if(!(x&65535u)){x>>=16;n+=16;}if(!(x&255u)){x>>=8;n+=8;}
    if(!(x&15u)){x>>=4;n+=4;}if(!(x&3u)){x>>=2;n+=2;}return n+!(x&1u);
}
#define SQ_EDGE_MAX 17u /* physical simultaneous voice limit */
#define SQ_WIRE_SIZE (2u+SQ_PATTERNS*SQ_TRACKS+SQ_POOL_EVENTS*6u)
/* 1-based event indices, zero is empty. Fixed shared polyphonic event pool,
 * no per-step chord cap; all unused events available to any pattern. */
typedef struct {uint16_t next;uint8_t note,velocity,duration,phase;} sq_note;
typedef struct {
    uint16_t head[SQ_STORAGE_PATTERNS][SQ_TRACKS][SQ_STEPS];
    sq_note event[SQ_POOL_EVENTS];
    uint16_t free,count,used[SQ_STORAGE_PATTERNS];
    uint8_t length[SQ_STORAGE_PATTERNS][SQ_TRACKS];
    uint8_t swing; /* 0..12 subdivisions on alternate sixteenths */
} sq_bank;
enum {SQ_OFF,SQ_ON,SQ_PREPARE,SQ_CLEAR_STAGE,SQ_STOP,SQ_CLEAR_TRACK,SQ_MUTE_TRACK,SQ_PREPARE_DELAY,SQ_AUTOMATION,SQ_AUTO_RESET};
typedef void (*sq_emit)(void *,unsigned kind,unsigned track,unsigned note,unsigned velocity);
typedef struct {
    sq_bank *bank;
    volatile uint8_t running,armed,pattern,queued,prepared;
    volatile uint8_t chain,finite,count_in,count_in_wait;
    volatile uint8_t mute_mask,solo_mask;
    volatile uint16_t division;
    volatile uint16_t remaining,queued_limit;
    uint8_t cycle,queued_cycle,cycle_pos,cycle_sound; /* explicit song row; zero = ordinary playback */
    volatile uint32_t launch_serial,launch_time,deadline;
    volatile uint8_t timed,timed_stop,timed_due,timed_prep;
    volatile uint8_t scene,scene_active,scene_mask,scene_once,scene_queued_once;
    volatile uint8_t scene_slot[SQ_TRACKS],scene_key[SQ_TRACKS];
    uint8_t scene_queued_slot[SQ_TRACKS],scene_queued_key[SQ_TRACKS];
    volatile uint8_t step[SQ_TRACKS];
    uint8_t next[SQ_TRACKS];
    uint32_t release_mask[SQ_TRACKS][4];
    uint16_t release[SQ_TRACKS][128]; /* duration in low 7 bits, onset phase above */
    uint16_t replace_tail[SQ_STEPS],replace_count;
    uint8_t replace_track,replace_armed;
    struct {uint8_t track,note,velocity,phase,duration;} delayed[SQ_EDGE_MAX];
    uint8_t delayed_count;
    uint32_t phase_mask,off_phase_mask;
    volatile uint32_t dropped;
    uint32_t serial;
    uint32_t skip[SQ_TRACKS][4];
    uint16_t auto_point[SQ_TRACKS][SQ_AUTO_TARGETS];
    uint8_t auto_age[SQ_TRACKS][SQ_AUTO_TARGETS];
    uint32_t auto_ramps[SQ_TRACKS];
    uint8_t auto_enabled,auto_active;
} sq_transport;
void sq_init(sq_bank *);
static inline unsigned sq_is_auto(unsigned n){return n>=SQ_AUTO_FIRST&&n<SQ_AUTO_FIRST+SQ_AUTO_TARGETS;}
/* Internal automation points cache the next point's value and distance.
 * On disk duration=1 (hold) or 2 (linear), phase=0. */
static inline unsigned sq_wire_duration(const sq_note *a){return sq_is_auto(a->note)?1u+!!(a->duration&SQ_AUTO_LINEAR):a->duration;}
static inline unsigned sq_wire_phase(const sq_note *a){return sq_is_auto(a->note)?0:a->phase;}
int sq_event_valid(unsigned note,unsigned value,unsigned duration,unsigned phase);
void sq_auto_relink(sq_bank *,unsigned pattern,unsigned track);
void sq_auto_enable(sq_transport *,unsigned,sq_emit,void *);
int sq_put(sq_bank *,unsigned pattern,unsigned track,unsigned step,unsigned note,unsigned velocity,unsigned duration);
int sq_remove(sq_bank *,unsigned pattern,unsigned track,unsigned step,unsigned note);
const sq_note *sq_get(const sq_bank *,unsigned pattern,unsigned track,unsigned step,unsigned note);
/* Find the most recent onset at or before the selected cell, including held bodies. */
const sq_note *sq_cover(const sq_bank *,unsigned pattern,unsigned track,unsigned step,unsigned note,unsigned *start);
int sq_length(sq_bank *,unsigned pattern,unsigned track,unsigned length);
/* All edits and transport operations belong to the audio owner, or
 * foreground with audio IRQ excluded. Clock edge is a sixteenth within the shared eight-bar cycle.
 * Start/change pattern on global bar boundaries; independent track lengths.
 * Release before retrigger; lookahead does not emit audio or touch USB. */
int sq_encode(const sq_bank *,uint8_t out[SQ_WIRE_SIZE]);
int sq_encode_mask(const sq_bank *,uint8_t out[SQ_WIRE_SIZE],unsigned);
int sq_decode(sq_bank *,const uint8_t in[SQ_WIRE_SIZE]);
int sq_decode_size(sq_bank *,const uint8_t *,unsigned);
typedef struct {uint32_t serial;uint8_t pattern,track,step,active;} sq_capture_note;
/* Keep the full serial and both 128-key sources; pack only bounded metadata. */
typedef struct {uint32_t serial[2][128];uint16_t meta[2][128];volatile uint32_t dropped;} sq_capture;
static inline sq_capture_note sq_capture_get(const sq_capture *r,unsigned src,unsigned note){
    unsigned m=r->meta[src][note];
    return (sq_capture_note){r->serial[src][note],(uint8_t)(m&15u),(uint8_t)((m>>4)&7u),(uint8_t)((m>>7)&63u),(uint8_t)((m>>13)&1u)};
}
static inline unsigned sq_capture_active(const sq_capture *r,unsigned src,unsigned note){return (r->meta[src][note]>>13)&1u;}
/* Quantized overdub: keep original source/track/step through note-off.
 * The just-recorded upcoming hit is monitored live, not fired twice. */
int sq_record_on(sq_bank *,sq_transport *,sq_capture *,unsigned source,unsigned track,unsigned note,unsigned velocity,unsigned next);
void sq_record_off(sq_bank *,const sq_transport *,sq_capture *,unsigned source,unsigned note,unsigned next);
void sq_record_finish(sq_bank *,const sq_transport *,sq_capture *,unsigned next);
void sq_bind(sq_transport *,sq_bank *);
int sq_prepare_replace(sq_transport *,unsigned pattern,unsigned track);
unsigned sq_next_phase(const sq_transport *);
void sq_phase(sq_transport *,unsigned,sq_emit,void *);
unsigned sq_quant_phase(unsigned phase,unsigned strength,unsigned *next);
int sq_put_timed(sq_bank *,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned);
int sq_record_on_timed(sq_bank *,sq_transport *,sq_capture *,unsigned,unsigned,unsigned,unsigned,unsigned,unsigned);
void sq_start(sq_transport *,unsigned pattern);
/* Timed requests use the unwrapped 96-PPQN audio clock.
 * Set only after a successful ordinary division=0 request. */
void sq_timed(sq_transport *,uint32_t deadline,unsigned stop);
unsigned sq_first_note(const sq_bank *,unsigned pattern,unsigned track,unsigned fallback);
/* Wait for the next downbeat, then count 0/1/2 complete bars before launch. */
void sq_start_counted(sq_transport *,unsigned pattern,unsigned bar,unsigned bars);
void sq_request(sq_transport *,unsigned pattern,unsigned division,unsigned ticks,unsigned chain);
void sq_request_cycle(sq_transport *,unsigned pattern,unsigned division,unsigned steps,unsigned repeats,unsigned chain);
/* Reserved RAM-only lane sets, assembled in foreground by SONG matrix. */
int sq_request_staged_cycle(sq_transport *,unsigned pattern,unsigned division,unsigned steps,unsigned repeats,unsigned chain);
void sq_cancel_queue(sq_transport *);
void sq_stop(sq_transport *,sq_emit,void *);
void sq_mixer(sq_transport *,unsigned mute,unsigned solo,sq_emit,void *);
void sq_tick(sq_transport *,unsigned grid,sq_emit,void *);
int sq_scene_request(sq_transport *,unsigned mask,const uint8_t slots[SQ_TRACKS],const uint8_t keys[SQ_TRACKS],unsigned once,unsigned division);
void sq_scene_tick(sq_transport *,unsigned grid,unsigned edge,sq_emit,void *);
int sq_midi_export(const sq_bank *,unsigned pattern,unsigned bpm,const uint8_t channel[SQ_TRACKS],uint8_t *out,uint32_t cap);
int sq_midi_export_meter(const sq_bank *,unsigned pattern,unsigned bpm,unsigned beats,unsigned unit,const uint8_t channel[SQ_TRACKS],uint8_t *out,uint32_t cap);
#endif
