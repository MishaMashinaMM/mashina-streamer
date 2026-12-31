/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_SEL_IDLE_H
#define STREAMER_SEL_IDLE_H
#include <stdint.h>
/* The MIDI-ready render gate is not a busy flag. Active voices, preview,
   pending note events, exclusive owners and audible DMA data are. The
   caller evaluates this while masking audio IRQ before acquiring USB. */
static inline int sel_usb_idle(unsigned buffering,unsigned recording,unsigned preview,
                               unsigned voices,unsigned pending,const volatile int32_t *audio,unsigned words){
    if(buffering||recording||preview||voices||pending)return 0;
    for(unsigned i=0;i<words;i++)if(audio[i]>256||audio[i]< -256)return 0;
    return 1;
}
#endif
