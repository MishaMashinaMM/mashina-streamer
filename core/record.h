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
#endif
