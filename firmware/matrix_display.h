/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_MATRIX_DISPLAY_H
#define STREAMER_MATRIX_DISPLAY_H
#define MATRIX_VISIBLE 6u
#define MATRIX_MULTI 0xfd20u
#define MATRIX_SINGLE 0x34cdu
#define MATRIX_MULTI_DIM 0x2920u
typedef struct {uint16_t fg,bg;uint8_t glyph[5],valid,selected;} matrix_cell_view;
static matrix_cell_view matrix_view[MATRIX_VISIBLE][9];
static void matrix_display_reset(void){memset(matrix_view,0,sizeof matrix_view);}
static void matrix_cell(unsigned row,unsigned col,unsigned x,unsigned w,const char *s,uint16_t fg,uint16_t bg,unsigned selected){
    matrix_cell_view *v=&matrix_view[row][col];uint8_t cells[5];memset(cells,40,sizeof cells);
    unsigned n=w/7u;if(n>5)n=5;for(unsigned j=0;j<n&&s[j];j++)cells[j]=(uint8_t)glyph(s[j]);
    if(v->valid&&v->fg==fg&&v->bg==bg&&v->selected==selected&&!memcmp(v->glyph,cells,5))return;
    draw_cells(x,53+row*17,w,x,cells,0,n,fg,bg,UI_MEDIUM);
    if(selected){lcd_fill(x,53+row*17+15,w,1,0xffff);lcd_sync();UI_TRANSFER_YIELD();}
    v->fg=fg;v->bg=bg;v->valid=1;v->selected=(uint8_t)selected;memcpy(v->glyph,cells,5);
}
#endif
