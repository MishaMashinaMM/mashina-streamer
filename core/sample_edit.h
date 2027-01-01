/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAM_SAMPLE_EDIT_H
#define STREAM_SAMPLE_EDIT_H
#include "wav.h"
#define SE_COLS 112u
typedef struct {
    uint32_t samples,rate,data_offset,start,end,view,span;
    mw_loop loop;
    uint8_t loop_enabled;
    int16_t drawn_start,drawn_end;
    uint8_t valid,approximate,plot_dirty;
    int8_t peak[SE_COLS][2];
} se_edit;
int se_init(se_edit *e,const mw_wav *w);
int se_marker(se_edit *e,unsigned end,int delta);
/* Loop positions remain absolute in the original PCM, inside trim.
   Loop configuration is independent from zoom/scroll and source trim. */
void se_loop_clamp(se_edit *e);
int se_loop_marker(se_edit *e,unsigned end,int delta);
unsigned se_loop_fade_max(const se_edit *e);
int se_snap(se_edit *e,unsigned loop,mw_read_at_fn read,void *ctx);
int se_cursor_move(se_edit *e,uint32_t *cursor,int delta);
int se_zoom(se_edit *e,int delta);
int se_scroll(se_edit *e,int delta);
uint32_t se_bin(const se_edit *e,unsigned col);
int se_column(const se_edit *e,uint32_t frame);
unsigned se_style(unsigned col,int start,int end);
int se_scan(se_edit *e,mw_read_at_fn read,void *ctx);
#endif
