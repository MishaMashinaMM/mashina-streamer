/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_LIVE_TAKE_H
#define STREAMER_LIVE_TAKE_H
#include "performance.h"
#define LT_HEADER 44u
#define LT_ROW 128u
#define LT_MAX_ROWS ((UINT32_MAX-LT_HEADER)/LT_ROW)
#define LT_MAX_TIME (INT32_MAX-1024u) /* signed modular deadlines */
#define LT_ONCE 0x80u
#define LT_AUTO 0x40u
#define LT_ARR 0u
#define LT_MOTION 1u
#define LT_BOTH 2u
#define LT_MOTION_QUEUE 256u
#define LT_RAMP_MAX 0x7fffffu
#define LT_EVENT_RING 64u
typedef struct {uint8_t op,lane;char bank[9],name[9];} lt_cmd;
typedef struct {uint32_t at;lt_cmd cmd[6];} lt_row;
typedef struct {uint32_t count,end;uint8_t mode,beats,unit,bpm,legacy,type;uint16_t refs;} lt_info;
typedef struct {
    mf_record mpr;
    mf_record_run runs[MF_RECORD_RUN_CAP];
    lt_row event[LT_EVENT_RING],pending,held,launch_held;
    volatile uint32_t event_wr,event_rd;
    uint32_t rows,last_at;
    unsigned held_valid,launch_held_valid;
    uint32_t folder;
    lt_info info;
    char base[9];
    uint8_t motion_value[SG_AUTO_KEYS];
    uint32_t motion_mask[SQ_TRACKS];
} lt_capture;
typedef struct {lt_cmd key;sg_ref ref;mf_entry entry;} lt_cached_ref;
typedef struct {uint32_t at,length;uint8_t key,value,end_value;} lt_motion_point;
typedef struct {uint32_t at,length;uint8_t first,last;} lt_ramp;
typedef struct {
    mp_list files;
    mf_entry entry;
    mf_file file;
    lt_info info;
    lt_row selected,play;
    lt_cmd resident[2][6];
    uint8_t stage[6];
    uint32_t parent,root,selected_index;
    uint32_t min_time,max_time;
    lt_cached_ref cache[32];
    mf_dir resolve_dir;lt_cmd resolve_key;
    uint32_t resolve_parent;unsigned resolve_state,resolve_next;
    unsigned selected_valid,change,play_valid;
    mf_file motion_file;
    lt_motion_point motion[LT_MOTION_QUEUE];
    uint8_t motion_value[SG_AUTO_KEYS];
    uint32_t motion_mask[SQ_TRACKS],ramp_mask[SQ_TRACKS];
    lt_ramp ramp[SG_AUTO_KEYS];
    volatile uint32_t motion_rd,motion_wr,motion_horizon,motion_eof;
    uint32_t motion_index;
    lt_row arrangement[4];uint32_t arrangement_index[4];unsigned arrangement_count;
    unsigned clear_first,clear_last;uint32_t clear_at;
    uint32_t browser_duration[8];
    uint8_t browser_type[8],browser_valid[8],browser_bpm[8];
} lt_edit;
typedef union {lt_capture cap;lt_edit edit;} lt_work;
#define LT_EDIT_NONE 0u
#define LT_EDIT_ROW 1u
#define LT_EDIT_DELETE 2u
#define LT_EDIT_END 3u
#define LT_EDIT_CLEAR 4u
static inline unsigned lt_is_motion(const lt_row *r){return r->cmd[0].op==LT_AUTO;}
void lt_motion_row(lt_row *,uint32_t,unsigned,unsigned);
int lt_motion_ramp(lt_row *,unsigned,uint32_t);
uint32_t lt_motion_length(const lt_row *);
unsigned lt_motion_end_value(const lt_row *);
int lt_header_encode(const lt_info *,uint8_t [LT_HEADER]);
int lt_row_encode(const lt_row *,unsigned mode,uint8_t [LT_ROW]);
int lt_row_decode(lt_row *,unsigned mode,const uint8_t [LT_ROW]);
int lt_open(mf_volume *,mf_file *,const mf_entry *,lt_info *);
int lt_read_row(mf_file *,const lt_info *,uint32_t,lt_row *);
int lt_resolve(mf_volume *,uint32_t,const lt_cmd *,sg_ref *,mf_entry *);
int lt_cmd_equal(const lt_cmd *,const lt_cmd *);
int lt_next_name(mf_volume *,uint32_t,char [9]);
void lt_filename(char [13],const char *);
int lt_edit_copy(mf_volume *,uint32_t,const char *,mf_file *,const lt_info *,uint32_t,unsigned,const lt_row *,uint32_t,int,mf_entry *);
int lt_clear_copy(mf_volume *,uint32_t,const char *,mf_file *,const lt_info *,unsigned,unsigned,uint32_t,int,mf_entry *);
int lt_event_push(lt_capture *,const lt_row *);
#endif
