/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAM_SEQ_EDIT_H
#define STREAM_SEQ_EDIT_H
#include "patterns.h"
#define SQE_HISTORY 5u
enum {SQE_NOTE,SQE_STEP,SQE_RANGE,SQE_TRACK,SQE_SCOPES};
enum {SQE_TRANSPOSE,SQE_VELOCITY,SQE_RANDOMIZE,SQE_DELETE};
typedef struct {uint8_t track,first,last,note,scope;} sqe_selection;
typedef struct {uint8_t step,note,velocity,duration,phase;} sqe_clip_note;
/* Caller leases the idle CHOP workspace, never the audio arena. Snapshots
 * and clipboard are RAM-only and never serialize to disk or enter an ISR. */
typedef struct {
    uint8_t history[SQE_HISTORY][MP_WIRE_MAX],scratch[MP_WIRE_MAX];
    sqe_clip_note clip[SQ_EVENTS];
    uint16_t sizes[SQE_HISTORY],scratch_size,clip_count;
    uint8_t first,count,pos,pattern,clip_length,clip_track,clip_valid;
    uint32_t random;
} sqe_work;
void sqe_init(sqe_work *);
void sqe_forget(sqe_work *);
int sqe_begin(sqe_work *,const sq_bank *,unsigned pattern);
void sqe_commit(sqe_work *);
int sqe_undo(sqe_work *,sq_bank *,unsigned pattern,unsigned redo);
int sqe_copy(sqe_work *,const sq_bank *,unsigned pattern,sqe_selection);
int sqe_paste(sqe_work *,sq_bank *,unsigned pattern,unsigned track,unsigned step);
int sqe_transform(sqe_work *,sq_bank *,unsigned pattern,sqe_selection,unsigned action,int value);
int sqe_duplicate(sqe_work *,sq_bank *,unsigned src,unsigned dest);
#endif
