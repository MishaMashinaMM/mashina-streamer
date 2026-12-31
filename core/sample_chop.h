/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAM_SAMPLE_CHOP_H
#define STREAM_SAMPLE_CHOP_H
#include "sample_edit.h"
#define SC_MAX 32u
enum {SC_MANUAL,SC_EQUAL,SC_SILENCE,SC_TRANSIENT,SC_LAZY};
typedef struct {
    uint32_t edge[SC_MAX+1]; /* contiguous half-open regions */
    unsigned count;          /* slices, 1..32 */
} sc_chop;
void sc_reset(sc_chop *c,uint32_t start,uint32_t end);
int sc_valid(const sc_chop *c,uint32_t start,uint32_t end);
int sc_add(sc_chop *c,uint32_t frame);
int sc_remove(sc_chop *c,unsigned index);
int sc_move(sc_chop *c,unsigned index,uint32_t frame);
int sc_equal(sc_chop *c,unsigned count);
/* Exact sequential peak detection over 5 ms windows. Silence onset requires
   quiet >=40 ms; transient onset requires rising 2x envelope, spaced >=40 ms.
   Threshold is linear PCM magnitude; preserve original audio and boundaries. */
int sc_detect_gap(sc_chop *,const se_edit *,mw_read_at_fn,void *,unsigned,unsigned,unsigned);
int sc_detect(sc_chop *c,const se_edit *edit,mw_read_at_fn read,void *ctx,unsigned mode,unsigned threshold);
#endif
