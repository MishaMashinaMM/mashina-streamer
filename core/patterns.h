/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_PATTERNS_H
#define STREAMER_PATTERNS_H
#include "sequencer.h"
#include "fat32.h"
#define MP_WIRE_MAX (12u+SQ_EVENTS*5u+4u)
#define MP_ROWS 8u
typedef struct {uint32_t parent,total,first,highest;unsigned count,selected,dirs;mf_entry row[MP_ROWS];} mp_list;
int mp_name(const char *base,char out[13]);
int mp_list_scan(mf_volume *,mp_list *,uint32_t parent,unsigned dirs,uint32_t first);
int mp_list_focus(mf_volume *,mp_list *,uint32_t cluster);
int mp_generic(uint32_t highest,char out[9]);
int mp_encode(const sq_bank *,unsigned,uint8_t *,uint32_t);
/* Immutable, validated wire view; valid only while caller owns unchanged bytes.
 * A single CRC/order check also indexes all six contiguous lane ranges. */
typedef struct {const uint8_t *wire;uint16_t first[6],count[6];uint8_t mask;} mp_view;
int mp_inspect(const uint8_t *,uint32_t,mp_view *);
int mp_validate(const uint8_t *,uint32_t);
int mp_lane_decode_view(sq_bank *,unsigned,unsigned,const mp_view *,unsigned);
int mp_decode(sq_bank *,unsigned,const uint8_t *,uint32_t);
int mp_lane_events(const uint8_t *,uint32_t,unsigned);
unsigned mp_lane_count(const sq_bank *,unsigned,unsigned);
void mp_lane_clear(sq_bank *,unsigned,unsigned);
int mp_lane_decode(sq_bank *,unsigned,unsigned,const uint8_t *,uint32_t,unsigned);
int mp_save_lane(mf_volume *,uint32_t,const char *,const sq_bank *,unsigned,unsigned,uint8_t *,mf_entry *);
void mp_clear(sq_bank *,unsigned);
unsigned mp_count(const sq_bank *,unsigned);
int mp_save(mf_volume *,uint32_t,const char *,const sq_bank *,unsigned,uint8_t *,int,mf_entry *);
int mp_copy_banks(mf_volume *,uint32_t source,uint32_t dest);
#endif
