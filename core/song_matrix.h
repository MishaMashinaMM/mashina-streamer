/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_SONG_MATRIX_H
#define STREAMER_SONG_MATRIX_H
#include "song.h"

/* Shared SONG/LIVE model. Caller owns rows and bindings; no static RAM,
 * audio-arena allocation, USB work, or transport side effects here. */
#define SM_LIVE_ROWS 16u
#define SM_ROW_TARGET 0u
#define SM_ALL_TRACKS ((1u<<SQ_TRACKS)-1u)
#define SM_INACTIVE 255u
#define SM_ROW_WIRE_MAX (4u+SQ_TRACKS*20u)
#define SM_BIND_WIRE_SIZE 7u
enum { SM_OK=0, SM_INVALID=-1, SM_CONFLICT=-2, SM_FULL=-3 };
enum { SM_REPLACE=0, SM_LAYER=1 };
enum { SM_LAUNCH=0, SM_STOP=1, SM_TOGGLE=2, SM_STOP_TRACK=3, SM_STOP_ALL=4 };
enum { SM_LOCAL=0, SM_CC=1 };

typedef struct {
    char bank[9],name[9];
    uint8_t mask; /* active source lanes: notes and automation */
} sm_ref;
typedef struct {
    sm_ref cell[SQ_TRACKS]; /* multi: only cell[0] holds the full source */
    uint8_t repeat,steps,layer,once; /* once: bits for ROW, T1..T6 */
} sm_row;
typedef struct {
    uint8_t row,target,action,kind,a,b,c; /* local bank/key or MIDI channel/CC/value */
} sm_binding;
typedef struct {
    sm_row *row;
    sm_binding *binding;
    unsigned count,capacity,bindings,binding_capacity;
} sm_song;
typedef struct {
    uint8_t origin[SQ_TRACKS]; /* source row of each sounding lane */
} sm_active;
typedef struct {
    uint8_t launch,stop,once,row; /* masks; stage all launches before committing */
} sm_plan;

void sm_row_init(sm_row *,unsigned steps);
int sm_ref_from_pattern(sm_ref *,const char *bank,const char *name,const uint8_t *,uint32_t);
int sm_row_valid(const sm_row *);
int sm_assign(sm_row *,unsigned target,const sm_ref *,int confirm);
int sm_is_multi(const sm_row *);
const sm_ref *sm_source(const sm_row *,unsigned dest,unsigned *lane);
int sm_insert(sm_song *,unsigned at,int duplicate);
int sm_delete(sm_song *,unsigned at);
int sm_move(sm_song *,unsigned from,unsigned to);
/* One mapping per action/target/input type; learning an occupied trigger
 * never steals it unless explicitly confirmed. */
int sm_learn(sm_song *,const sm_binding *,int replace);
int sm_forget(sm_song *,unsigned index);
const sm_binding *sm_lookup(const sm_song *,unsigned kind,unsigned a,unsigned b,unsigned c);
void sm_active_init(sm_active *);
int sm_make_plan(const sm_song *,const sm_active *,unsigned row,unsigned target,unsigned action,sm_plan *);
void sm_commit(sm_active *,const sm_plan *);
void sm_finished(sm_active *,unsigned track,unsigned origin);
/* Bridge to the existing independent-lane sequencer. Snapshot and request
 * under the same foreground IRQ exclusion already used by scene transport.
 * Caller stages every launch lane in its inactive cache slot first. */
void sm_active_from_transport(sm_active *,const sq_transport *);
int sm_queue_plan(sq_transport *,const sm_plan *,const uint8_t slots[SQ_TRACKS],unsigned division);
/* Foreground-only linear row stage. Two existing reserved lane sets are
 * ping-ponged; never expose an incomplete row to the sample clock. */
typedef struct {uint8_t slot,wanted,ready,valid;} sm_stage;
int sm_stage_begin(sm_stage *,sq_bank *,const sq_transport *,const sm_row *,unsigned slot);
int sm_stage_feed(sm_stage *,sq_bank *,const sq_transport *,const sm_row *,unsigned dest,const uint8_t *,unsigned len);
int sm_stage_feed_view(sm_stage *,sq_bank *,const sq_transport *,const sm_row *,unsigned dest,const mp_view *);
unsigned sm_stage_source_targets(const sm_stage *,const sm_row *,unsigned dest);
int sm_stage_queue(sm_stage *,sq_transport *,const sm_row *,unsigned division,unsigned chain);
void sm_stage_discard(sm_stage *,sq_bank *,const sq_transport *);
/* Variable-sized, endian-independent wire components for the unified song
 * serializer. Outer MSG transaction will own file CRC and automation. */
int sm_row_encode(const sm_row *,uint8_t *,unsigned cap);
int sm_row_decode(sm_row *,const uint8_t *,unsigned len);
int sm_binding_encode(const sm_binding *,uint8_t *,unsigned cap);
int sm_binding_decode(sm_binding *,const uint8_t *,unsigned len);
#endif
