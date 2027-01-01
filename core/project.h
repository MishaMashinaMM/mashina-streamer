/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_PROJECT_H
#define STREAMER_PROJECT_H
#include "macros.h"
#define SP_MAX (PV_TRACKS*130u)
/* Byte-defined MSP v7: v6 note section followed by per-track timing. */
#define SP_V5_HEADER 670u
#define SP_V6_HEADER (SP_V5_HEADER+PV_TRACKS*128u*5u)
#define SP_HEADER (SP_V6_HEADER+PV_TRACKS*2u)
#define SP_RECORD 54u
#define SP_SEQ_HEADER (SP_HEADER+SQ_WIRE_SIZE)
#define SP_LIMIT (SP_SEQ_HEADER+SP_MAX*SP_RECORD+4u)
typedef struct {
    uint8_t bytes[SP_LIMIT];
    st_track staged[PV_TRACKS];
    fx_eq staged_eq;
    cc_bank staged_cc;
    sq_bank staged_seq;
} sp_work;
enum {SP_SCANNING,SP_COPYING,SP_FINALIZING,SP_COMPLETE};
/* Percentage reflects logical WAV bytes copied/compared/reused, not elapsed time. */
typedef void (*sp_progress)(void *,unsigned phase,unsigned percent);
int sp_name_ok(const char *name);
int sp_load(mf_volume *v,const st_catalog *library,const char *name,sp_work *w,st_track *tracks,st_catalog *active);
int sp_save(mf_volume *v,st_catalog *catalog,const char *name,int replace,sp_work *w,st_track *tracks,mf_sector_fn write,int (*sync)(void *),sp_progress progress,void *ctx);
int sp_load_fx(mf_volume *v,const st_catalog *library,const char *name,sp_work *w,st_track *tracks,st_catalog *active,fx_eq *eq);
int sp_save_fx(mf_volume *v,st_catalog *catalog,const char *name,int replace,sp_work *w,st_track *tracks,mf_sector_fn write,int (*sync)(void *),sp_progress progress,void *ctx,const fx_eq *eq);
int sp_load_full(mf_volume *v,const st_catalog *library,const char *name,sp_work *w,st_track *tracks,st_catalog *active,fx_eq *eq,cc_bank *cc);
int sp_save_full(mf_volume *v,st_catalog *catalog,const char *name,int replace,sp_work *w,st_track *tracks,mf_sector_fn write,int (*sync)(void *),sp_progress progress,void *ctx,const fx_eq *eq,const cc_bank *cc);
int sp_load_sequence(mf_volume *,const st_catalog *,const char *,sp_work *,st_track *,st_catalog *,fx_eq *,cc_bank *,sq_bank *);
int sp_save_sequence(mf_volume *,st_catalog *,const char *,int,sp_work *,st_track *,mf_sector_fn,int (*)(void *),sp_progress,void *,const fx_eq *,const cc_bank *,const sq_bank *);
int sp_save_sequence_from(mf_volume *,st_catalog *,const char *,int,sp_work *,st_track *,mf_sector_fn,int (*)(void *),sp_progress,void *,const fx_eq *,const cc_bank *,const sq_bank *,const char *,unsigned);
int sp_export_midi(mf_volume *,const st_catalog *,const char *,const sq_bank *,unsigned pattern,unsigned bpm,const uint8_t channels[SQ_TRACKS],uint8_t *scratch,uint32_t capacity,mf_sector_fn,int (*)(void *),char filename[13]);
int sp_export_midi_meter(mf_volume *,const st_catalog *,const char *,const sq_bank *,unsigned pattern,unsigned bpm,unsigned beats,unsigned unit,const uint8_t channels[SQ_TRACKS],uint8_t *scratch,uint32_t capacity,mf_sector_fn,int (*)(void *),char filename[13]);
#endif
