/* SPDX-License-Identifier: GPL-3.0-only */
#include "panel_led.h"
#include <assert.h>
#include <stdio.h>
static unsigned totals[5],slices;
static void collect(unsigned rows,unsigned us){
    assert(rows&&!(rows&~22u)&&us&&us<=PANEL_LED_SLICE_US);
    for(unsigned bit=0;bit<5;bit++)if(rows&(1u<<bit))totals[bit]+=us;
    slices++;
}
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
    assert(panel_led_rows(9,LED_BIT(LED_EDIT))==4);
    assert(panel_led_rows(4,LED_BIT(LED_SEL))==2);
    assert(panel_led_rows(5,LED_BIT(LED_SAVE))==2);
    assert(!panel_led_rows(11,0x3fffu));
    /* All settings, columns and active button combinations: unchanged
       requested on-time, no note rows, bounded LED-on slice. */
    for(unsigned d=0;d<=6;d+=3)for(unsigned c=0;c<12;c++){
        for(unsigned id=0;id<=14;id++){
            unsigned active=id==14?0x3fffu:LED_BIT(id);
            unsigned dim=panel_led_rows(c,0x3fffu),bright=panel_led_rows(c,active);
            for(unsigned bit=0;bit<5;bit++)totals[bit]=0;
            slices=0;
            panel_led_emit(c,active,d,collect);
            for(unsigned bit=0;bit<5;bit++){
                unsigned mask=1u<<bit;
                assert(totals[bit]==((bright&mask)?32u:(dim&mask)?d:0u));
            }
            assert(slices<=7u);
            if(!dim||(!d&&!bright))assert(!slices);
        }
    }
    puts("bounded LED slices: OFF/DIM/HIGH and active brightness PASS");
    puts("panel LED mapping: fourteen buttons only, active page and PLAY PASS");
    return 0;
}
