/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_SCENE_H
#define STREAMER_SCENE_H
#include "song.h"
#define SL_KEYS 16u
#define SL_PRESETS 48u
#define SL_KEEP 0u
#define SL_STOP 1u
#define SL_PLAY 2u
#define SL_WIRE_SIZE (12u+SQ_TRACKS*SL_KEYS*19u+SL_PRESETS*SQ_TRACKS+4u)
typedef struct {char bank[9],name[9];uint8_t lane;} sl_clip;
typedef struct {
    uint8_t quant,once,channel,base;
    sl_clip clip[SQ_TRACKS][SL_KEYS];
    uint8_t combo[SL_PRESETS][SQ_TRACKS];
} sl_scene;
void sl_init(sl_scene *);
int sl_assign(sl_scene *,unsigned track,unsigned key,const char *bank,const char *filename,unsigned lane);
void sl_unassign(sl_scene *,unsigned track,unsigned key);
int sl_encode(const sl_scene *,uint8_t *,uint32_t);
int sl_decode(sl_scene *,const uint8_t *,uint32_t);
int sl_resolve(mf_volume *,uint32_t root,const sl_scene *,sg_ref refs[SQ_TRACKS][SL_KEYS]);
int sl_save(mf_volume *,uint32_t parent,const char *,const sl_scene *,uint8_t *,int,mf_entry *);
int sl_copy_files(mf_volume *,uint32_t source,uint32_t dest);
#endif
