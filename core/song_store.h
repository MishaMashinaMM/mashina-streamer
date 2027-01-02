/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_SONG_STORE_H
#define STREAMER_SONG_STORE_H
#include "song_matrix.h"

/* Packed, caller-owned working document. Rows contain 16-bit references to
 * a deduplicated portable name dictionary, not FAT addresses. An empty row
 * costs five bytes, a full row seventeen. Capacity is a byte budget, not a
 * separate artificial limit on unique patterns or trigger count. */
#define SM_DB_ROW_MAX 17u
#define SM_DB_REF_SIZE 19u
#define SM_DOC_HEADER 20u
#define SM_DOC_MOTION_SIZE 5u
typedef struct {
    uint8_t *data;
    unsigned capacity,rows,row_bytes,refs,bindings;
    uint8_t quant,index_reserve; /* reserve packed physical index bytes per reference */
} sm_db;
enum { SM_DB_SET, SM_DB_INSERT, SM_DB_DUP, SM_DB_DELETE, SM_DB_MOVE };
void sm_db_init(sm_db *,uint8_t *,unsigned capacity);
unsigned sm_db_size(const sm_db *);
int sm_db_row(const sm_db *,unsigned,sm_row *);
/* Sequential cursor for unchanged documents (seek once, walk rows). */
int sm_db_row_offset(const sm_db *,unsigned row,unsigned *offset);
int sm_db_next_row(const sm_db *,unsigned *offset,sm_row *);
int sm_db_binding(const sm_db *,unsigned,sm_binding *);
int sm_db_ref(const sm_db *,unsigned,sm_ref *);
int sm_db_add(sm_db *,const sm_row *);
int sm_db_settings(sm_db *,unsigned row,unsigned repeat,unsigned steps,unsigned layer,unsigned once);
/* Scratch must not overlap live data; successful edit replaces the document.
 * No input mutation on invalid data or exhausted storage. */
int sm_db_edit(sm_db *,uint8_t *scratch,unsigned cap,unsigned op,unsigned at,unsigned to,const sm_row *);
int sm_db_learn(sm_db *,const sm_binding *,int replace);
int sm_db_forget(sm_db *,unsigned index);
int sm_db_lookup(const sm_db *,unsigned kind,unsigned a,unsigned b,unsigned c,sm_binding *);
#define SM_INDEX_REF_SIZE 10u
int sm_db_resolve(mf_volume *,uint32_t pattern_root,const sm_db *,uint8_t *index,unsigned cap);
int sm_db_index_ref(const sm_db *,const uint8_t *index,unsigned cap,unsigned ref,sg_ref *);
int sm_db_cell_id(const sm_db *,unsigned row,unsigned dest,unsigned *id,unsigned *source_lane);
int sm_db_plan(const sm_db *,const sm_active *,unsigned row,unsigned target,unsigned action,sm_plan *);
/* One CRC-protected MSG4 contains rows, dictionary, triggers and song motion.
 * Decode validates the entire file and sparse allocator capacity before
 * replacing live state. Scratch input must not alias the live store. */
int sm_doc_encode(const sm_db *,const sg_motion *,const sq_bank *,uint8_t *,unsigned cap);
int sm_doc_decode(sm_db *,sg_motion *,sq_bank *,const uint8_t *,unsigned len);
int sm_doc_save(mf_volume *,uint32_t parent,const char *name,const sm_db *,const sg_motion *,const sq_bank *,uint8_t *scratch,unsigned cap,int replace,mf_entry *);
/* Caller provides all idle workspace. New bank created only after every
 * dependency is verified, new song published last. */
int sm_doc_duplicate(mf_volume *,uint32_t songs,uint32_t patterns,const char *name,
    const sm_db *,const sg_motion *,const sq_bank *,int deep,sm_db *staged,
    uint8_t *wire,unsigned wire_cap,uint8_t pattern[MP_WIRE_MAX],mf_entry *,
    void (*yield)(void *),void *);
#endif
