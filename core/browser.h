/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_BROWSER_H
#define STREAMER_BROWSER_H
#include "pitch.h"
#define ST_ROWS 8u
#define ST_OFF 0u
#define ST_INSTRUMENTS 1u
#define ST_SAMPLES 2u
#define ST_PROJECTS 3u
#define ST_PROJECT_INST 4u
#define ST_PROJECT_SAMP 5u
#define ST_MAP 0u
#define ST_CLASSIC 1u
#define ST_MULTI 2u
typedef struct {uint32_t root,category[6];} st_catalog;
typedef struct {uint32_t parent;unsigned dirs,count,selected;mf_entry row[ST_ROWS];} st_list;
typedef struct {
    pv_map_ref map[128],classic;
    pv_note_params notes[128];
    uint32_t instrument;
    uint8_t mode,channel,enabled,gate,root,note;
    uint8_t attenuation,delay_ms,quantize,sync;
    int8_t pan,transpose;
    fx_params fx;
} st_track;
int st_mount(mf_volume *v,st_catalog *c);
int st_list_open(mf_volume *v,st_list *l,uint32_t parent,unsigned dirs);
int st_list_move(mf_volume *v,st_list *l,int steps);
int st_list_find(mf_volume *v,st_list *l,uint32_t cluster,uint32_t size);
const mf_entry *st_selected(const st_list *l);
pv_map_ref st_reference(unsigned category,uint32_t folder,const mf_entry *e);
unsigned st_category(pv_map_ref r);
int st_ref_equal(pv_map_ref a,pv_map_ref b);
/* Selecting a MAP note never changes the browser cursor or its assignments. */
void st_map_note(st_track *t,int delta);
/* Reject occupied/out-of-range notes; apply the whole batch or nothing. */
int st_map_range_free(const st_track *t,unsigned first,unsigned count);
int st_map_assign_batch(st_track *t,unsigned first,uint32_t folder,const mf_entry *files,unsigned count);
enum {ST_MAP_UNASSIGNED,ST_MAP_SELECTED,ST_MAP_OTHER};
unsigned st_map_status(const st_track *t,pv_map_ref selected);
uint32_t st_folder(pv_map_ref r);
int st_prepare(pv_player *p,mf_volume *v,pv_memory *memory,const st_track tracks[PV_TRACKS],unsigned *failed);
#endif
