/* SPDX-License-Identifier: GPL-3.0-only */
#include "usb_perf.h"
void up_add(up_stats *s,uint32_t us){
    if(!us)us=1;
    if(s->count==UINT32_MAX||s->total_us>UINT32_MAX-us)return;
    s->count++;s->total_us+=us;if(us>s->peak_us)s->peak_us=us;
}
static up_result result_bytes(const up_stats *s,uint32_t wall_us,uint32_t bytes){
    up_result r={0};if(!s->count)return r;
    r.avg_us=s->total_us/s->count;r.peak_us=s->peak_us;
    /* Decimal KB/s. Bounded test sizes keep multiplication in 32 bits. */
    if(wall_us&&s->count<=UINT32_MAX/(bytes*1000u))r.kbps=s->count*(bytes*1000u)/wall_us;
    return r;
}
up_result up_result_of(const up_stats *s,uint32_t wall_us){return result_bytes(s,wall_us,512u);}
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
int up_write_run(mf_record *r,uint8_t *scratch,up_ticks_fn ticks,void *ctx,unsigned ticks_per_us,
                 mf_verify_progress_fn progress,up_write_result *out){
    if(!out)return -1;
    *out=(up_write_result){0};
    if(!r||!r->v||!r->v->writing||r->v->write_failed||r->parent||r->size!=44u||!r->readback||!scratch||!ticks||!ticks_per_us||
       r->limit>MF_SCRATCH_MAX_BYTES-44u||r->limit<MF_RECORD_BATCH_BYTES-44u||(r->limit+44u)%MF_RECORD_BATCH_BYTES)return -1;
    uint32_t count=(r->limit+44u)/MF_RECORD_BATCH_BYTES,begin=ticks(ctx),seed=0x9e3779b9u;
    up_stats s={0};int rc=0;
    if(progress)progress(ctx,0);
    for(unsigned i=0;i<count;i++){
        /* Vary every sector so a stale, duplicated or reordered batch fails CRC. */
        for(unsigned j=0;j<MF_RECORD_BATCH_BYTES;j++){
            seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;scratch[j]=(uint8_t)seed;
        }
        unsigned n=MF_RECORD_BATCH_BYTES-(i?0u:44u);
        uint32_t start=ticks(ctx);
        if(mf_record_append(r,scratch,n))return -1;
        up_add(&s,(ticks(ctx)-start)/ticks_per_us);
        if(progress&&(!(s.count%64u)||s.count==count))progress(ctx,s.count*100u/count);
        if(s.count<count&&(ticks(ctx)-begin)/ticks_per_us>=UP_WRITE_BUDGET_US){rc=1;break;}
    }
    out->bytes=s.count*MF_RECORD_BATCH_BYTES;out->io=result_bytes(&s,s.total_us,MF_RECORD_BATCH_BYTES);
    return rc;
}
unsigned up_capacity(unsigned kbps,unsigned rate){
    /* Theoretical I/O budget, 80% of measured interleaved throughput.
       PCM16 mono, not a guarantee of real polyphony. */
    if(!rate)return 0;
    if(kbps>100000u)kbps=100000u;
    return (kbps*400u)/rate;
}
