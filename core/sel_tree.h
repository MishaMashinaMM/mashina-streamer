/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_SEL_TREE_H
#define STREAMER_SEL_TREE_H
#include "browser.h"
#define SB_ROWS 11u
/* Path workspace, not a limit on the number of entries. */
#define SB_DEPTH 32u
enum {SB_DIR=1,SB_OPEN=2,SB_PROTECTED=4,SB_PROJECT=8};
typedef struct {mf_entry entry;uint32_t parent;uint8_t depth,flags,category;} sb_row;
typedef struct {
    uint32_t root,expanded[SB_DEPTH],top,index;
    unsigned count,more;
    sb_row rows[SB_ROWS];
} sb_tree;
int sb_open(mf_volume *,const st_catalog *,sb_tree *);
int sb_refresh(mf_volume *,const st_catalog *,sb_tree *);
int sb_focus(mf_volume *,const st_catalog *,sb_tree *,const sb_row *);
int sb_move(mf_volume *,const st_catalog *,sb_tree *,int);
int sb_expand(mf_volume *,const st_catalog *,sb_tree *,int);
const sb_row *sb_selected(const sb_tree *);
#endif
