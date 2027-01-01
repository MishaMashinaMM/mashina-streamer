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
            s[2u*j]=step>=bank->length[pattern][track]?' ':bank->head[pattern][track][step]?'X':'.';
            s[2u*j+1u]=' ';
        }
        s[32]=0;text_region(12,142+row*14u,216,s,color,0,1,1);
    }
}
#endif
