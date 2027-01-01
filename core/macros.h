/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_MACROS_H
#define STREAMER_MACROS_H
#include "browser.h"
#define CC_MAX 64u
#define CC_ON 1u
#define CC_TOGGLE 2u
#define CC_REVERSE 4u
#define CC_GLOBAL 6u
/* Target IDs are append-only for project portability. */
enum {CT_DRIVE,CT_CHORUS,CT_DELAY,CT_REVERB,CT_CUTOFF,CT_FILTER,CT_RESONANCE,CT_FILTER_MIX,CT_CRUSH,CT_CRUSH_MIX,CT_DOWN,CT_DOWN_MIX,
 CT_DRIVE_MIX,CT_DRIVE_SHAPE,CT_DRIVE_TONE,CT_DELAY_TIME,CT_DELAY_FEEDBACK,CT_DELAY_SYNC,CT_REVERB_SIZE,CT_REVERB_DECAY,CT_REVERB_DAMP,CT_CHORUS_RATE,CT_CHORUS_DEPTH,CT_CHORUS_WIDTH,
 CT_VOLUME,CT_PAN,CT_TRANSPOSE,CT_OFFSET,CT_BPM,CT_EQ_LOW,CT_EQ_MID,CT_EQ_HIGH,CT_EQ_ON,CT_COUNT};
typedef struct {uint8_t cc,ch,track,target,flags,lo,hi;} cc_row;
#define CC_WIRE_SIZE 450u
/* Meter lives in formerly reserved project header bytes, not the CC wire. */
typedef struct {uint8_t bpm,count;cc_row row[CC_MAX];uint8_t meter_beats,meter_unit,quant_strength,swing;} cc_bank;
typedef struct {uint32_t high[2],toggled[2];} cc_runtime;
typedef struct {const char *name;uint8_t max;} cc_spec;
extern const cc_spec cc_specs[CT_COUNT];
void cc_defaults(cc_bank *b);
int cc_valid(const cc_bank *b);
unsigned cc_get(unsigned id,const st_track *t,const fx_eq *eq,const cc_bank *b);
void cc_set(unsigned id,st_track *t,fx_eq *eq,cc_bank *b,unsigned value);
unsigned cc_live_get(unsigned,const pv_track *);
void cc_live_set(unsigned,pv_track *,unsigned);
int cc_match(const cc_row *r,cc_runtime *state,unsigned index,unsigned channel,unsigned cc,unsigned value,unsigned *out);
#endif
