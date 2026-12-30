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
int mf_next_wav(mf_dir *d,mf_entry *entry);
int mf_open(mf_volume *v,mf_file *f,const mf_entry *entry);
/* Arbitrary forward offsets without reading skipped payload; backward seeks
   restart cluster traversal. Compatible with mw_parse. */
int mf_read_at(void *ctx,uint32_t off,uint8_t *out,uint32_t n);
#endif
