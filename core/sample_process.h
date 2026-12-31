/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAM_SAMPLE_PROCESS_H
#define STREAM_SAMPLE_PROCESS_H
#include "sample_edit.h"
#include "sample_chop.h"
#include "fat32.h"
#define SE_GAIN_NORMALIZE 41u
#define SE_FADE_MAX_MS 2000u
#define SE_WORK_BYTES (128u*1024u)
typedef struct {
    uint8_t gain_step,reverse; /* 0..40 = 0..200% in 5% steps, 41 = normalize */
    uint16_t fade_in_ms,fade_out_ms;
} se_process;
enum {SE_ANALYZE,SE_WRITE,SE_FINALIZE,SE_COMPLETE};
typedef void (*se_progress)(void *,unsigned,unsigned);
typedef struct {
    mf_file source;
    mf_fat_cache fat;
    se_process params;
    mw_loop loop;
    uint32_t header_bytes;
    se_progress progress;
    void *progress_ctx;
    uint32_t frames,first,data_offset,rate,fade_in,fade_out,peak,window,window_frames,next;
    unsigned phase,percent;
    uint8_t buffer[SE_WORK_BYTES];
    mf_entry slices[SC_MIDI_NOTES]; /* exclusive export results in idle arena */
} se_work;
void se_defaults(se_process *p);
/* Create a NEW file in STREAMER/SAMPLES/EDITED. Never replace the input
   or another file. Exclusive foreground operation using idle audio RAM. */
int se_save_wav(mf_volume *v,uint32_t root,uint32_t *samples,const mf_entry *source,
                const se_edit *edit,const se_process *params,se_work *work,
                mf_sector_fn write,int (*sync)(void *),se_progress progress,void *ctx,mf_entry *out);
/* Export all slices as new PCM16 WAVs, without altering source or existing
   files. Complete files remain if a later one fails; caller only assigns
   MIDI notes after the full batch and clean filesystem finalization. */
int se_save_slices(mf_volume *v,uint32_t root,uint32_t *samples,const mf_entry *source,
                   const se_edit *edit,const sc_chop *chop,se_work *work,
                   mf_sector_fn write,int (*sync)(void *),se_progress progress,void *ctx,
                   uint32_t *folder,mf_entry *out,unsigned *completed);
/* Export trimmed notes into a new numbered INSTRUMENTS/TAKE folder. */
int se_save_multisamples(mf_volume *,uint32_t,uint32_t *,const mf_entry *,
                   const se_edit *,const sc_chop *,se_work *,
                   mf_sector_fn,int (*)(void *),se_progress,void *,
                   uint32_t *,mf_entry *,unsigned *,unsigned,unsigned);
#endif
