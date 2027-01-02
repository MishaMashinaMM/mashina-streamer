/* SPDX-License-Identifier: GPL-3.0-only */
/* Small font and line renderer adapted from MASHINA LOADER src/ui/main.c. */
static const uint8_t font[][7]={
 {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{14,17,16,16,16,17,14},
 {30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
 {14,17,16,23,17,17,15},{17,17,17,31,17,17,17},{14,4,4,4,4,4,14},
 {7,2,2,2,18,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
 {17,27,21,21,17,17,17},{17,25,21,19,17,17,17},{14,17,17,17,17,17,14},
 {30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
 {15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},
 {17,17,17,17,17,10,4},{17,17,17,21,21,21,10},{17,17,10,4,10,17,17},
 {17,17,10,4,4,4,4},{31,1,2,4,8,16,31},
 {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},
 {30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},
 {14,16,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},
 {14,17,17,15,1,1,14},{0,0,0,31,0,0,0},{0,4,4,0,4,4,0},
 {0,0,0,0,0,6,6},{1,2,2,4,8,8,16},{0,0,0,0,0,0,0},
 {14,17,1,2,4,0,4},{0,0,0,0,0,0,31},{0,4,4,31,4,4,0},
 {0,0,9,22,0,0,0},{2,4,8,8,8,4,2},{8,4,2,2,2,4,8},
 {14,8,8,8,8,8,14},{14,2,2,2,2,2,14},{4,4,4,4,4,0,4},
 {4,4,8,0,0,0,0},{12,18,20,8,21,18,13},{0,0,0,0,0,4,8},
 {0,0,31,0,31,0,0},{10,10,31,10,31,10,10},{14,17,23,21,23,16,14},
 {17,2,4,8,16,17,0},{4,15,20,14,5,30,4},{4,10,17,0,0,0,0},{4,4,4,4,4,4,4}
};
static unsigned glyph(char c){if(c>='A'&&c<='Z')return (unsigned)(c-'A');if(c>='0'&&c<='9')return 26u+(unsigned)(c-'0');switch(c){case '-':return 36;case ':':return 37;case '.':return 38;case '/':return 39;case ' ':return 40;case '?':return 41;case '_':return 42;case '+':return 43;case '~':return 44;case '(':return 45;case ')':return 46;case '[':return 47;case ']':return 48;case '!':return 49;case '\'':return 50;case '&':return 51;case ',':return 52;case '=':return 53;case '#':return 54;case '@':return 55;case '%':return 56;case 36:return 57;case '^':return 58;case '|':return 59;default:return 41;}}
/* Retain only the small visible text/box model, not a framebuffer.
   A changed character sends its own 6x8 (or 12x16) cell; a changed
   selection background sends that row only. No unchanged LCD transfers. */
#ifndef UI_TRANSFER_YIELD
#define UI_TRANSFER_YIELD() ((void)0)
#endif
#include "../core/sample_edit.h"
#define UI_LINES 20u
#define UI_MEDIUM 3u /* 7-pixel advance, 10-pixel glyph, two 8-pixel bands */
static unsigned ui_text_advance(unsigned scale){return scale==UI_MEDIUM?7u:6u*scale;}
static unsigned ui_text_height(unsigned scale){return scale==UI_MEDIUM?16u:8u*scale;}
#define UI_EDIT_LINES 14u
#define UI_BOXES 7u
typedef struct {uint16_t fg,bg;uint8_t x,y,w,scale,anchor;uint8_t cells[40];} ui_line;
typedef struct {uint8_t x,y,w,h;uint16_t color;} ui_box;
/* EDIT needs fewer retained text fields. Reuse the unused text-cache
   slots for its waveform and markers, not any live audio-stream pages. */
static union {
    ui_line normal[UI_LINES];
    struct {ui_line lines[UI_EDIT_LINES];se_edit editor;} edit;
} ui_cache;
_Static_assert(sizeof ui_cache==sizeof(ui_line)*UI_LINES,"editor must not enlarge UI cache");
static unsigned ui_edit_mode;
#define ui_lines (ui_edit_mode?ui_cache.edit.lines:ui_cache.normal)
#define editor (ui_cache.edit.editor)
static unsigned ui_line_count(void){return ui_edit_mode?UI_EDIT_LINES:UI_LINES;}
static void ui_edit_mode_set(unsigned on){
    if(ui_edit_mode!=on){memset(&ui_cache,0,sizeof ui_cache);ui_edit_mode=on;}
}
static ui_box ui_boxes[UI_BOXES];
static unsigned ui_box_count,ui_evict;
static uint16_t rowpixels[240*8] __attribute__((aligned(4)));
static void ui_cache_reset(void){
    memset(ui_lines,0,ui_line_count()*sizeof(ui_line));ui_box_count=ui_evict=0;
}
/* Called when a non-text operation clears a region. */
static void ui_text_invalidate(unsigned y,unsigned h){
    for(unsigned i=0;i<ui_line_count();i++){
        ui_line *l=&ui_lines[i];
        if(l->scale&&l->y<y+h&&y<(unsigned)l->y+ui_text_height(l->scale))l->scale=0;
    }
}
static void ui_clear(unsigned y,unsigned h){
    ui_text_invalidate(y,h);
    while(h){unsigned band=h>8u?8u:h;lcd_fill(0,y,240,band,0);lcd_sync();UI_TRANSFER_YIELD();y+=band;h-=band;}
}
/* SEL modal/progress replaces every border in its body. Forget retained
   geometry before clearing; otherwise overlay_boxes resurrects old lines. */
static void ui_modal_clear(unsigned y,unsigned h){
    ui_box_count=0;
    ui_clear(y,h);
}
static int ui_begin_view(unsigned *last,unsigned view){
    if(view==*last)return 0;
    ui_cache_reset();ui_clear(0,240);*last=view;return 1;
}
static uint16_t pixel_swap(uint16_t c){return (uint16_t)((c>>8)|(c<<8));}
/* Static page borders are written once. Subsequent text patches composite
   intersecting border pixels locally to preserve the original grid. */
static void ui_border(unsigned x,unsigned y,unsigned w,unsigned h,uint16_t color){
    for(unsigned i=0;i<ui_box_count;i++){
        const ui_box *b=&ui_boxes[i];
        if(b->x==x&&b->y==y&&b->w==w&&b->h==h&&b->color==color)return;
    }
    if(ui_box_count<UI_BOXES)ui_boxes[ui_box_count++]=(ui_box){(uint8_t)x,(uint8_t)y,(uint8_t)w,(uint8_t)h,color};
    lcd_fill(x,y,w,1,color);lcd_fill(x,y+h-1,w,1,color);
    lcd_fill(x,y,1,h,color);lcd_fill(x+w-1,y,1,h,color);lcd_sync();UI_TRANSFER_YIELD();
}
static void overlay_boxes(unsigned x,unsigned y,unsigned w){
    for(unsigned i=0;i<ui_box_count;i++){
        const ui_box *b=&ui_boxes[i];
        unsigned bx=b->x,by=b->y,br=bx+b->w-1u,bb=by+b->h-1u;
        if(y>bb||y+7u<by||x>br||x+w-1u<bx)continue;
        uint16_t col=pixel_swap(b->color);
        unsigned left=x>bx?x:bx,right=x+w-1u<br?x+w-1u:br;
        for(unsigned r=0;r<8;r++){
            unsigned yy=y+r;if(yy<by||yy>bb)continue;
            if(yy==by||yy==bb){for(unsigned xx=left;xx<=right;xx++)rowpixels[r*w+xx-x]=col;}
            else{
                if(bx>=x&&bx<x+w)rowpixels[r*w+bx-x]=col;
                if(br>=x&&br<x+w)rowpixels[r*w+br-x]=col;
            }
        }
    }
}
/* A region has independent x/y/width, so adjacent cells may use different
   scales without invalidating each other. Anchor is pixel-precise. */
static void draw_cells(unsigned x,unsigned y,unsigned w,unsigned origin,const uint8_t *cells,unsigned first,unsigned end,uint16_t color,uint16_t bg,unsigned scale){
    unsigned h=ui_text_height(scale),advance=ui_text_advance(scale);
    uint16_t fg=pixel_swap(color),back=pixel_swap(bg);
    for(unsigned band=0;band<h;band+=8u){
        lcd_sync();
        for(unsigned i=0;i<w*8u;i++)rowpixels[i]=back;
        for(unsigned j=first;j<end;j++){
            const uint8_t *g=font[cells[j]];
            if(scale!=UI_MEDIUM){
                for(unsigned r=0;r<7;r++)for(unsigned a=0;a<5;a++)if(g[r]&(16u>>a))
                    for(unsigned dy=0;dy<scale;dy++)for(unsigned dx=0;dx<scale;dx++){
                        unsigned yy=r*scale+dy,xx=origin+j*advance+a*scale+dx;
                        if(yy>=band&&yy<band+8u&&xx>=x&&xx<x+w)rowpixels[(yy-band)*w+xx-x]=fg;
                    }
            }else for(unsigned r=0;r<7;r++)for(unsigned a=0;a<5;a++)if(g[r]&(16u>>a)){
                unsigned y0=r*3u/2u,y1=(r+1u)*3u/2u,x0=a*6u/5u,x1=(a+1u)*6u/5u;
                for(unsigned yy=y0;yy<y1;yy++)for(unsigned dx=x0;dx<x1;dx++){
                    unsigned xx=origin+j*advance+dx;
                    if(yy>=band&&yy<band+8u&&xx>=x&&xx<x+w)rowpixels[(yy-band)*w+xx-x]=fg;
                }
            }
        }
        overlay_boxes(x,y+band,w);lcd_blit(x,y+band,w,8,rowpixels);lcd_sync();UI_TRANSFER_YIELD();
    }
}
static void text_region(unsigned x,unsigned y,unsigned w,const char *s,uint16_t color,uint16_t bg,unsigned scale,unsigned centered){
    unsigned advance=ui_text_advance(scale),n=w/advance,len=0;
    uint8_t cells[40];memset(cells,40,sizeof cells);
    while(len<n&&s[len]){cells[len]=(uint8_t)glyph(s[len]);len++;}
    unsigned anchor=centered&&len?(w-(len*advance-(scale==UI_MEDIUM?1u:scale)))/2u:0;
    unsigned origin=x+anchor;
    ui_line *l=0,*free_slot=0;
    for(unsigned i=0;i<ui_line_count();i++){
        if(ui_lines[i].scale&&ui_lines[i].x==x&&ui_lines[i].y==y&&ui_lines[i].w==w){l=&ui_lines[i];break;}
        if(!ui_lines[i].scale&&!free_slot)free_slot=&ui_lines[i];
    }
    if(!l)l=free_slot?free_slot:&ui_lines[ui_evict++%ui_line_count()];
    unsigned all=l->scale!=scale||l->x!=x||l->y!=y||l->w!=w||l->fg!=color||l->bg!=bg||l->anchor!=anchor;
    if(all)draw_cells(x,y,w,origin,cells,0,len,color,bg,scale);
    else for(unsigned j=0;j<n;){
        if(cells[j]==l->cells[j]){j++;continue;}
        unsigned first=j++;while(j<n&&cells[j]!=l->cells[j])j++;
        unsigned px=origin+first*advance,pw=(j-first)*advance;
        if(px<x+w){if(pw>x+w-px)pw=x+w-px;draw_cells(px,y,pw,origin,cells,first,j,color,bg,scale);}
    }
    l->x=(uint8_t)x;l->y=(uint8_t)y;l->w=(uint8_t)w;l->scale=(uint8_t)scale;l->anchor=(uint8_t)anchor;l->fg=color;l->bg=bg;memcpy(l->cells,cells,sizeof cells);
}
static void textline_bg(unsigned y,const char *s,uint16_t color,uint16_t bg,unsigned scale){text_region(0,y,240,s,color,bg,scale,0);}
static void textline(unsigned y,const char *s,uint16_t color,unsigned scale){textline_bg(y,s,color,0,scale);}

/* One padding rule for every K option, including unboxed content areas. */
#define UI_K_PAD 6u
static void ui_k_option(unsigned x,unsigned y,unsigned w,const char *s,uint16_t color){
    text_region(x+UI_K_PAD,y+UI_K_PAD,w-2u*UI_K_PAD,s,color,0,1,0);
}
