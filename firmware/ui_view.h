/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAM_UI_VIEW_H
#define STREAM_UI_VIEW_H
enum {HOME,SEL,ENV,SAVE,GLO,FX,LFO,REC,EDIT,SEQ,ARP};
/* SELECT moves one page per serviced turn, stopping at either end.
   Return true only on a real change, so boundary turns do not redraw. */
static inline int ui_page_turn(unsigned *page,int delta,unsigned count){
    if(delta>0&&*page+1u<count){++*page;return 1;}
    if(delta<0&&*page){--*page;return 1;}
    return 0;
}
/* FX pages share the same four-card geometry; keep the cache and borders. */
static inline unsigned ui_view_key(unsigned screen,unsigned detail){
    return screen*16u+(screen==FX?0u:detail);
}
#endif
