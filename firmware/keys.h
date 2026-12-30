/* SPDX-License-Identifier: GPL-3.0-only
 * Matrix coordinates / default panel mapping from MASHINA/Felucca
 * firmware/hal/fm1_input.h and firmware/src/panel.c, revision
 * 730eaceb81f57020c2ff81fcc1db261e4b4305d3.
 * Copyright (C) 2026 Leo Kuroshita, Huegelton Instruments.
 */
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
static void pa_level(unsigned pin,int high){if(high)PA(0)|=1u<<pin;else PA(0)&=~(1u<<pin);}
static void key_init(void){
    const uint32_t outs=(1u<<1)|(1u<<3)|(1u<<4)|(1u<<9)|(1u<<10),in=(1u<<0)|(1u<<5)|(1u<<6)|(1u<<8);
    PA(0)&=~outs;PA(8)&=~outs;PA(8)|=in;PA(12)|=in;PA(16)|=in;PA(20)&=~in;
    PH(0)&=~((1u<<6)|(1u<<9));PH(8)&=~((1u<<6)|(1u<<9));
    PB(8)|=1u<<7;PB(12)|=1u<<7;PB(16)|=1u<<7;PB(20)&=~(1u<<7);
}
static void shift(uint16_t word){for(int i=15;i>=0;i--){pa_level(4,(word>>i)&1);pa_level(3,1);__asm__ volatile("csync" ::: "memory");pa_level(3,0);}pa_level(1,1);__asm__ volatile("csync" ::: "memory");pa_level(1,0);}
static unsigned keys_scan(unsigned *enc,unsigned k[5],unsigned scan_knobs){
    unsigned a[11]={0},b[2]={0};
    /* Keep the verified three-column armed scan; no full-matrix scan in performance. */
    shift(0xf7feu);fm1_delay_us(10);a[0]=~PA(4);b[0]=~PB(4);
    shift(0xeffdu);fm1_delay_us(10);a[1]=~PA(4);b[1]=~PB(4);
    shift(0xfbffu);fm1_delay_us(10);a[10]=~PA(4);
    *enc=((a[0]&1u)<<1)|(a[1]&1u);
    unsigned keys=(a[10]&(1u<<6)?KEY_PLAY:0)|(a[0]&(1u<<8)?KEY_PREV:0)|(a[1]&(1u<<8)?KEY_NEXT:0);
    if(scan_knobs){
        for(unsigned c=2;c<=9;c++){shift((uint16_t)(0xffffu^(1u<<c)));fm1_delay_us(10);a[c]=~PA(4);}
        /* K1 PA5 cols 8/9; K2 PA0 8/9; K3 PA0 6/7; K4 PA0 4/5; PRESETS PB7 0/1. */
        k[0]=((a[8]>>4)&2u)|((a[9]>>5)&1u);k[1]=((a[8]&1u)<<1)|(a[9]&1u);
        k[2]=((a[6]&1u)<<1)|(a[7]&1u);k[3]=((a[4]&1u)<<1)|(a[5]&1u);
        k[4]=((b[0]>>6)&2u)|((b[1]>>7)&1u);
        if(a[7]&(1u<<5))keys|=KEY_HOME;
        if(a[4]&(1u<<5))keys|=KEY_SEL; /* printed SCL/SEL role */
        if(a[2]&(1u<<5))keys|=KEY_ENV;
        if(a[5]&(1u<<5))keys|=KEY_SAVE;
    }
    shift(0xffffu);return keys;
}
