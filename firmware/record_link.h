/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAM_RECORD_LINK_H
#define STREAM_RECORD_LINK_H
#include "record_capture.h"
typedef struct {
    sr_capture pcm;
    uh_schedule schedule;
    uint32_t tick,us,subticks,bulk_started,bulk_max_us,bulk_last_us;
    uint32_t checksums[SR_MAX_CHECKSUMS];
    unsigned empty_start;
    uint16_t last_rx;
    uint8_t last_csr,stage,opcode,fail_stage,fail_opcode,fail_owner,fail_latched;
} us_record_link;
#endif
