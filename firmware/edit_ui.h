/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAM_EDIT_UI_H
#define STREAM_EDIT_UI_H
#include "sample_chop.h"
#define EDIT_X 8u
#define EDIT_Y 44u
#define EDIT_H 96u
static void ui_edit_cell(unsigned k,const char *label,const char *value){
    unsigned x=(k&1u)*120u,y=146u+(k/2u)*30u;
    ui_border(x,y,120,30,0x5e9f);ui_k_option(x,y,120,label,0xffff);
    text_region(x+6,y+18,108,value,0x07e0,0,1,1);
}
/* Patch only affected columns when markers move; waveform scan changes
   repaint the waveform region, never the labels or complete page. */
/* Four 32-bit words retain marker columns, plus one cursor. */
static uint32_t chop_old_cols[4];
static int chop_old_cursor=-1;
static unsigned chop_style(unsigned col,int a,int b,const uint32_t marks[4],int cursor){
    if((int)col==cursor)return 5;
    if(marks[col/32]&(1u<<(col%32)))return 6;
    return se_style(col,a,b);
}
static void ui_edit_wave_bounds(se_edit *e,const sc_chop *chop,int cursor,uint32_t start,uint32_t end){
    uint32_t marks[4]={0};
    if(chop&&chop->count&&e->valid){
        /* At most one lookup per display column, even with dense markers. */
        unsigned i=sc_lower_bound(chop,e->view);if(!i)i=1;
        while(i<chop->count){
            int c=se_column(e,chop->edge[i]);if(c>=(int)SE_COLS||c<0)break;
            marks[c/32]|=1u<<(c%32);
            uint32_t next=se_bin(e,(unsigned)c+1);
            if(c==(int)SE_COLS-1)break;
            unsigned j=sc_lower_bound(chop,next);i=j>i?j:i+1;
        }
    }
    if(!e->valid)cursor=-1;

    int a=e->valid?se_column(e,start):-2,b=e->valid?se_column(e,end):-2;
    for(unsigned c=0;c<SE_COLS;){
        if(!e->plot_dirty&&chop_style(c,a,b,marks,cursor)==chop_style(c,e->drawn_start,e->drawn_end,chop_old_cols,chop_old_cursor)){c++;continue;}
        unsigned first=c++;
        while(c<SE_COLS&&(e->plot_dirty||chop_style(c,a,b,marks,cursor)!=chop_style(c,e->drawn_start,e->drawn_end,chop_old_cols,chop_old_cursor)))c++;
        unsigned w=(c-first)*2u;
        for(unsigned band=0;band<EDIT_H;band+=8u){
            lcd_sync();
            for(unsigned j=first;j<c;j++){
                unsigned style=chop_style(j,a,b,marks,cursor);
                int top=48-(int)e->peak[j][1]*47/128;
                int bot=48-(int)e->peak[j][0]*47/128;
                for(unsigned r=0;r<8u;r++){
                    int y=(int)(band+r);uint16_t color=0;
                    if(e->valid){
                        color=style==1?0x1104u:0u;
                        if(y==48)color=0x2124u;
                        if(y>=top&&y<=bot)color=style?0x07e0u:0x5e9fu;
                        if(style>=2)color=style==2?0xffe0u:style==3?0xfbe0u:style==5?0xf81fu:style==6?0x07ffu:0xffffu;
                    }
                    unsigned at=r*w+(j-first)*2u;
                    rowpixels[at]=rowpixels[at+1u]=pixel_swap(color);
                }
            }
            lcd_blit(EDIT_X+2u*first,EDIT_Y+band,w,8,rowpixels);lcd_sync();UI_TRANSFER_YIELD();
        }
    }
    e->drawn_start=(int16_t)a;e->drawn_end=(int16_t)b;e->plot_dirty=0;
    for(unsigned i=0;i<4;i++)chop_old_cols[i]=marks[i];
    chop_old_cursor=cursor;
}
static void ui_edit_wave_marks(se_edit *e,const sc_chop *chop,int cursor){ui_edit_wave_bounds(e,chop,cursor,e->start,e->end);}
static void ui_edit_wave(se_edit *e){ui_edit_wave_marks(e,0,-1);}
static void ui_edit_loop_wave(se_edit *e){ui_edit_wave_bounds(e,0,-1,e->loop.start,e->loop.end);}
#endif
