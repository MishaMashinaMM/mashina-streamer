/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_PATTERN_VIEW_CACHE_H
#define STREAMER_PATTERN_VIEW_CACHE_H
#define MATRIX_VISIBLE 6u
#define ROLL_ROWS 12u
#define ROLL_COLS 16u
/* Five six-bit glyphs, selected and valid, plus full RGB565 colors. */
typedef struct {uint32_t key;uint16_t fg,bg;} matrix_cell_view;
static union {
    matrix_cell_view matrix[MATRIX_VISIBLE][9];
    uint8_t roll[ROLL_ROWS][ROLL_COLS];
} pattern_view_cache __attribute__((section(".pool"),aligned(4)));
static unsigned pattern_view_owner; /* 0 invalid, 1 roll, 2 matrix */
#endif
