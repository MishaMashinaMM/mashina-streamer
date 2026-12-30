/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAM_EDIT_UI_H
#define STREAM_EDIT_UI_H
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
static void ui_edit_wave(se_edit *e){
    int a=e->valid?se_column(e,e->start):-2,b=e->valid?se_column(e,e->end):-2;
    for(unsigned c=0;c<SE_COLS;){
        if(!e->plot_dirty&&se_style(c,a,b)==se_style(c,e->drawn_start,e->drawn_end)){c++;continue;}
        unsigned first=c++;
        while(c<SE_COLS&&(e->plot_dirty||se_style(c,a,b)!=se_style(c,e->drawn_start,e->drawn_end)))c++;
        unsigned w=(c-first)*2u;
        for(unsigned band=0;band<EDIT_H;band+=8u){
            lcd_sync();
            for(unsigned j=first;j<c;j++){
                unsigned style=se_style(j,a,b);
                int top=48-(int)e->peak[j][1]*47/128;
                int bot=48-(int)e->peak[j][0]*47/128;
                for(unsigned r=0;r<8u;r++){
                    int y=(int)(band+r);uint16_t color=0;
                    if(e->valid){
                        color=style==1?0x1104u:0u;
                        if(y==48)color=0x2124u;
                        if(y>=top&&y<=bot)color=style?0x07e0u:0x5e9fu;
                        if(style>=2)color=style==2?0xffe0u:style==3?0xfbe0u:0xffffu;
                    }
                    unsigned at=r*w+(j-first)*2u;
                    rowpixels[at]=rowpixels[at+1u]=pixel_swap(color);
                }
            }
            lcd_blit(EDIT_X+2u*first,EDIT_Y+band,w,8,rowpixels);lcd_sync();UI_TRANSFER_YIELD();
        }
    }
    e->drawn_start=(int16_t)a;e->drawn_end=(int16_t)b;e->plot_dirty=0;
}
#endif
