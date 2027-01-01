/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef MASHINA_FAT32_H
#define MASHINA_FAT32_H
#include <stdint.h>
/* Sector read returns 0 on success. All calls are foreground only.
   A tick callback is optional; ticks wrap modulo uint32_t. */
typedef int (*mf_sector_fn)(void *,uint32_t,uint8_t *);
typedef uint32_t (*mf_ticks_fn)(void *);
typedef struct {
    mf_sector_fn read;
    mf_ticks_fn ticks;
    void *ctx;
    mf_sector_fn write;
    int (*sync)(void *);
    uint32_t part,limit,fat_base,copies,mirrored,fsinfo,backup,alloc_hint;
    unsigned writing,write_failed;
    uint32_t blocks,fat_lba,data_lba,fat_sectors,spc,max_cluster,root;
    uint32_t data_cached,fat_cached,reads,errors,max_read_ticks;
    uint8_t data[512],fat[512];
} mf_volume;
typedef struct {uint32_t lba;uint8_t data[512];} mf_fat_cache;
typedef struct {uint32_t cluster,size;char name[23];} mf_entry;
typedef struct {
    mf_volume *v;
    uint32_t cluster,index,steps,cycle_anchor,cycle_power,cycle_len;
    uint8_t done;
} mf_dir;
typedef struct {
    mf_volume *v;
    mf_entry entry;
    uint32_t cluster,cluster_index,cycle_anchor,cycle_power,cycle_len;
    uint8_t failed;
    mf_fat_cache *cache; /* optional independent FAT-sector cache */
} mf_file;
int mf_mount(mf_volume *v,mf_sector_fn read,mf_ticks_fn ticks,void *ctx,uint32_t blocks);
void mf_root(mf_volume *v,mf_dir *d);
/* Iterate WAVs / child directories; short names and validated ASCII LFN <= 22 chars. */
int mf_open_dir(mf_volume *v,uint32_t cluster,mf_dir *d);
int mf_next_dir(mf_dir *d,mf_entry *entry);
/* Find named child directory: 1 found, 0 absent, -1 error. */
int mf_find_dir(mf_volume *v,uint32_t parent,const char *name,mf_entry *entry);
int mf_next_file(mf_dir *d,mf_entry *entry);
int mf_find_file(mf_volume *v,uint32_t parent,const char *name,mf_entry *entry);
typedef int (*mf_source_fn)(void *,uint32_t,uint8_t *,uint32_t);
enum {MF_WRITE_DIRTY=-2,MF_NO_SPACE=-3}; /* pre-existing dirty/hard-error flag: no writes attempted */
int mf_write_begin(mf_volume *v,mf_sector_fn write,int (*sync)(void *));
int mf_write_end(mf_volume *v);
int mf_mkdir(mf_volume *v,uint32_t parent,const char *name,mf_entry *entry);
int mf_put(mf_volume *v,uint32_t parent,const char *name,uint32_t size,mf_source_fn source,void *ctx,int replace,mf_entry *entry);
/* Strict library mutation helpers. Unsupported/invalid names or damaged
   chains fail closed; callers enforce STREAMER path and project policies.
   Every mutating call requires an existing checked FAT write transaction. */
int mf_mut_next(mf_dir *,mf_entry *,unsigned *dir);
int mf_mut_find(mf_volume *,uint32_t,const char *,mf_entry *,unsigned *dir);
int mf_mut_parent(mf_volume *,uint32_t,uint32_t *);
int mf_mut_validate(mf_volume *,uint32_t,const mf_entry *,unsigned dir);
int mf_mut_remove(mf_volume *,uint32_t,const mf_entry *,unsigned dir);
int mf_mut_rename(mf_volume *,uint32_t,const mf_entry *,unsigned dir,const char *,mf_entry *);
typedef void (*mf_copy_progress_fn)(void *,uint32_t);
int mf_mut_copy(mf_volume *,uint32_t,const mf_entry *,uint32_t,const char *,int replace,mf_entry *,mf_copy_progress_fn,void *);
int mf_mut_legal(const char *);
int mf_mut_name_clusters(mf_volume *,uint32_t,unsigned,uint32_t *);
int mf_mut_has_free(mf_volume *,uint32_t);
/* Foreground exclusive direct-to-disk PCM16 writer: caller brackets with
   mf_write_begin/end and supplies a bounded recording capacity. */
