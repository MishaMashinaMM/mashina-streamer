/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAM_UI_VIEW_H
#define STREAM_UI_VIEW_H
enum {HOME,SEL,ENV,SAVE,GLO,FX,LFO};
/* FX pages share the same four-card geometry; keep the cache and borders. */
static inline unsigned ui_view_key(unsigned screen,unsigned detail){
    return screen*16u+(screen==FX?0u:detail);
}
#endif
