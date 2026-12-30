/* SPDX-License-Identifier: GPL-3.0-only */
#include "panel_led.h"
#include <assert.h>
#include <stdio.h>
int main(void){
    static const unsigned expected[14]={16,16,2,2,2,2,4,4,2,2,2,2,4,4};
    static const unsigned col[14]={0,1,6,4,2,0,9,8,7,5,3,1,10,7};
    unsigned count=0;
    for(unsigned c=0;c<11;c++){
        unsigned base=panel_led_rows(c,0x3fffu);
        assert(base&&!(base&~22u));
        for(unsigned bit=1;bit<=16;bit<<=1)if(base&bit)count++;
    }
    assert(count==14);
    for(unsigned id=0;id<14;id++)for(unsigned c=0;c<11;c++)
        assert(panel_led_rows(c,LED_BIT(id))==(col[id]==c?expected[id]:0));
    assert(panel_led_rows(7,LED_BIT(LED_HOME))==2);
    assert(panel_led_rows(10,LED_BIT(LED_PLAY))==4);
    assert(panel_led_rows(2,LED_BIT(LED_ENV))==2);
    assert(panel_led_rows(4,LED_BIT(LED_SEL))==2);
    assert(panel_led_rows(5,LED_BIT(LED_SAVE))==2);
    assert(!panel_led_rows(11,0x3fffu));
    puts("panel LED mapping: fourteen buttons only, active page and PLAY PASS");
    return 0;
}
