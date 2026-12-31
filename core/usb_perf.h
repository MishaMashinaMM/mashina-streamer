/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_USB_PERF_H
#define STREAMER_USB_PERF_H
#include <stdint.h>
#include "fat32.h"
#define UP_READS 96u
#define UP_WAYS 6u
#define UP_WRITE_BUDGET_US 15000000u
typedef struct {uint32_t count,total_us,peak_us;} up_stats;
typedef struct {uint32_t kbps,avg_us,peak_us;} up_result;
typedef struct {up_result io;uint32_t bytes;} up_write_result;
typedef int (*up_read_fn)(void *,uint32_t);
typedef uint32_t (*up_ticks_fn)(void *);
void up_add(up_stats *s,uint32_t us);
up_result up_result_of(const up_stats *s,uint32_t wall_us);
int up_run(uint32_t first,uint32_t end,unsigned interleaved,up_read_fn read,up_ticks_fn ticks,void *ctx,unsigned ticks_per_us,up_result *out);
/* Scratch writer is already reserved and set to deferred verification.
   Fill whole 2 KiB batches. 0=complete, 1=time budget (terminal boundary),
   -1=failure. The caller must verify+discard before displaying the result. */
int up_write_run(mf_record *r,uint8_t *scratch,up_ticks_fn ticks,void *ctx,unsigned ticks_per_us,
                 mf_verify_progress_fn progress,up_write_result *out);
unsigned up_capacity(unsigned kbps,unsigned rate);
#endif
