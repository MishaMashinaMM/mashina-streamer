/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_PERFORMANCE_H
#define STREAMER_PERFORMANCE_H
#include "song.h"
#define PR_EVENTS 512u
#define PR_REFS 256u
#define PR_KEEP 0u
#define PR_STOP 1u
#define PR_PLAY 2u
#define PR_SONG 0u
#define PR_SCENE 1u
#define PR_MAX_TIME (96u*60u*240u) /* 60 minutes at 240 BPM, in musical ticks */
#define PR_WIRE_MAX (20u+PR_REFS*19u+PR_EVENTS*17u+4u)
typedef struct {char bank[9],name[9];uint8_t lane;} pr_ref;
typedef struct {uint32_t at;uint16_t cmd[6];uint8_t once;} pr_event;
typedef struct {
    uint32_t end;
    uint16_t count,refs;
    uint8_t mode,beats,unit,bpm;
    pr_ref ref[PR_REFS];
    pr_event event[PR_EVENTS];
} pr_take;
typedef struct {
    pr_take take;
    sg_ref resolved[PR_REFS];
    uint8_t wire[PR_WIRE_MAX];
    uint16_t resident[2][6];
    uint8_t stage[6];
    mp_list files;
} pr_work;
void pr_init(pr_take *,unsigned mode,unsigned beats,unsigned unit,unsigned bpm);
int pr_reference(pr_take *,const char *,const char *,unsigned lane);
int pr_append(pr_take *,const pr_event *);
int pr_valid(const pr_take *);
int pr_remove(pr_take *,unsigned row);
int pr_shift(pr_take *,unsigned row,uint32_t time);
int pr_encode(const pr_take *,uint8_t *,uint32_t);
int pr_decode(pr_take *,const uint8_t *,uint32_t);
int pr_resolve(mf_volume *,uint32_t root,const pr_take *,sg_ref *);
int pr_save(mf_volume *,uint32_t parent,const char *,const pr_take *,uint8_t *,int,mf_entry *);
int pr_copy_files(mf_volume *,uint32_t source,uint32_t dest);
#endif
