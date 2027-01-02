/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAM_SEQ_UI_H
#define STREAM_SEQ_UI_H
#include "sequencer.h"
/* Four independently retained rows; a step toggle patches only its glyph. */
static void ui_seq_overview(const sq_bank *bank,unsigned pattern,unsigned track,uint16_t color){
    char s[33];
    for(unsigned row=0;row<4;row++){
        for(unsigned j=0;j<16;j++){
            unsigned step=row*16u+j;
            s[2u*j]=step>=bank->length[pattern][track]?' ':bank->head[pattern][track][step]?(bank->event[bank->head[pattern][track][step]-1u].note<128u?'X':'A'):'.';
            s[2u*j+1u]=' ';
        }
        s[32]=0;text_region(12,142+row*14u,216,s,color,0,1,1);
    }
}
/* A 12-pitch x 16-step retained piano roll. No framebuffer and no dense
 * note allocation: derive cells from the sparse list. Cache 192 bytes. */
#include "pattern_view_cache.h"
#define ROLL_X 32u
#define ROLL_Y 51u
#define ROLL_W 13u
#define ROLL_H 11u
#define roll_old pattern_view_cache.roll
static unsigned roll_base=255u,roll_page=255u;
static void ui_roll_reset(void){pattern_view_owner=0;roll_base=roll_page=255u;}
static unsigned ui_roll_base(unsigned note){unsigned base=(note/12u)*12u;return base>116u?116u:base;}
static void ui_roll_name(char s[6],unsigned note){
    static const char names[]="CCDDEFFGGAAB";
    unsigned n=note%12u,j=0;s[j++]=names[n];if(n==1||n==3||n==6||n==8||n==10)s[j++]='#';
    if(note<12u){s[j++]='-';s[j++]='1';}else s[j++]=(char)('0'+note/12u-1u);
    s[j]=0;
}
static void ui_roll_label(unsigned x,unsigned y,unsigned w,const char *s,uint16_t fg,uint16_t bg){
    uint8_t g[40];unsigned n=0;while(n<sizeof g&&s[n]){g[n]=(uint8_t)glyph(s[n]);n++;}
    draw_cells(x,y,w,x+2u,g,0,n,fg,bg,1);
}
static void ui_roll_cell(unsigned r,unsigned c,unsigned v,unsigned black){
    /* One small blit for each changed cell; continuous note bodies meet
       visually, while each onset and every step boundary remain legible. */
    uint16_t px[ROLL_W*ROLL_H];
    uint16_t back=(v&4u)?0x0841u:(black?0x18e3u:0x2945u);
    if(v&8u)back=0x39c7u; /* playhead */
    unsigned note=v&3u;uint16_t fill=note==1u?0x4ee8u:0x2605u;
    for(unsigned y=0;y<ROLL_H;y++)for(unsigned x=0;x<ROLL_W;x++){
        uint16_t col=back;
        if(y==0||x==0)col=x==0&&(v&64u)?0x9cf3u:x==0&&(v&32u)?0x6b6du:0x4228u;
        if(note&&y>=2u&&y<ROLL_H-1u&&x>=(note==1?2u:0u))col=fill;
        if((v&16u)&&(x==0||x==ROLL_W-1u||y==0||y==ROLL_H-1u))col=0xff40u;
        px[y*ROLL_W+x]=pixel_swap(col);
    }
    lcd_sync();lcd_blit(ROLL_X+c*ROLL_W,ROLL_Y+r*ROLL_H,ROLL_W,ROLL_H,px);lcd_sync();UI_TRANSFER_YIELD();
}
static void ui_piano_roll(const sq_bank *b,unsigned p,unsigned t,unsigned step,unsigned pitch,unsigned playhead,const sq_capture *capture,uint32_t serial,unsigned beat,unsigned bar){
    if(pattern_view_owner!=1){memset(roll_old,255,sizeof roll_old);roll_base=roll_page=255u;pattern_view_owner=1;}
    unsigned base=ui_roll_base(pitch),page=(step/ROLL_COLS)*ROLL_COLS,len=b->length[p][t];
    uint8_t cell[ROLL_ROWS][ROLL_COLS]={{0}};
    /* During overdub the audio owner can add events/update durations, but
       never removes linked nodes. Bounds guard the display-only traversal. */
    for(unsigned s=0;s<len&&s<page+ROLL_COLS;s++){
        for(unsigned i=b->head[p][t][s],count=0;i&&i<=SQ_POOL_EVENTS&&count<SQ_EVENTS;i=b->event[i-1u].next,count++){
            const sq_note *a=&b->event[i-1u];unsigned n=a->note,d=a->duration;if(n<base||n>=base+ROLL_ROWS)continue;
            if(capture)for(unsigned src=0;src<2;src++){sq_capture_note h=sq_capture_get(capture,src,n);
                if(h.active&&h.pattern==p&&h.track==t&&h.step==s){uint32_t held=serial-h.serial+1u;if(held<=SQ_STEPS&&held>d)d=held;}}
            unsigned end=s+d;if(end>len)end=len;if(end>page+ROLL_COLS)end=page+ROLL_COLS;
            for(unsigned j=s<page?page:s;j<end;j++)cell[base+11u-n][j-page]=(uint8_t)(j==s?1u:2u);
        }
    }
    if(roll_base!=base){
        for(unsigned r=0;r<ROLL_ROWS;r++){
            unsigned n=base+11u-r,k=n%12u,black=k==1||k==3||k==6||k==8||k==10;
            char label[6];ui_roll_name(label,n);ui_roll_label(0,ROLL_Y+r*ROLL_H+1u,ROLL_X,label,black?0xffffu:0x0841u,black?0x2945u:0xce59u);
        }
        if(roll_base==255u||roll_base%12u!=base%12u)memset(roll_old,255,sizeof roll_old);
        roll_base=base;
    }
    if(roll_page!=page){
        for(unsigned c=0;c<ROLL_COLS;c+=4){char label[4];unsigned n=page+c+1u,j=0;if(n>=10)label[j++]=(char)('0'+n/10u);label[j++]=(char)('0'+n%10u);label[j]=0;ui_roll_label(ROLL_X+c*ROLL_W,42,4u*ROLL_W,label,0x5e9fu,0);}
        roll_page=page;
    }
    for(unsigned r=0;r<ROLL_ROWS;r++){
        unsigned k=(base+11u-r)%12u,black=k==1||k==3||k==6||k==8||k==10;
        for(unsigned c=0;c<ROLL_COLS;c++){
            unsigned at=page+c,v=cell[r][c];
            if(at>=len)v|=4u;
            if(at==playhead)v|=8u;
            if(at==step&&base+11u-r==pitch)v|=16u;
            if(at%beat==0)v|=32u;
            if(at%bar==0)v|=64u;
            if(v!=roll_old[r][c]){ui_roll_cell(r,c,v,black);roll_old[r][c]=(uint8_t)v;}
        }
    }
}
#endif
