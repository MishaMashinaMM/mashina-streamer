/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_LIBRARY_H
#define STREAMER_LIBRARY_H
#include "browser.h"
enum {LB_COPY=1,LB_MOVE,LB_RENAME,LB_DELETE,LB_NEW,LB_RENUMBER};
enum {LB_OK=0,LB_ERROR=-1,LB_DIRTY=-2,LB_COLLISION=-3,LB_PROTECTED=-4,LB_INVALID=-5,LB_RANGE=-6,LB_DUPLICATE=-7,LB_TYPE=-8,LB_PARTIAL=-9,LB_SPACE=-10,LB_SPACE_PARTIAL=-11};
typedef struct {mf_entry entry;uint32_t parent;unsigned dir;} lb_item;
typedef struct {lb_item source;uint32_t dest;char name[23];unsigned op,replace;int shift;} lb_job;
typedef struct {mf_entry notes[128];uint8_t present[128];uint64_t total,done;unsigned conflicts,normalize,completed;} lb_work;
typedef void (*lb_change_fn)(void *,const lb_item *,const lb_item *);
typedef void (*lb_progress_fn)(void *,unsigned);
typedef struct {lb_change_fn change;lb_progress_fn progress;void *ctx;} lb_callbacks;
/* Execute only with the audio/USB owner excluded. All semantic preflight
   precedes the dirty-volume transaction; conflicts never write. */
int lb_execute(mf_volume *,const st_catalog *,const char *active_project,const lb_job *,lb_work *,
               mf_sector_fn,int (*sync)(void *),const lb_callbacks *);
/* Update current (not project-snapshot) references after a committed item
   change. Non-playable destinations and invalid replacement WAVs clear refs. */
void lb_repair(mf_volume *,const st_catalog *,st_track tracks[PV_TRACKS],const lb_item *,const lb_item *);
#endif
