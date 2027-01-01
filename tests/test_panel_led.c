/* SPDX-License-Identifier: GPL-3.0-only */
#include "panel_led.h"
#include <assert.h>
#include <stdio.h>
static unsigned totals[5],slices,events[128],event_count;
static void emit_key(unsigned e){assert(event_count<128);events[event_count++]=e;}
static void scans(kb_state *s,uint32_t raw,unsigned enabled,unsigned track,int oct,uint32_t epoch,unsigned n){while(n--)kb_tick(s,raw,enabled,track,oct,epoch,emit_key);}
static void collect(unsigned rows,unsigned us){
    assert(rows&&!(rows&~30u)&&us&&us<=PANEL_LED_SLICE_US);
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
    assert(panel_led_rows(1,LED_BIT(LED_SEQ))==2);
    assert(panel_led_rows(9,LED_BIT(LED_EDIT))==4);
    assert(panel_led_rows(4,LED_BIT(LED_SEL))==2);
    assert(panel_led_rows(5,LED_BIT(LED_SAVE))==2);
    assert(!panel_led_rows(11,0x3fffu));
    /* All settings, columns and active buttons: same requested on-time
       for piano keys, bounded LED-on slices. */
    for(unsigned d=0;d<=6;d+=3)for(unsigned c=0;c<12;c++){
        for(unsigned id=0;id<=14;id++){
            unsigned active=id==14?0x3fffu:LED_BIT(id);
            unsigned dim=panel_led_rows(c,0x3fffu)|kb_col_leds(c,KB_MASK),bright=panel_led_rows(c,active);
            for(unsigned bit=0;bit<5;bit++)totals[bit]=0;
            slices=0;
            panel_led_emit(c,active,d,0,collect);
            for(unsigned bit=0;bit<5;bit++){
                unsigned mask=1u<<bit;
                assert(totals[bit]==((bright&mask)?32u:(dim&mask)?d:0u));
            }
            assert(slices<=7u);
            if(!dim||(!d&&!bright))assert(!slices);
        }
    }
    puts("bounded LED slices: OFF/DIM/HIGH and active brightness PASS");
    uint32_t seen=0;
    for(unsigned c=0;c<11;c++){
        uint32_t notes=kb_col_keys(c,(1u<<6)|(1u<<7)|(1u<<8));
        assert(!(seen&notes));seen|=notes;
        for(unsigned k=0;k<KB_COUNT;k++)for(unsigned d=0;d<=6;d+=3){
            unsigned bright=kb_col_leds(c,1u<<k);
            unsigned dim=panel_led_rows(c,0x3fffu)|kb_col_leds(c,KB_MASK);
            for(unsigned bit=0;bit<5;bit++)totals[bit]=0;
            slices=0;panel_led_emit(c,0,d,1u<<k,collect);
            for(unsigned bit=0;bit<5;bit++){unsigned m=1u<<bit;assert(totals[bit]==((bright&m)?32u:(dim&m)?d:0u));}
            assert(slices<=7);
            assert(!!bright==!!(notes&(1u<<k)));
        }
    }
    assert(seen==KB_MASK);
    assert(kb_col_keys(3,1u<<8)==1u&&kb_col_keys(2,1u<<8)==2u);
    assert(kb_col_keys(5,1u<<6)==(1u<<26)&&kb_col_keys(6,1u<<6)==(1u<<25));
    puts("All 27 note LEDs: physical mapping, OFF/DIM/HIGH and isolated pressed brightness PASS");
    kb_state state={0};assert(kb_note(-4,0)==5&&kb_note(4,26)==127&&kb_octave(4,1)==4&&kb_octave(-4,-1)==-4);
    scans(&state,1,1,2,0,0,1);assert(!event_count);
    scans(&state,0,1,2,0,0,1);assert(!event_count);
    scans(&state,3,1,2,0,0,2);assert(event_count==2&&events[0]==PV_EVENT(PV_LOCAL_ON,2,53)&&events[1]==PV_EVENT(PV_LOCAL_ON,2,54));
    scans(&state,0,1,4,1,0,7);assert(event_count==2);
    scans(&state,0,1,4,1,0,1);assert(event_count==4&&events[2]==PV_EVENT(PV_LOCAL_OFF,2,53)&&events[3]==PV_EVENT(PV_LOCAL_OFF,2,54));
    scans(&state,1,1,0,0,0,2);scans(&state,1|(1u<<12),1,0,-1,0,2);assert(event_count==6);
    scans(&state,1u<<12,1,0,-1,0,8);assert(event_count==6); /* same note held twice */
    scans(&state,0,1,0,-1,0,8);assert(event_count==7&&events[6]==PV_EVENT(PV_LOCAL_OFF,0,53));
    scans(&state,1,1,1,0,0,2);assert(event_count==8);
    scans(&state,3,0,1,0,1,2);scans(&state,3,1,1,0,1,2);
    scans(&state,0,1,1,0,1,8);assert(event_count==8); /* no stale replay or release */
    scans(&state,1,1,1,0,1,2);assert(event_count==9);
    kb_hold h={100,1};assert(!kb_hold_step(&h,150,1,1,400));
    assert(kb_hold_step(&h,200,0,1,400)==KB_HOLD_UP&&!kb_hold_step(&h,600,0,1,400));
    h=(kb_hold){100,1};assert(kb_hold_step(&h,500,1,1,400)==KB_HOLD_ASSIGN);
    assert(!kb_hold_step(&h,600,1,1,400)&&!kb_hold_step(&h,700,0,1,400));
    h=(kb_hold){100,1};assert(!kb_hold_step(&h,300,1,0,400)&&!kb_hold_step(&h,600,0,1,400));
    h=(kb_hold){UINT32_MAX-100,1};assert(kb_hold_step(&h,300,1,1,400)==KB_HOLD_ASSIGN);
    /* Worst case: all keys and buttons bright still share slices. */
    for(unsigned c=0;c<11;c++){
        for(unsigned bit=0;bit<5;bit++)totals[bit]=0;
        slices=0;panel_led_emit(c,0x3fffu,6,KB_MASK,collect);
        assert(slices<=7);
        for(unsigned bit=0;bit<5;bit++)assert(totals[bit]==(((panel_led_rows(c,0x3fffu)|kb_col_leds(c,KB_MASK))&(1u<<bit))?32u:0u));
    }
    puts("Keyboard debounce, held-note routing, octave bounds, duplicate pitch, pause and short/long gesture safety PASS");
    return 0;
}
