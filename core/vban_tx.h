/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_VBAN_TX_H
#define STREAMER_VBAN_TX_H
#include "vban.h"
/* Research sender: exactly the FM1 final mix, 44.1 kHz stereo PCM16.
   One packet = two 128-frame DMA halves, ~5.805 ms. No USB/radio in producer. */
#define VB_TX_HALF 128u
#define VB_TX_RING 8u
#define VB_TX_PACKET (VB_HEADER+VB_MAX_PCM)
typedef struct {
    uint8_t packets[VB_TX_RING][VB_TX_PACKET];
    volatile uint32_t wr,rd,fault;
    uint32_t sequence;
    unsigned half;
} vb_tx;
void vb_tx_init(vb_tx *,uint32_t sequence);
/* Audio-owned single producer; signed 24-bit stereo words. Full queue latches
   failure before overwriting any accepted data. Do not restart in IRQ. */
int vb_tx_push_half(vb_tx *,const int32_t pcm[VB_TX_HALF*2]);
/* Foreground single consumer. Pointer remains valid until consume. */
const uint8_t *vb_tx_peek(const vb_tx *);
int vb_tx_consume(vb_tx *);
#endif
