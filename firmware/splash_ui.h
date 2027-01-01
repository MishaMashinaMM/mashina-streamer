/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAM_SPLASH_UI_H
#define STREAM_SPLASH_UI_H

#define STREAMER_VERSION "V0.19.0"
#define SPLASH_MS 3000u
#define SPLASH_FRAME_MS 75u /* 40 frames in two 1.5 s cycles */
#define SPLASH_FRAMES (SPLASH_MS/SPLASH_FRAME_MS)
#define SPLASH_X 12u
#define SPLASH_W 216u
#define SPLASH_Y 116u
#define SPLASH_H 56u
#define SPLASH_BARS (SPLASH_W/3u)

/* Irregular fixed waveform profile. Invert every height over a shared
 * triangular phase; the bar centres and X positions never move. */
static const uint8_t splash_profile[SPLASH_BARS]={
    2,7,13,19,8,3,11,22,16,5,9,17,25,14,4,8,20,23,
    12,3,7,15,21,10,2,6,12,26,19,8,4,14,23,16,5,9,
    18,26,12,3,8,21,24,10,5,14,19,7,2,11,25,17,6,13,
    22,9,3,16,23,11,5,18,25,13,4,9,20,16,6,11,8,2
};
static unsigned splash_height(unsigned bar,unsigned frame){
    unsigned phase=frame%20u;
    if(phase>10u)phase=20u-phase;
    unsigned base=splash_profile[bar];
    return 1u+(base*(10u-phase)+(28u-base)*phase+5u)/10u;
}
/* Clock-relative frame index; unsigned subtraction tolerates TIMER4 wrap.
 * The terminal index means HOME is due, never draw a 41st frame. */
static unsigned splash_frame_at(uint32_t now,uint32_t start,uint32_t ticks_ms){
    uint32_t elapsed=now-start;
    if(elapsed>=SPLASH_MS*ticks_ms)return SPLASH_FRAMES;
    return elapsed/(SPLASH_FRAME_MS*ticks_ms);
}
/* Reuse text renderer's DMA-safe 8-row strip. Only this rectangle changes;
 * no framebuffer, no saved frames, no per-frame static text transfer. */
static void splash_wave(unsigned frame){
    for(unsigned band=0;band<SPLASH_H;band+=8u){
        lcd_sync();
        memset(rowpixels,0,SPLASH_W*8u*sizeof *rowpixels);
        for(unsigned b=0;b<SPLASH_BARS;b++){
            unsigned h=splash_height(b,frame);
            unsigned top=SPLASH_H/2u-h,bottom=SPLASH_H/2u+h;
            unsigned first=top>band?top:band,last=bottom<band+8u?bottom:band+8u;
            for(unsigned y=first;y<last;y++){
                unsigned i=(y-band)*SPLASH_W+3u*b;
                rowpixels[i]=rowpixels[i+1u]=0xffffu;
            }
        }
        lcd_blit(SPLASH_X,SPLASH_Y+band,SPLASH_W,8u,rowpixels);
    }
    lcd_sync();
}
static void splash_draw(void){
    ui_cache_reset();
    /* LCD init has already cleared the screen. */
    text_region(12,36,216,"MASHINA",0xffff,0,2,0);
    lcd_fill(12,59,216,1,0xffff);
    text_region(0,72,240,"STREAMER",0xffff,0,4,1);
    splash_wave(0);
    text_region(0,185,240,"USB STREAMING SAMPLER",0xffff,0,1,1);
    lcd_fill(12,204,216,1,0xffff);
    text_region(12,216,72,"FM-1",0xffff,0,1,0);
    text_region(186,216,42,STREAMER_VERSION,0xffff,0,1,0);
    lcd_sync();
}
#endif
