/* SPDX-License-Identifier: GPL-3.0-only
 * Matrix coordinates / default panel mapping from MASHINA/Felucca
 * firmware/hal/fm1_input.h and firmware/src/panel.c, revision
 * 730eaceb81f57020c2ff81fcc1db261e4b4305d3.
 * Copyright (C) 2026 Leo Kuroshita, Huegelton Instruments.
 */
#include "panel_led.h"
#define PA(off) (*(volatile uint32_t *)(0x50000u+(off)))
#define PB(off) (*(volatile uint32_t *)(0x50040u+(off)))
#define PH(off) (*(volatile uint32_t *)(0x501c0u+(off)))
#define KEY_PLAY 1u
#define KEY_PREV 2u
#define KEY_NEXT 4u
#define KEY_HOME 8u
#define KEY_SEL 16u
#define KEY_ENV 32u
#define KEY_SAVE 64u
#define KEY_GLO 128u
#define KEY_FX 256u
#define KEY_LFO 512u
#define KEY_REC 1024u
#define KEY_EDIT 2048u
#define KEY_ARP (1u<<16) /* PA5 column 3 */
#define KEY_SEQ (1u<<14) /* verified matrix button 11, PA5 column 1 */
static volatile unsigned led_dim_us=3;
static void pa_level(unsigned pin,int high){if(high)PA(0)|=1u<<pin;else PA(0)&=~(1u<<pin);}
static void key_init(void){
    const uint32_t outs=(1u<<1)|(1u<<3)|(1u<<4)|(1u<<9)|(1u<<10),in=(1u<<0)|(1u<<5)|(1u<<6)|(1u<<7)|(1u<<8);
    PA(0)&=~outs;PA(8)&=~outs;PA(8)|=in;PA(12)|=in;PA(16)|=in;PA(20)&=~in;
    PH(0)&=~((1u<<6)|(1u<<9));PH(8)&=~((1u<<6)|(1u<<9));
    /* Verified MASHINA LED output configuration, never change input rows. */
    const uint32_t al=(1u<<9)|(1u<<10),hl=(1u<<6)|(1u<<9);
    PA(12)|=al;PA(24)|=al;PA(28)|=al;
    PH(12)|=hl;PH(24)|=hl;PH(28)|=hl;
    PB(8)|=1u<<7;PB(12)|=1u<<7;PB(16)|=1u<<7;PB(20)&=~(1u<<7);
}
static void shift(uint16_t word){for(int i=15;i>=0;i--){pa_level(4,(word>>i)&1);pa_level(3,1);__asm__ volatile("csync" ::: "memory");pa_level(3,0);}pa_level(1,1);__asm__ volatile("csync" ::: "memory");pa_level(1,0);}
static void led_lines(unsigned rows){
    PA(0)=(PA(0)&~((1u<<9)|(1u<<10)))|((rows&6u)<<8);
    PH(0)=(PH(0)&~((1u<<6)|(1u<<9)))|((rows&8u)<<3)|((rows&16u)<<5);
}
/* Only ALNK0 can preempt this panel IRQ. Mask that one source during a
   <=6us light slice, not the scan/settle/shift, and do not ACK pending
   audio events here. Restore the original enable/priority word with the
   LEDs already blank, including the pre-IRQ startup scan. */
static void led_slice(unsigned rows,unsigned us){
    uint32_t saved=FM1_ICFG(FM1_IRQ_ALNK0);
    fm1_irq_mask(FM1_IRQ_ALNK0);
    __asm__ volatile("csync" ::: "memory");
    led_lines(rows);fm1_delay_us(us);led_lines(0);
    __asm__ volatile("csync" ::: "memory");
    FM1_ICFG(FM1_IRQ_ALNK0)=saved;
    __asm__ volatile("csync" ::: "memory");
}
static volatile uint32_t live_note_mode,live_note_dim;
static void led_pulse(unsigned col,unsigned active,uint32_t notes){
    if(live_note_mode)panel_led_emit_mask(col,active,led_dim_us?led_dim_us:3u,notes,live_note_dim,led_slice);
    else panel_led_emit(col,active,led_dim_us,notes,led_slice);
}
static unsigned keys_scan(unsigned *enc,unsigned k[6],unsigned scan_knobs,unsigned active,uint32_t active_notes,uint32_t *raw_notes){
    unsigned a[11]={0},b[2]={0};
    /* Three shared PLAY/SELECT/PRESETS columns, followed by the full panel scan. */
    shift(0xf7feu);fm1_delay_us(10);a[0]=~PA(4);b[0]=~PB(4);led_pulse(0,active,active_notes);
    shift(0xeffdu);fm1_delay_us(10);a[1]=~PA(4);b[1]=~PB(4);led_pulse(1,active,active_notes);
    shift(0xfbffu);fm1_delay_us(10);a[10]=~PA(4);led_pulse(10,active,active_notes);
    *enc=((a[0]&1u)<<1)|(a[1]&1u);
    unsigned keys=(a[10]&(1u<<6)?KEY_PLAY:0)|(a[0]&(1u<<8)?KEY_PREV:0)|(a[1]&(1u<<8)?KEY_NEXT:0);
    if(scan_knobs){
        for(unsigned c=2;c<=9;c++){shift((uint16_t)(0xffffu^(1u<<c)));fm1_delay_us(10);a[c]=~PA(4);led_pulse(c,active,active_notes);}
        /* K1 PA5 cols 8/9; K2 PA0 8/9; K3 PA0 6/7; K4 PA0 4/5; PRESETS PB7 0/1. */
        k[0]=((a[8]>>4)&2u)|((a[9]>>5)&1u);k[1]=((a[8]&1u)<<1)|(a[9]&1u);
        k[2]=((a[6]&1u)<<1)|(a[7]&1u);k[3]=((a[4]&1u)<<1)|(a[5]&1u);
        k[4]=((b[0]>>6)&2u)|((b[1]>>7)&1u);
        k[5]=((a[2]&1u)<<1)|(a[3]&1u); /* ALGORITHM, verified PA0 cols 2/3 */
        if(a[7]&(1u<<5))keys|=KEY_HOME;
        if(a[4]&(1u<<5))keys|=KEY_SEL; /* printed SCL/SEL role */
        if(a[2]&(1u<<5))keys|=KEY_ENV;
        if(a[3]&(1u<<5))keys|=KEY_ARP;
        if(a[5]&(1u<<5))keys|=KEY_SAVE;
        if(a[8]&(1u<<6))keys|=KEY_GLO;
        if(a[9]&(1u<<6))keys|=KEY_EDIT;
        if(a[6]&(1u<<5))keys|=KEY_FX;
        if(a[0]&(1u<<5))keys|=KEY_LFO;
        if(a[1]&(1u<<5))keys|=KEY_SEQ;
        if(a[7]&(1u<<6))keys|=KEY_REC;
    }else{
        /* Light-only columns: no input settle/read or encoder work while armed.
           Blank between every latch; shared bounded LED rows. */
        for(unsigned c=2;c<=9;c++){shift((uint16_t)(0xffffu^(1u<<c)));led_pulse(c,active,active_notes);}
    }
    *raw_notes=0;
    if(scan_knobs)for(unsigned c=0;c<11;c++)*raw_notes|=kb_col_keys(c,a[c]);
    led_lines(0);shift(0xffffu);return keys;
}
