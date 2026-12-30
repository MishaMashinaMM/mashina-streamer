/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAM_RECORD_LINK_H
#define STREAM_RECORD_LINK_H
#include "record_capture.h"
typedef struct {
    sr_capture pcm;
    uh_schedule schedule;
    uint32_t tick,us,subticks;
    unsigned empty_start;
    uint8_t dma[1028] __attribute__((aligned(4)));
} us_record_link;
#endif
