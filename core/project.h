/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_PROJECT_H
#define STREAMER_PROJECT_H
#include "browser.h"
#define SP_MAX (PV_TRACKS*130u)
/* Byte-defined MSP v1: portable and never contains FAT cluster numbers. */
#define SP_HEADER 48u
#define SP_RECORD 54u
#define SP_LIMIT (SP_HEADER+SP_MAX*SP_RECORD+4u)
typedef struct {
    uint8_t bytes[SP_LIMIT];
    st_track staged[PV_TRACKS];
} sp_work;
enum {SP_SCANNING,SP_COPYING,SP_FINALIZING,SP_COMPLETE};
/* Percentage reflects logical WAV bytes copied/compared/reused, not elapsed time. */
typedef void (*sp_progress)(void *,unsigned phase,unsigned percent);
int sp_name_ok(const char *name);
int sp_load(mf_volume *v,const st_catalog *library,const char *name,sp_work *w,st_track *tracks,st_catalog *active);
int sp_save(mf_volume *v,st_catalog *catalog,const char *name,int replace,sp_work *w,st_track *tracks,mf_sector_fn write,int (*sync)(void *),sp_progress progress,void *ctx);
#endif
