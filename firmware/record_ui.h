/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAM_RECORD_UI_H
#define STREAM_RECORD_UI_H
/* Include after text.h. Small fixed-width updates or one 12x8 meter segment
   at a time: never transmit a full screen or row during capture. */
static void ui_record_time(unsigned seconds,uint16_t color){
    char a[3]={(char)('0'+seconds/600u%10u),(char)('0'+seconds/60u%10u),0};
    char b[3]={(char)('0'+seconds/10u%6u),(char)('0'+seconds%10u),0};
    text_region(96,186,24,a,color,0,2,0);
    text_region(120,186,12,":",color,0,2,0);
    text_region(132,186,24,b,color,0,2,0);
}
static int ui_record_meter_step(unsigned *old,unsigned level,uint16_t green,uint16_t red,uint16_t bg){
    if(level>16)level=16;
    if(*old==level)return 0;
    unsigned pos=*old<level?(*old)++:--(*old);
    lcd_fill(8+pos*14,145,12,8,*old>pos?(pos>=14?red:green):bg);lcd_sync();
    UI_TRANSFER_YIELD();return 1;
}
#endif
