/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_SONG_H
#define STREAMER_SONG_H
#include "patterns.h"
#define SG_ROWS 256u
#define SG_BANKS 11u
#define SG_KEYS 16u
#define SG_PHYSICAL 27u
#define SG_ROW_STEPS_MAX 255u
#define SG_WIRE_BASE (12u+SG_BANKS*SG_KEYS*2u+4u)
#define SG_WIRE_MAX (SG_WIRE_BASE+SG_ROWS*20u)
typedef struct {char bank[9],name[9];uint8_t repeat,steps;} sg_row; /* 0 = legacy bar-rounded duration */
typedef struct {
    uint16_t count;
    uint8_t quant,once,channel,base;
    uint16_t key[SG_BANKS][SG_KEYS]; /* 0 unassigned, row+1 otherwise */
    sg_row row[SG_ROWS];
} sg_song;
typedef struct {uint32_t parent,cluster,size;} sg_ref;
/* Split arrays eliminate alignment padding without unaligned word access.
 * MPT wire sizes are bounded well below UINT16_MAX. */
typedef struct {uint32_t parent[SG_ROWS],cluster[SG_ROWS];uint16_t size[SG_ROWS];} sg_index;
static inline sg_ref sg_index_ref(const sg_index *i,unsigned row){return (sg_ref){i->parent[row],i->cluster[row],i->size[row]};}
void sg_init(sg_song *);
int sg_add(sg_song *,const char *bank,const char *filename,unsigned repeats);
int sg_remove(sg_song *,unsigned row);
int sg_repeat_last(sg_song *);
int sg_replace(sg_song *,unsigned row,const char *bank,const char *filename,unsigned steps);
int sg_move(sg_song *,unsigned row,unsigned to);
int sg_assign(sg_song *,unsigned bank,unsigned key,unsigned row);
int sg_key(unsigned physical,unsigned *black,unsigned *idx);
unsigned sg_physical(unsigned black,unsigned idx);
unsigned sg_division(unsigned quant);
unsigned sg_division_meter(unsigned quant,unsigned beats,unsigned unit);
unsigned sg_ticks(const sq_bank *,unsigned pattern,unsigned repeats);
unsigned sg_ticks_meter(const sq_bank *,unsigned pattern,unsigned repeats,unsigned bar);
int sg_encode(const sg_song *,uint8_t *,uint32_t cap);
int sg_decode(sg_song *,const uint8_t *,uint32_t size);
int sg_resolve(mf_volume *,uint32_t pattern_root,const sg_song *,sg_index *);
int sg_save(mf_volume *,uint32_t parent,const char *name,const sg_song *,uint8_t *,int replace,mf_entry *);
int sg_copy_files(mf_volume *,uint32_t source,uint32_t dest);
/* Song points share the existing sparse note allocator, not audio memory.
 * Absolute sixteenths, one point per target/step. 0xff releases the lane. */
#define SG_AUTO_KEYS (SQ_TRACKS*SQ_AUTO_TARGETS)
#define SG_AUTO_MAX_STEP 0x7fffffu
#define SG_AUTO_RELEASE 255u
#define SG_MOTION_MAX (SG_WIRE_MAX+5u*SQ_POOL_EVENTS)
typedef struct {uint16_t head[SG_AUTO_KEYS],count;} sg_motion;
unsigned sg_motion_step(const sq_note *);
const sq_note *sg_motion_get(const sg_motion *,const sq_bank *,unsigned key,unsigned step);
int sg_motion_put(sg_motion *,sq_bank *,unsigned key,unsigned step,unsigned value,unsigned linear);
int sg_motion_put_cursor(sg_motion *,sq_bank *,unsigned key,unsigned step,unsigned value,unsigned linear,uint16_t *cursor);
unsigned sg_motion_clear(sg_motion *,sq_bank *,unsigned first,unsigned last,unsigned step);
int sg_motion_encode(const sg_song *,const sg_motion *,const sq_bank *,uint8_t *,uint32_t);
int sg_motion_decode(sg_song *,sg_motion *,sq_bank *,const uint8_t *,uint32_t);
int sg_motion_save(mf_volume *,uint32_t,const char *,const sg_song *,const sg_motion *,const sq_bank *,uint8_t *,int,mf_entry *);
/* Destination song is staged here; source song and all source files are
 * untouched. Caller holds exclusive FAT writer and commits staged song to
 * RAM only after mf_write_end succeeds. No permanent workspace. */
typedef struct {sg_song song;uint8_t wire[SG_MOTION_MAX];} sg_dup_work;
enum {SG_DUP_EXISTS=-10,SG_DUP_SOURCE=-11,SG_DUP_CLEANUP=-12};
int sg_duplicate(mf_volume *,uint32_t songs,uint32_t patterns,const char *name,
                 const sg_song *,const sg_motion *,const sq_bank *,const sg_index *deep,
                 sg_dup_work *,uint8_t pattern[MP_WIRE_MAX],mf_entry *,
                 void (*yield)(void *),void *);
#endif