#define MF_RECORD_BATCH_SECTORS 4u
#define MF_RECORD_BATCH_BYTES (512u*MF_RECORD_BATCH_SECTORS)
/* Callback writes and receives terminal acknowledgment for an entire batch. */
typedef int (*mf_record_write_fn)(void *,uint32_t,const uint8_t *,unsigned);
/* Immediate mode additionally requires exact physical readback before return. */
typedef mf_record_write_fn mf_checked_blocks_fn;
/* Deferred mode: WRITE must complete and acknowledge the entire batch;
   READ must do an independent physical read of the entire batch. */
typedef int (*mf_record_read_fn)(void *,uint32_t,uint8_t *,unsigned);
typedef void (*mf_verify_progress_fn)(void *,unsigned);
typedef struct {uint32_t first,count;} mf_record_run;
#define MF_RECORD_RUN_CAP 2049u /* enough for all FAT32 bytes in full 2 MiB runs */
typedef struct {
    mf_volume *v;
    mf_record_write_fn batch;
    mf_record_read_fn readback;
    mf_verify_progress_fn verify_progress;
    uint32_t *checksums;
    uint32_t checksum_cap,checksum_count;
    unsigned verify_failed,streaming;
    uint32_t tail,map_index,map_base,stream_crc,grow_limit;
    mf_record_run *runs;
    unsigned run_count,run_cap;
    uint32_t parent,first,reserved,limit,rate,size;
    char name[13];
    uint8_t sector[MF_RECORD_BATCH_BYTES];
} mf_record;
int mf_record_open(mf_volume *v,mf_record *r,uint32_t parent,const char *name,uint32_t rate,uint32_t max_pcm);
/* Explicit USB performance test: unpublished contiguous free extent only.
   Bytes must be whole batches, <=2 MiB; never convertible to a named WAV. */
#define MF_SCRATCH_MAX_BYTES (2u*1024u*1024u)
/* Unlimited-duration recorder, bounded only by FAT32 and allocatable storage.
   -2 means clean out-of-space, not a transport error. */
#define MF_RECORD_MAX_PCM ((UINT32_MAX-44u)&~1u)
int mf_record_open_stream(mf_volume *,mf_record *,uint32_t,const char *,uint32_t,mf_record_run *,unsigned);
int mf_record_set_stream(mf_record *,mf_record_write_fn,mf_record_read_fn,mf_verify_progress_fn);
int mf_record_open_scratch(mf_volume *v,mf_record *r,uint32_t bytes);
int mf_record_discard_verified(mf_record *r);
int mf_record_set_batch(mf_record *r,mf_checked_blocks_fn fn);
/* Caller-owned checksum table must fit the entire reserved length, and
   must remain live through finish/abort. Do not publish before verification. */
int mf_record_set_deferred(mf_record *r,mf_record_write_fn write,mf_record_read_fn readback,
                           uint32_t *checksums,uint32_t capacity,mf_verify_progress_fn progress);
int mf_record_append(mf_record *r,const uint8_t *pcm,uint32_t n);
int mf_record_finish(mf_record *r,mf_entry *out);
/* Same verified append-only stream, with a caller-defined 44-byte header. */
int mf_record_finish_header(mf_record *,mf_entry *,uint32_t,const uint8_t [44]);
int mf_record_finish_stereo(mf_record *,mf_entry *);
/* Verify the full accepted stream before publishing a shorter PCM prefix. */
int mf_record_finish_length(mf_record *r,mf_entry *out,uint32_t keep_pcm);
int mf_record_abort(mf_record *r);
int mf_next_wav(mf_dir *d,mf_entry *entry);
int mf_open(mf_volume *v,mf_file *f,const mf_entry *entry);
/* Arbitrary forward offsets without reading skipped payload; backward seeks
   restart cluster traversal. Compatible with mw_parse. */
int mf_read_at(void *ctx,uint32_t off,uint8_t *out,uint32_t n);
/* Foreground-only bounded FAT traversal; 0 ready, 1 more hops needed, -1 fault. */
int mf_seek_step(mf_file *f,uint32_t off,unsigned hops);
#endif
