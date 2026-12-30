/* SPDX-License-Identifier: GPL-3.0-only */
#include "usb_perf.h"
void up_add(up_stats *s,uint32_t us){
    if(!us)us=1;
    if(s->count==UINT32_MAX||s->total_us>UINT32_MAX-us)return;
    s->count++;s->total_us+=us;if(us>s->peak_us)s->peak_us=us;
}
up_result up_result_of(const up_stats *s,uint32_t wall_us){
    up_result r={0};if(!s->count)return r;
    r.avg_us=s->total_us/s->count;r.peak_us=s->peak_us;
    /* 512 bytes per successful physical command, decimal KB/s.
       Bounded count per benchmark/window; 512000/count product fits. */
    if(wall_us&&s->count<=UINT32_MAX/512000u)r.kbps=s->count*512000u/wall_us;
    return r;
}
int up_run(uint32_t first,uint32_t end,unsigned interleaved,up_read_fn read,up_ticks_fn ticks,void *ctx,unsigned ticks_per_us,up_result *out){
    *out=(up_result){0};
    if(end<=first||end-first<UP_READS||!read||!ticks||!ticks_per_us)return -1;
    uint32_t stride=(end-first)/UP_WAYS,begin=ticks(ctx);up_stats s={0};
    for(unsigned i=0;i<UP_READS;i++){
        uint32_t lba=first+(interleaved?(i%UP_WAYS)*stride+i/UP_WAYS:i);
        uint32_t start=ticks(ctx);if(read(ctx,lba))return -1;
        up_add(&s,(ticks(ctx)-start)/ticks_per_us);
        /* A slow but healthy device may exceed the test budget; do not
           abandon an in-flight BOT transaction or classify it as removal. */
        if((ticks(ctx)-begin)/ticks_per_us>10000000u)return -2;
    }
    *out=up_result_of(&s,(ticks(ctx)-begin)/ticks_per_us);
    return 0;
}
unsigned up_capacity(unsigned kbps,unsigned rate){
    /* Theoretical I/O budget, 80% of measured interleaved throughput.
       PCM16 mono, not a guarantee of real polyphony. */
    if(!rate)return 0;
    if(kbps>100000u)kbps=100000u;
    return (kbps*400u)/rate;
}
