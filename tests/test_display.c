/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
static uint16_t fb[240][240];
static unsigned transfers,area,min_x,max_x,min_y,max_y;
static void note(unsigned x,unsigned y,unsigned w,unsigned h){
    assert(w&&h&&x+w<=240&&y+h<=240);
    if(!transfers){min_x=x;max_x=x+w;min_y=y;max_y=y+h;}
    else{if(x<min_x)min_x=x;if(x+w>max_x)max_x=x+w;if(y<min_y)min_y=y;if(y+h>max_y)max_y=y+h;}
    transfers++;area+=w*h;
}
static void lcd_sync(void){}
static void lcd_fill(uint32_t x,uint32_t y,uint32_t w,uint32_t h,uint16_t c){
    note(x,y,w,h);uint16_t swap=(uint16_t)((c>>8)|(c<<8));
    for(unsigned j=y;j<y+h;j++)for(unsigned i=x;i<x+w;i++)fb[j][i]=swap;
}
static void lcd_blit(unsigned x,unsigned y,unsigned w,unsigned h,const uint16_t *p){
    note(x,y,w,h);
    for(unsigned j=0;j<h;j++)memcpy(&fb[y+j][x],p+j*w,w*sizeof *p);
}
static unsigned yields;
#define UI_TRANSFER_YIELD() (++yields)
#include "ui_view.h"
#include "text.h"
#include "splash_ui.h"
#include "mixer_ui.h"
#include "record_ui.h"
#include "edit_ui.h"
#include "seq_ui.h"
#include "matrix_display.h"
static void reset_counts(void){transfers=area=yields=0;}
static void save_name(const char *name,const char *cursor){
    textline(31,"SAVE CURRENT: UNSAVED",0x5e9f,1);
    ui_border(0,47,240,24,0x5e9f);ui_k_option(0,47,240,"K1: SAVE AS",0xffff);
    ui_k_option(0,75,240,"K2: POSITION | K3: CHARACTER",0xffff);
    text_region(6,113,228,name,0x07e0,0,2,0);text_region(6,132,228,cursor,0x5e9f,0,2,0);
    text_region(6,155,228,"A-Z 0-9 _ - SPACE",0x5e9f,0,1,0);
    textline(207,"PLAY SELECT   HOME EXIT",0xffff,1);textline(226,"READY",0xffff,1);
}
int main(void){
    /* Three-second clock deadline, including wrap and skipped frames. */
    const uint32_t ticks_ms=24000,start=UINT32_MAX-1000000u;
    assert(splash_frame_at(start,start,ticks_ms)==0);
    assert(splash_frame_at(start+75u*ticks_ms-1u,start,ticks_ms)==0);
    assert(splash_frame_at(start+75u*ticks_ms,start,ticks_ms)==1);
    assert(splash_frame_at(start+2999u*ticks_ms,start,ticks_ms)==39);
    assert(splash_frame_at(start+3000u*ticks_ms-1u,start,ticks_ms)==39);
    assert(splash_frame_at(start+3000u*ticks_ms,start,ticks_ms)==SPLASH_FRAMES);
    assert(splash_frame_at(start+3100u*ticks_ms,start,ticks_ms)==SPLASH_FRAMES);
    memset(fb,0,sizeof fb);splash_draw();
    static uint16_t initial[240][240];memcpy(initial,fb,sizeof fb);
    for(unsigned frame=1;frame<SPLASH_FRAMES;frame++){
        reset_counts();splash_wave(frame);
        assert(transfers==7&&area==SPLASH_W*SPLASH_H&&min_x==SPLASH_X&&max_x==SPLASH_X+SPLASH_W);
        assert(min_y==SPLASH_Y&&max_y==SPLASH_Y+SPLASH_H);
        for(unsigned b=0;b<SPLASH_BARS;b++){
            unsigned h=splash_height(b,frame);
            assert(h>=1&&h<=SPLASH_H/2u);
            for(unsigned y=0;y<SPLASH_H;y++){
                unsigned on=y>=SPLASH_H/2u-h&&y<SPLASH_H/2u+h;
                unsigned x=SPLASH_X+b*3u;
                assert(fb[SPLASH_Y+y][x]==(on?0xffffu:0u));
                assert(fb[SPLASH_Y+y][x+1u]==(on?0xffffu:0u));
                assert(!fb[SPLASH_Y+y][x+2u]);
            }
            assert(splash_height(b,0)+splash_height(b,10)==30);
            assert(splash_height(b,0)==splash_height(b,20));
        }
        for(unsigned y=0;y<240;y++)if(y<SPLASH_Y||y>=SPLASH_Y+SPLASH_H)
            assert(!memcmp(initial[y],fb[y],sizeof fb[y]));
    }
    unsigned splash_view=UINT32_MAX;
    assert(ui_begin_view(&splash_view,HOME));
    for(unsigned y=0;y<240;y++)for(unsigned x=0;x<240;x++)assert(!fb[y][x]);
    puts("startup splash: 40 frames, exact 3000 ms deadline, inverted bars, retained text PASS");
    ui_cache_reset();ui_clear(0,240);
    textline(5,"MASHINA STREAMER",0x5e9f,2);
    save_name("PROJECT1","^");
    reset_counts();save_name("PROJECT1","^");assert(!transfers);
    /* K2: old and new caret only, two 12x16 cells. */
    reset_counts();save_name("PROJECT1","  ^");assert(area==2*12*16&&min_y==132&&max_y==148&&min_x==6&&max_x==42);
    /* K3: a single name character, title/frame/cursor unchanged. */
    reset_counts();save_name("PRQJECT1","  ^");assert(area==12*16&&min_y==113&&max_y==129&&min_x==30&&max_x==42);
    reset_counts();save_name("PRQJECT","  ^");assert(area==12*16&&min_x==90&&max_x==102);
    for(unsigned j=113;j<129;j++)for(unsigned i=90;i<102;i++)assert(fb[j][i]==0);
    /* Medium text retains independent compact-cell geometry and patches
       exactly one 7x16 cell, without erasing the adjacent field/frame. */
    ui_cache_reset();ui_clear(0,240);
    ui_border(0,44,120,22,0x5e9f);ui_border(120,44,120,22,0x5e9f);
    text_region(4,49,112,"K1 FILE:SONG0001",0xffff,0,UI_MEDIUM,0);
    text_region(124,49,112,"K2 ACTION:LOAD",0xffff,0,UI_MEDIUM,0);
    reset_counts();text_region(4,49,112,"K1 FILE:SONG0001",0xffff,0,UI_MEDIUM,0);assert(!transfers);
    reset_counts();text_region(4,49,112,"K1 FILE:SONG0002",0xffff,0,UI_MEDIUM,0);
    assert(area==7u*16u&&min_y==49&&max_y==65&&min_x>=4&&max_x<=116);
    assert(fb[54][119]==pixel_swap(0x5e9f)&&fb[54][120]==pixel_swap(0x5e9f));
    reset_counts();text_region(124,49,112,"K2 ACTION:LOAD",0xffff,0,UI_MEDIUM,0);assert(!transfers);
    ui_clear(60,1);reset_counts();text_region(4,49,112,"K1 FILE:SONG0002",0xffff,0,UI_MEDIUM,0);assert(area==112u*16u);
    /* SEL progress border cannot resurrect through new browser text. */
    ui_cache_reset();ui_clear(0,240);
    ui_border(0,38,240,149,0x5e9f);ui_border(8,122,224,18,0x5e9f);
    ui_modal_clear(38,184);
    assert(!ui_box_count);
    ui_border(0,38,240,149,0x5e9f);
    text_region(6,120,228,"FOLDER",0xffff,0,1,0);
    assert(fb[122][100]==0&&fb[139][100]==0);
    ui_cache_reset();ui_clear(0,240);textline(5,"MASHINA STREAMER",0x5e9f,2);save_name("PRQJECT","  ^");
    /* K1: bordered operation label is patched, not its frame. */
    reset_counts();ui_k_option(0,47,240,"K1: LOAD",0xffff);ui_border(0,47,240,24,0x5e9f);
    assert(area<240*8&&min_y==53&&max_y==61);
    assert(fb[53][0]==pixel_swap(0x5e9f)&&fb[53][239]==pixel_swap(0x5e9f));
    /* LOAD K4: old and newly highlighted row only. */
    ui_clear(75,131);
    for(unsigned j=0;j<8;j++)textline_bg(90+j*13,"PROJECT",0xffff,j==0?0x2124:0,1);
    reset_counts();for(unsigned j=0;j<8;j++)textline_bg(90+j*13,"PROJECT",0xffff,j==1?0x2124:0,1);
    assert(transfers==2&&area==2*240*8&&min_y==90&&max_y==111);
    /* A changed text run can cross a static divider; its pixels survive. */
    ui_cache_reset();ui_clear(0,240);
    ui_border(0,38,73,48,0x5e9f);ui_border(74,38,166,24,0x5e9f);
    textline(44,"             INSTRUMENTS",0xffff,1);
    reset_counts();textline(44,"            SAMPLES",0xffff,1);
    assert(area<240*8&&min_y==44&&max_y==52);
    assert(fb[44][72]==pixel_swap(0x5e9f)&&fb[44][74]==pixel_swap(0x5e9f));
    reset_counts();textline(44,"            SAMPLES",0xffff,1);
    ui_border(0,38,73,48,0x5e9f);assert(!transfers);
    /* Explicit bottom clear invalidates status/progress, not header. */
    textline(5,"MASHINA STREAMER",0x5e9f,2);textline(226,"PROJECT SAVED",0xffff,1);
    ui_clear(186,54);reset_counts();textline(5,"MASHINA STREAMER",0x5e9f,2);assert(!transfers);
    textline(226,"PROJECT SAVED",0xffff,1);assert(transfers==1&&min_y==226&&max_y==234);
    /* Actual browser geometry: independent left/right regions can share y.
       The note is double-size and centered without repainting K2/K3. */
    ui_cache_reset();ui_clear(0,240);
    ui_border(0,38,73,48,0x5e9f);ui_border(74,38,166,24,0x5e9f);ui_border(74,62,166,24,0x5e9f);ui_border(0,86,240,117,0x5e9f);
    text_region(6,44,61,"K1 ROOT",0xffff,0,1,0);
    text_region(80,44,154,"K2 INSTRUMENTS",0xffff,0,1,0);
    text_region(80,68,154,"K3 PIANO",0xffff,0,1,0);
    text_region(6,92,228,"K4 WAV FILE",0x5e9f,0,1,0);
    text_region(1,61,71,"60",0xffff,0,2,1);
    unsigned left=73,right=0,top=86,bottom=61;
    for(unsigned j=61;j<77;j++)for(unsigned i=1;i<72;i++)if(fb[j][i]==0xffff){
        if(i<left)left=i;
        if(i>right)right=i;
        if(j<top)top=j;
        if(j>bottom)bottom=j;
    }
    assert(left+right>=70&&left+right<=74&&bottom-top>=12);
    reset_counts();text_region(1,61,71,"61",0xffff,0,2,1);assert(area==12*16&&max_x<=72&&min_y==61&&max_y==77);
    reset_counts();text_region(1,61,71,"127",0xffff,0,2,1);assert(area==71*16&&max_x==72&&min_x==1);
    reset_counts();text_region(80,44,154,"K2 INSTRUMENTS",0xffff,0,1,0);text_region(1,61,71,"127",0xffff,0,2,1);assert(!transfers);
    ui_cache_reset();ui_clear(0,240);
    text_region(1,61,71,"STREAMER",0xffff,0,1,1);
    left=73;right=0;for(unsigned j=61;j<69;j++)for(unsigned i=1;i<72;i++)if(fb[j][i]==0xffff){if(i<left)left=i;if(i>right)right=i;}
    assert(left+right>=70&&left+right<=74);
    /* Every K label uses the same six-pixel padding; the separator has a real glyph. */
    ui_cache_reset();ui_clear(0,240);reset_counts();
    ui_k_option(0,47,240,"K1: SAVE AS",0xffff);
    assert(min_x==6&&min_y==53&&max_x==234&&max_y==61);
    assert(glyph('|')!=glyph('?')&&font[glyph('|')][0]==4);
    /* HOME four cards: changing one value does not redraw its label or other cells. */
    ui_cache_reset();ui_clear(0,240);
    for(unsigned k=0;k<4;k++){
        unsigned x=(k&1u)*120,y=45+(k/2)*75;
        ui_border(x,y,120,75,0x5e9f);ui_k_option(x,y,120,"K OPTION",0xffff);
        text_region(x+6,y+30,108,"OFF",0x07e0,0,2,1);
    }
    reset_counts();text_region(6,150,108,"LITE",0x07e0,0,2,1);
    assert(min_x>=6&&max_x<=114&&min_y==150&&max_y==166);
    reset_counts();text_region(6,150,108,"LITE",0x07e0,0,2,1);assert(!transfers);
    /* Actual GLO header and six double-size rows fit in the retained cache.
       All four columns remain visible for every track. */
    ui_cache_reset();ui_clear(0,240);
    textline(5,"MASHINA STREAMER",0x5e9f,2);textline(31,"GLO 2/2 | MIXER / TUNING",0x5e9f,1);
    ui_mixer_header(0xffff,0x5e9f);
    for(unsigned i=0;i<6;i++)ui_mixer_row(i,i!=5,100,-100,-12,250,i==0,0xffff,0x5e9f,0x2124);
    textline(213,"TRANS: ST | OFFSET: MS | - = OFF",0x5e9f,1);textline(226,"READY",0xffff,1);
    reset_counts();ui_mixer_header(0xffff,0x5e9f);
    for(unsigned i=0;i<6;i++)ui_mixer_row(i,i!=5,100,-100,-12,250,i==0,0xffff,0x5e9f,0x2124);
    textline(213,"TRANS: ST | OFFSET: MS | - = OFF",0x5e9f,1);textline(226,"READY",0xffff,1);
    assert(!transfers);
    reset_counts();ui_mixer_row(0,1,99,-100,-12,250,1,0xffff,0x5e9f,0x2124);
    assert(transfers&&min_x>=48&&max_x<=96&&min_y==82&&max_y==98);
    reset_counts();ui_mixer_row(0,1,99,100,-12,250,1,0xffff,0x5e9f,0x2124);
    assert(transfers&&min_x>=96&&max_x<=144&&min_y==82&&max_y==98);
    reset_counts();ui_mixer_row(0,1,99,100,12,250,1,0xffff,0x5e9f,0x2124);
    assert(transfers&&min_x>=144&&max_x<=192&&min_y==82&&max_y==98);
    reset_counts();ui_mixer_row(0,1,99,100,12,0,1,0xffff,0x5e9f,0x2124);
    assert(transfers&&min_x>=192&&max_x<=240&&min_y==82&&max_y==98);
    reset_counts();ui_mixer_row(0,1,99,100,12,0,0,0xffff,0x5e9f,0x2124);
    ui_mixer_row(1,1,100,-100,-12,250,1,0xffff,0x5e9f,0x2124);
    assert(transfers==4&&min_y==82&&max_y==120&&area==2*240*16);
    reset_counts();ui_mixer_header(0xffff,0x5e9f);
    ui_mixer_row(0,1,99,100,12,0,0,0xffff,0x5e9f,0x2124);
    ui_mixer_row(1,1,100,-100,-12,250,1,0xffff,0x5e9f,0x2124);
    for(unsigned i=2;i<6;i++)ui_mixer_row(i,i!=5,100,-100,-12,250,0,0xffff,0x5e9f,0x2124);
    assert(!transfers);
    /* GLO 1 uses identical geometry and retained fields. MAP uses per-note trigger settings. */
    ui_cache_reset();ui_clear(0,240);
    textline(5,"MASHINA STREAMER",0x5e9f,2);textline(31,"GLO 1/2 | TRACKS",0x5e9f,1);
    ui_track_header(0,0xffff,0x5e9f);
    for(unsigned i=0;i<6;i++)ui_track_row(i,i%3,0,1,1,i==0,0xffff,0x5e9f,0x2124);
    textline(213,"PLAY: PANIC | PRESET: TRK | SELECT: PAGE",0x5e9f,1);textline(226,"MIDI READY",0xffff,1);
    reset_counts();ui_track_header(0,0xffff,0x5e9f);
    for(unsigned i=0;i<6;i++)ui_track_row(i,i%3,0,1,1,i==0,0xffff,0x5e9f,0x2124);
    textline(213,"PLAY: PANIC | PRESET: TRK | SELECT: PAGE",0x5e9f,1);textline(226,"MIDI READY",0xffff,1);
    assert(!transfers);
    reset_counts();ui_track_row(0,0,15,1,1,1,0xffff,0x5e9f,0x2124);
    assert(transfers&&min_x>=96&&max_x<=144&&min_y==82&&max_y==98);
    reset_counts();ui_track_row(0,0,15,0,1,1,0xffff,0x5e9f,0x2124);
    assert(transfers&&min_x>=144&&max_x<=192&&min_y==82&&max_y==98);
    reset_counts();ui_track_row(0,0,15,0,0,1,0xffff,0x5e9f,0x2124);assert(!transfers);
    reset_counts();ui_track_row(1,1,0,1,0,0,0xffff,0x5e9f,0x2124);
    assert(transfers&&min_x>=192&&max_x<=240&&min_y==104&&max_y==120);
    reset_counts();ui_track_row(0,0,15,0,0,0,0xffff,0x5e9f,0x2124);
    ui_track_row(1,1,0,1,0,1,0xffff,0x5e9f,0x2124);
    assert(transfers==4&&area==2*240*16);
    /* Seven performance cards + full 20 retained text regions. */
    ui_cache_reset();ui_clear(0,240);
    for(unsigned pass=0;pass<2;pass++){
        if(pass)reset_counts();
        textline(5,"MASHINA STREAMER",0x5e9f,2);
        textline(31,"GLO 4/5 | USB PERFORMANCE",0x5e9f,1);
        for(unsigned i=0;i<7;i++){
            unsigned x=i<4?(i%2)*120:(i-4)*80,y=i<4?44+(i/2)*44:150,w=i<4?120:80,h=i<4?44:40;
            ui_border(x,y,w,h,0x5e9f);
            text_region(x+6,y+5,w-12,"VALUE",0xffff,0,1,0);
            text_region(x+6,y+19,w-12,"42",0x07e0,0,2,1);
        }
        textline(137,"USB STREAM EST. (80% MONO)",0x5e9f,1);
        textline(196,"LIVE: 32 KB/S",0xffff,1);
        textline(213,"K4: RUN TEST | PLAY: LIVE MONITOR",0x5e9f,1);
        textline(226,"READY",0xffff,1);
        if(pass)assert(!transfers);
    }
    reset_counts();text_region(166,169,68,"45",0x07e0,0,2,1);
    assert(transfers&&min_x>=166&&max_x<=234&&min_y==169&&max_y==185);
    /* USB write benchmark confirmation only updates footer text regions. */
    ui_cache_reset();ui_clear(0,240);
    for(unsigned pass=0;pass<3;pass++){
        if(pass)reset_counts();
        textline(5,"MASHINA STREAMER",0x5e9f,2);textline(31,"GLO 5/5 | USB WRITE TEST",0x5e9f,1);
        for(unsigned i=0;i<4;i++){
            unsigned x=(i%2)*120,y=44+(i/2)*44;
            ui_border(x,y,120,44,0x5e9f);text_region(x+6,y+5,108,"VALUE",0xffff,0,1,0);
            text_region(x+6,y+19,108,"--",0x07e0,0,2,1);
        }
        textline(140,"2 KIB BATCHES | UP TO 2 MIB",0x5e9f,1);
        textline(156,"TEMP SPACE ONLY - NO FILE",0xffff,1);
        textline(171,"KEEP USB CONNECTED DURING TEST",0xffff,1);
        textline(196,pass?"PLAY TO CONFIRM WRITE TEST":"K4 CLOCKWISE TO ARM TEST",pass?0x07e0:0x5e9f,1);
        textline(213,pass?"K4: CANCEL | PLAY: START":"K4: ARM | PLAY: PANIC",0x5e9f,1);
        textline(226,"READY",0xffff,1);
        if(pass==1)assert(transfers&&min_y>=196&&max_y<=221);
        if(pass==2)assert(!transfers);
    }
    /* All nine FX pages share their real view key and four retained cards.
       Entering FX clears in <=8-row strips; SELECT must not clear anything. */
    unsigned view=UINT32_MAX;
    reset_counts();assert(ui_begin_view(&view,ui_view_key(FX,0)));
    assert(transfers==30&&yields==30&&area==240*240);
    textline(5,"MASHINA STREAMER",0x5e9f,2);
    for(unsigned page=0;page<9;page++){
        reset_counts();assert(!ui_begin_view(&view,ui_view_key(FX,page)));
        assert(!transfers&&!yields);
        textline(31,page==0?"FX 1/9 | T1: DRIVE":"FX OTHER",0x5e9f,1);
        for(unsigned k=0;k<4;k++){
            unsigned x=(k&1u)*120,y=45+(k/2)*75;
            ui_border(x,y,120,75,0x5e9f);
            ui_k_option(x,y,120,(page&&k==3)?"":"K OPTION",0xffff);
            text_region(x+6,y+30,108,(page&&k==3)?"":page&1?"11":"100",0x07e0,0,2,1);
        }
        if(page){assert(transfers&&min_y>=31&&max_y<=166&&area<240*240);assert(yields==transfers);}
        assert(fb[45][0]==pixel_swap(0x5e9f)&&fb[194][239]==pixel_swap(0x5e9f));
        if(page)for(unsigned y=150;y<166;y++)for(unsigned x=126;x<234;x++)assert(fb[y][x]==0);
    }
    reset_counts();assert(!ui_begin_view(&view,ui_view_key(FX,8)));
    text_region(6,75,108,"100",0x07e0,0,2,1);
    assert(!transfers&&!yields);
    ui_k_option(120,45,120,"K2 QUANTIZE",0xffff);text_region(126,75,108,"OFF",0x07e0,0,2,1);
    ui_k_option(0,120,120,"K3 LOOP SYNC",0xffff);text_region(6,150,108,"2 BAR",0x07e0,0,2,1);
    ui_k_option(120,120,120,"K4 RESET GRID",0xffff);text_region(126,150,108,"IDLE +",0x07e0,0,2,1);
    reset_counts();text_region(126,75,108,"1/16",0x07e0,0,2,1);assert(transfers&&min_x>=126&&max_x<=234&&min_y==75&&max_y==91);
    reset_counts();text_region(126,75,108,"1/16",0x07e0,0,2,1);assert(!transfers);
    textline(201,"BAR 1:1 Q:1 W:0 X:0 R:0",0xffff,1);
    reset_counts();textline(201,"BAR 1:2 Q:0 W:0 X:0 R:0",0xffff,1);assert(transfers&&min_y==201&&max_y==209);
    reset_counts();assert(ui_begin_view(&view,ui_view_key(GLO,0)));assert(transfers==30&&yields==30);
    assert(ui_view_key(GLO,0)!=ui_view_key(GLO,1));
    /* SELECT is directional and never wraps for HOME, GLO or FX.
       The return value is the firmware's dirty/redraw condition. */
    const unsigned pages[]={2,5,9};
    for(unsigned s=0;s<3;s++){
        unsigned p=0,n=pages[s];
        assert(!ui_page_turn(&p,-1,n)&&p==0);
        assert(!ui_page_turn(&p,0,n)&&p==0);
        for(unsigned i=1;i<n;i++)assert(ui_page_turn(&p,1,n)&&p==i);
        assert(!ui_page_turn(&p,1,n)&&p==n-1);
        assert(!ui_page_turn(&p,127,n)&&p==n-1);
        for(unsigned i=n-1;i>0;i--)assert(ui_page_turn(&p,-1,n)&&p==i-1);
        assert(!ui_page_turn(&p,-127,n)&&p==0);
    }
    /* EDIT waveform state shares only unused text slots, survives a view
       reset, and updates only the affected marker columns. */
    ui_edit_mode_set(1);
    mw_wav w={.data_offset=44,.data_bytes=22400,.sample_rate=44100,.channels=1,.bits=16};assert(!se_init(&editor,&w));
    assert(ui_begin_view(&view,ui_view_key(EDIT,0)));
    assert(editor.valid&&editor.end==11200);
    for(unsigned c=0;c<SE_COLS;c++){editor.peak[c][0]=-50;editor.peak[c][1]=70;}
    ui_edit_wave(&editor);
    reset_counts();ui_edit_wave(&editor);assert(!transfers);
    assert(se_marker(&editor,0,1));
    reset_counts();ui_edit_wave(&editor);
    assert(transfers&&min_x==EDIT_X&&max_x==EDIT_X+4&&min_y==EDIT_Y&&max_y==EDIT_Y+EDIT_H);
    assert(fb[EDIT_Y][EDIT_X+2]==pixel_swap(0xffe0));
    reset_counts();ui_edit_wave(&editor);assert(!transfers);
    assert(se_zoom(&editor,1));reset_counts();ui_edit_wave(&editor);
    assert(area==SE_COLS*2u*EDIT_H&&min_y==EDIT_Y&&max_y==EDIT_Y+EDIT_H);
    /* EDIT detail pages reuse the waveform and four bordered cells. */
    ui_edit_cell(0,"K1 GAIN","100%");ui_edit_cell(1,"K2 FADE IN","0 MS");
    ui_edit_cell(2,"K3 FADE OUT","0 MS");ui_edit_cell(3,"K4 REVERSE","OFF");
    reset_counts();ui_edit_cell(0,"K1 GAIN","105%");
    assert(transfers&&min_y==164&&max_y==172&&min_x>=6&&max_x<=114);
    reset_counts();ui_edit_cell(0,"K1 GAIN","105%");ui_edit_wave(&editor);assert(!transfers);
    uint32_t chop_edges[]={editor.start,editor.view+1500,editor.end};sc_chop chops={.count=2,.capacity=3,.edge=chop_edges};
    reset_counts();ui_edit_wave_marks(&editor,&chops,-1);
    assert(area==2u*EDIT_H&&min_y==EDIT_Y&&max_y==EDIT_Y+EDIT_H);
    reset_counts();ui_edit_wave_marks(&editor,&chops,-1);assert(!transfers);
    chops.edge[1]+=50;reset_counts();ui_edit_wave_marks(&editor,&chops,-1);
    assert(area==4u*EDIT_H&&max_x-min_x==4);
    reset_counts();ui_edit_wave(&editor);assert(area==2u*EDIT_H);
    reset_counts();ui_edit_wave_marks(&editor,0,10);assert(area==2u*EDIT_H);
    reset_counts();ui_edit_wave_marks(&editor,0,11);assert(area==4u*EDIT_H);
    assert(fb[EDIT_Y][EDIT_X+22]==pixel_swap(0xf81f));
    reset_counts();ui_edit_wave_marks(&editor,0,11);assert(!transfers);
    editor.loop.start=editor.view+100;editor.loop.end=editor.view+1500;
    ui_edit_loop_wave(&editor);reset_counts();ui_edit_loop_wave(&editor);assert(!transfers);
    editor.loop.end+=50;reset_counts();ui_edit_loop_wave(&editor);
    assert(area==4u*EDIT_H&&max_x-min_x==4);
    ui_edit_cell(3,"K4 LOOP/TAIL","TAIL OFF");
    reset_counts();ui_edit_cell(3,"K4 LOOP/TAIL","TAIL ON");
    assert(transfers&&min_x>=126&&max_x<=234&&min_y==194&&max_y==202);
    reset_counts();ui_edit_cell(3,"K4 LOOP/TAIL","TAIL ON");ui_edit_loop_wave(&editor);assert(!transfers);
    unsigned editpage=0;assert(!ui_page_turn(&editpage,-1,5));
    for(unsigned i=1;i<5;i++)assert(ui_page_turn(&editpage,1,5)&&editpage==i);
    assert(!ui_page_turn(&editpage,1,5));assert(ui_page_turn(&editpage,-1,5)&&editpage==3);
    ui_edit_mode_set(0);
    /* Actual REC live-field helpers: zero transfers while unchanged; meter
       segment and duration digit edits are small and yield after each stripe. */
    assert(ui_begin_view(&view,ui_view_key(REC,0)));
    ui_record_time(0,0x07e0);
    unsigned meter=0;reset_counts();ui_record_time(0,0x07e0);
    assert(!transfers&&!ui_record_meter_step(&meter,0,0x07e0,0xf800,0x2124));
    reset_counts();assert(ui_record_meter_step(&meter,2,0x07e0,0xf800,0x2124));
    assert(meter==1&&transfers==1&&yields==1&&area==12*8&&min_x==8&&min_y==145);
    reset_counts();assert(ui_record_meter_step(&meter,0,0x07e0,0xf800,0x2124));
    assert(!meter&&transfers==1&&area==12*8);
    reset_counts();ui_record_time(1,0x07e0);
    assert(transfers==2&&yields==2&&area==12*16&&min_x==210&&max_x==222&&min_y==186&&max_y==202);
    /* Full two-page REC layout fits the retained cache; after filling all
       fields, a single knob edit must not evict unrelated text fields. */
    textline(5,"MASHINA STREAMER",0x5e9f,2);textline(31,"REC 1/2",0x5e9f,1);
    for(unsigned k=0;k<4;k++){
        unsigned x=(k&1u)*120u,y=44u+(k/2u)*42u;
        ui_border(x,y,120,42,0x5e9f);ui_k_option(x,y,120,"K SETTING",0xffff);
        text_region(x+6,y+19,108,"OFF",0x07e0,0,2,1);
    }
    textline(130,"INPUT LEVEL",0x5e9f,1);ui_border(5,142,230,14,0x5e9f);
    textline(156,"",0x5e9f,1);textline(164,"FILE: REC001.WAV",0xffff,1);
    textline(175,"",0x5e9f,1);text_region(6,186,84,"USB/FAT32",0x5e9f,0,1,0);
    textline(202,"",0x5e9f,1);textline(213,"REC: START/STOP",0x5e9f,1);textline(226,"READY",0xffff,1);
    assert(!ui_evict);reset_counts();text_region(6,63,108,"ON",0x07e0,0,2,1);
    assert(transfers&&min_x>=6&&max_x<=114&&min_y==63&&max_y==79);
    reset_counts();ui_record_time(1,0x07e0);textline(226,"READY",0xffff,1);assert(!transfers&&!ui_evict);
    puts("REC meter and elapsed time retained patch PASS");
    /* SEQ lane overview: no static retransfer and one glyph per edited step. */
    static sq_bank sequence;
    sequence.length[0][0]=64;
    ui_cache_reset();ui_clear(0,240);
    ui_seq_overview(&sequence,0,0,0xffff);
    reset_counts();ui_seq_overview(&sequence,0,0,0xffff);assert(!transfers);
    sequence.head[0][0][18]=1;
    reset_counts();ui_seq_overview(&sequence,0,0,0xffff);
    assert(transfers==1&&area==6u*8u&&min_y==156&&max_y==164);
    reset_counts();ui_seq_overview(&sequence,0,0,0xffff);assert(!transfers);
    puts("SEQ overview retained single-step patch PASS");
    /* Piano-roll note bodies cross batches; cursor and playhead changes
       patch cells only and unchanged frames transmit nothing. */
    memset(&sequence,0,sizeof sequence);sequence.length[0][0]=32;
    sequence.head[0][0][14]=1;sequence.event[0]=(sq_note){.note=60,.velocity=100,.duration=4,.next=2};
    sequence.event[1]=(sq_note){.note=64,.velocity=80,.duration=2};
    ui_roll_reset();reset_counts();ui_piano_roll(&sequence,0,0,14,60,UINT32_MAX,0,0,4,16);
    assert((roll_old[11][14]&3u)==1u&&(roll_old[11][15]&3u)==2u&&(roll_old[7][14]&3u)==1u);
    reset_counts();ui_piano_roll(&sequence,0,0,14,60,UINT32_MAX,0,0,4,16);assert(!transfers);
    reset_counts();ui_piano_roll(&sequence,0,0,15,60,UINT32_MAX,0,0,4,16);assert(transfers==2&&area==2*ROLL_W*ROLL_H);
    reset_counts();ui_piano_roll(&sequence,0,0,16,60,UINT32_MAX,0,0,4,16);assert((roll_old[11][0]&3u)==2u&&(roll_old[11][1]&3u)==2u);
    reset_counts();ui_piano_roll(&sequence,0,0,16,60,16,0,0,4,16);assert(transfers==ROLL_ROWS);
    reset_counts();ui_piano_roll(&sequence,0,0,16,60,16,0,0,4,16);assert(!transfers);
    reset_counts();ui_piano_roll(&sequence,0,0,16,60,16,0,0,2,14);assert((roll_old[0][0]&32u)&&!(roll_old[0][0]&64u)&&(roll_old[0][12]&64u));
    reset_counts();ui_piano_roll(&sequence,0,0,16,60,16,0,0,2,14);assert(!transfers);
    puts("piano roll: polyphony, long note across viewport, cursor/playhead local patches PASS");
    puts("display retained FX pages, bounded transfers, clamped SELECT and dirty-region checks PASS");
        /* Matrix cells change only their fixed 16-pixel region, even when the
       preceding view was a different page or a merged multi row. */
    ui_cache_reset();matrix_display_reset();ui_clear(0,240);
    matrix_cell(1,1,21,28,"DRUM",0xffff,MATRIX_SINGLE,0);
    matrix_cell(1,2,49,28,"BASS",0xffff,MATRIX_SINGLE,0);
    reset_counts();matrix_cell(1,1,21,28,"DRUM",0xffff,MATRIX_SINGLE,0);
    assert(!transfers);
    matrix_cell(1,2,49,28,"BASS",0xffff,0xf800,0);
    assert(transfers==2&&area==28*16&&min_x==49&&max_x==77&&min_y==70&&max_y==86);
    reset_counts();matrix_cell(1,1,21,28,"MULT",0,MATRIX_MULTI,0);
    matrix_cell(1,2,49,28,"I //",0,MATRIX_MULTI,0);
    assert(transfers==4&&area==56*16&&min_x==21&&max_x==77);
    matrix_display_reset();reset_counts();matrix_cell(1,1,21,28,"MULT",0,MATRIX_MULTI,0);
    assert(transfers==2);
    reset_counts();matrix_cell(1,1,21,28,"MULT",0,MATRIX_MULTI,1);assert(transfers==3&&area==28*17);
    reset_counts();matrix_cell(1,1,21,28,"MULT",0,MATRIX_MULTI,1);assert(!transfers);
    /* Mutually exclusive cache owner changes invalidate the new view. */
    reset_counts();ui_piano_roll(&sequence,0,0,16,60,16,0,0,2,14);assert(transfers);
    reset_counts();matrix_cell(1,1,21,28,"MULT",0,MATRIX_MULTI,1);assert(transfers==3);
    reset_counts();matrix_cell(1,1,21,28,"MULT",0,MATRIX_MULTI,1);assert(!transfers);
    puts("matrix fixed cells, conflict, merged-row and shared cache ownership PASS");
return 0;
}
