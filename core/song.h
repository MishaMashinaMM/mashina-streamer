/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_SONG_H
#define STREAMER_SONG_H
#include "patterns.h"
#define SG_ROWS 256u
#define SG_BANKS 11u
#define SG_KEYS 16u
#define SG_PHYSICAL 27u
#define SG_WIRE_MAX (12u+SG_BANKS*SG_KEYS*2u+SG_ROWS*19u+4u)
typedef struct {char bank[9],name[9];uint8_t repeat;} sg_row;
typedef struct {
    uint16_t count;
    uint8_t quant,once,channel,base;
    uint16_t key[SG_BANKS][SG_KEYS]; /* 0 unassigned, row+1 otherwise */
    sg_row row[SG_ROWS];
} sg_song;
typedef struct {uint32_t parent,cluster,size;} sg_ref;
void sg_init(sg_song *);
int sg_add(sg_song *,const char *bank,const char *filename,unsigned repeats);
int sg_remove(sg_song *,unsigned row);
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
int sg_resolve(mf_volume *,uint32_t pattern_root,const sg_song *,sg_ref *);
int sg_save(mf_volume *,uint32_t parent,const char *name,const sg_song *,uint8_t *,int replace,mf_entry *);
int sg_copy_files(mf_volume *,uint32_t source,uint32_t dest);
#endif
