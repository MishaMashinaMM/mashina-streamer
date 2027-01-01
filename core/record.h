/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_RECORD_H
#define STREAMER_RECORD_H
#include "fat32.h"
/* Find a fresh name in an existing RECORDINGS folder, case insensitive.
   At least three digits, growing up to the 8.3 limit; never wrap. */
int sr_next_name(mf_volume *v,uint32_t parent,char name[13]);
/* Create the destination only under the mounted STREAMER root. Caller has
   started a guarded FAT transaction. */
int sr_destination(mf_volume *v,uint32_t root,uint32_t *samples,uint32_t *recordings,char name[13]);
void sr_bank_name(char [8],unsigned);
void sr_note_name(char [13],unsigned);
int sr_instrument_destination(mf_volume *,uint32_t,uint32_t *,uint32_t *,char [13],unsigned,unsigned);
/* Persistent per-stick random WPA2 identity. Existing invalid records are
   never overwritten. Returns -2 on dirty media, -1 on invalid/I/O. */
int sr_wifi_identity(mf_volume *,uint32_t,void (*)(uint8_t *,uint8_t),
                     mf_sector_fn,int (*)(void *),uint8_t [6],char [17]);
#endif
