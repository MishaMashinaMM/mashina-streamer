/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_CRC32_H
#define STREAMER_CRC32_H
#include <stdint.h>
/* Reflected IEEE CRC32, foreground file validation only. */
uint32_t stream_crc32_update(uint32_t state,const uint8_t *p,uint32_t n);
uint32_t stream_crc32(const uint8_t *p,uint32_t n);
#endif
