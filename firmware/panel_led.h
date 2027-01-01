/* SPDX-License-Identifier: GPL-3.0-only
 * Button coordinates from MASHINA/Felucca fm1_input.h/panel.c
 * Copyright (C) 2026 Leo Kuroshita, Hügelton Instruments.
 * Buttons and physical note-key LEDs share the same bounded slices.
 */
#ifndef STREAMER_PANEL_LED_H
#define STREAMER_PANEL_LED_H
#include <stdint.h>
#include "keyboard.h"
enum {LED_OCT_DOWN=0,LED_OCT_UP=1,LED_FX=2,LED_SEL=3,LED_ENV=4,LED_LFO=5,LED_EDIT=6,LED_GLO=7,LED_HOME=8,LED_SAVE=9,LED_ARP=10,LED_SEQ=11,LED_PLAY=12,LED_REC=13};
#define LED_BIT(id) (1u<<(id))
/* PA5/PA6/PA8 key rows map to LED outputs PA9/PA10/PH9 respectively.
   PA7 and the remaining PA6/PA8 positions are piano keys. */
static inline unsigned panel_led_rows(unsigned col,unsigned buttons){
    static const int8_t pa5[11]={5,11,4,10,3,9,2,8,-1,-1,-1};
    static const int8_t pa6[11]={-1,-1,-1,-1,-1,-1,-1,13,7,6,12};
    if(col>=11)return 0;
    unsigned mask=0;
    if(pa5[col]>=0&&(buttons&LED_BIT(pa5[col])))mask|=2u;
    if(pa6[col]>=0&&(buttons&LED_BIT(pa6[col])))mask|=4u;
    if(col<2&&(buttons&LED_BIT(col)))mask|=16u;
    return mask;
}
/* The driver blanks between these short slices; the requested total on-time
   is unchanged. Never hold a row on over an unbounded high-priority IRQ. */
#define PANEL_LED_SLICE_US 6u
typedef void (*panel_led_emit_fn)(unsigned rows,unsigned us);
static inline void panel_led_emit_mask(unsigned col,unsigned active,unsigned dim_us,uint32_t notes,uint32_t note_dim,panel_led_emit_fn emit){
    unsigned dim=panel_led_rows(col,0x3fffu)|kb_col_leds(col,note_dim);
    unsigned bright=panel_led_rows(col,active)|kb_col_leds(col,notes);
    if(!dim&&!bright)return;
    if(dim_us>PANEL_LED_SLICE_US)dim_us=PANEL_LED_SLICE_US;
    if(dim_us&&dim)emit(dim,dim_us);
    unsigned left=bright?32u-dim_us:0u;
    while(left){
        unsigned us=left>PANEL_LED_SLICE_US?PANEL_LED_SLICE_US:left;
        emit(bright,us);left-=us;
    }
}
static inline void panel_led_emit(unsigned col,unsigned active,unsigned dim_us,uint32_t notes,panel_led_emit_fn emit){panel_led_emit_mask(col,active,dim_us,notes,KB_MASK,emit);}
#endif
