/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_MATRIX_DISPLAY_H
#define STREAMER_MATRIX_DISPLAY_H
#include "pattern_view_cache.h"
#define MATRIX_MULTI 0xfd20u
#define MATRIX_SINGLE 0x34cdu
#define MATRIX_MULTI_DIM 0x2920u
static void matrix_display_reset(void){pattern_view_owner=0;}
static void matrix_cell(unsigned row,unsigned col,unsigned x,unsigned w,const char *s,uint16_t fg,uint16_t bg,unsigned selected){
    if(pattern_view_owner!=2){memset(pattern_view_cache.matrix,0,sizeof pattern_view_cache.matrix);pattern_view_owner=2;}
    matrix_cell_view *v=&pattern_view_cache.matrix[row][col];uint8_t cells[5];memset(cells,40,sizeof cells);
    unsigned n=w/7u;if(n>5)n=5;for(unsigned j=0;j<n&&s[j];j++)cells[j]=(uint8_t)glyph(s[j]);
    uint32_t key=0x80000000u|((uint32_t)!!selected<<30);
    for(unsigned j=0;j<5;j++)key|=(uint32_t)cells[j]<<(6u*j);
    if(v->key==key&&v->fg==fg&&v->bg==bg)return;
    draw_cells(x,53+row*17,w,x,cells,0,n,fg,bg,UI_MEDIUM);
    if(selected){lcd_fill(x,53+row*17+15,w,1,0xffff);lcd_sync();UI_TRANSFER_YIELD();}
    v->fg=fg;v->bg=bg;v->key=key;
}
#endif
