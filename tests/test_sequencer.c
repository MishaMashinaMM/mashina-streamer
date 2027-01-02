/* SPDX-License-Identifier: GPL-3.0-only */
#include "sequencer.h"
#include "patterns.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static sq_bank bank,decoded;
static uint8_t wire[SQ_WIRE_SIZE];
typedef struct {unsigned kind,t,n,v,grid;} event;
static event logbuf[4096];static unsigned count,grid;
static void emit(void *ctx,unsigned kind,unsigned t,unsigned n,unsigned v){
    (void)ctx;assert(count<sizeof logbuf/sizeof *logbuf);logbuf[count++]=(event){kind,t,n,v,grid};
}
static unsigned occurred(unsigned kind,unsigned t,unsigned n,unsigned at){
    unsigned count_at=0;for(unsigned i=0;i<count;i++)if(logbuf[i].kind==kind&&logbuf[i].t==t&&logbuf[i].n==n&&logbuf[i].grid==at)count_at++;return count_at;
}
static uint32_t be32(const uint8_t *p){return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static unsigned vlq(const uint8_t **p,const uint8_t *end){
    unsigned n=0,b;do{assert(*p<end);b=*(*p)++;n=(n<<7)|(b&127u);}while(b&128u);return n;
}
static void midi_test(void){
    sq_init(&bank);assert(!sq_length(&bank,0,0,3));
    assert(sq_put(&bank,0,0,0,60,91,2)==1);
    uint8_t channels[SQ_TRACKS]={4,1,2,3,4,5};static uint8_t midi[16384];
    assert(sq_midi_export(&bank,0,120,channels,midi,12)<0);
    int len=sq_midi_export(&bank,0,120,channels,midi,sizeof midi);
    assert(len>0&&!memcmp(midi,"MThd",4)&&be32(midi+4)==6&&midi[9]==1&&midi[11]==7&&midi[13]==96);
    const uint8_t *p=midi+14,*end=midi+len;
    for(unsigned track=0;track<7;track++){
        assert(end-p>=8&&!memcmp(p,"MTrk",4));uint32_t size=be32(p+4);p+=8;assert(size<=(uint32_t)(end-p));
        const uint8_t *tail=p+size;unsigned tick=0,on=0,off=0,ended=0;
        while(p<tail){
            tick+=vlq(&p,tail);assert(p<tail);unsigned status=*p++;
            if(status==0xff){assert(p<tail);unsigned type=*p++,n=vlq(&p,tail);assert(n<=(unsigned)(tail-p));
                if(type==0x51)assert(track==0&&n==3&&p[0]==7&&p[1]==0xa1&&p[2]==0x20);
                if(type==0x2f){assert(!n&&tick==384);ended=1;}
                p+=n;
            }else{
                assert(track==1&&tail-p>=2&&(status==0x94||status==0x84)&&p[0]==60);
                if(status==0x94){assert(p[1]==91&&tick==on*72u);on++;}
                else{assert(!p[1]&&tick==(off==5?384u:off*72u+48u));off++;}
                p+=2;
            }
        }
        assert(p==tail&&ended);
        if(track==1)assert(on==6&&off==6);
    }
    assert(p==end);
}
static void meter_test(void){
    assert(sq_meter_valid(7,8)&&!sq_meter_valid(0,4)&&!sq_meter_valid(4,3));
    assert(sq_bar_ticks(7,8)==14&&sq_bar_ticks(5,4)==20&&sq_bar_ticks(16,2)==128);
    sq_init(&bank);sq_length(&bank,0,0,14);assert(sq_put(&bank,0,0,0,60,100,1)==1);
    sq_transport q;sq_bind(&q,&bank);count=0;
    sq_start_counted(&q,0,14,2);assert(q.armed&&q.count_in==3&&q.count_in_wait);
    static sq_capture capture;
    for(grid=5;grid<42;grid++){
        sq_tick(&q,grid,emit,0);assert(!q.running&&!occurred(SQ_ON,0,60,grid));
        if(grid==14)assert(q.count_in==2&&!q.count_in_wait);
        if(grid==28)assert(q.count_in==1);
        assert(sq_record_on(&bank,&q,&capture,0,0,61,100,0)<0);
    }
    assert(q.prepared&&occurred(SQ_PREPARE,0,60,41)==1);
    sq_tick(&q,42,emit,0);assert(q.running&&!q.count_in&&occurred(SQ_ON,0,60,42)==1);
    assert(sq_record_on(&bank,&q,&capture,0,0,61,100,0)==1);
    sq_stop(&q,emit,0);sq_start_counted(&q,0,14,1);sq_tick(&q,56,emit,0);
    assert(q.count_in==1&&!q.running);sq_stop(&q,emit,0);
    assert(!q.armed&&!q.count_in&&!q.count_in_wait);
    sq_start_counted(&q,0,14,0);sq_tick(&q,70,emit,0);assert(q.running);
    sq_stop(&q,emit,0);
    static uint8_t midi[16384];uint8_t channels[SQ_TRACKS]={0,1,2,3,4,5};
    int n=sq_midi_export_meter(&bank,0,137,7,8,channels,midi,sizeof midi);
    assert(n>0);const uint8_t *at=midi+22,*end=at+be32(midi+18);unsigned sig=0,tick=0;
    while(at<end){
        tick+=vlq(&at,end);assert(*at++==0xff);unsigned type=*at++,bytes=vlq(&at,end);
        if(type==0x58){assert(bytes==4&&at[0]==7&&at[1]==3&&at[2]==12&&at[3]==8);sig++;}
        if(type==0x2f)assert(tick==28u*24u);
        at+=bytes;
    }
    assert(sig==1&&at==end);
    assert(sq_midi_export_meter(&bank,0,137,4,3,channels,midi,sizeof midi)<0);
    puts("variable-meter count-in, cancellation, recording gate and SMF time signature PASS");
}
static void mixer_test(void){
    sq_init(&bank);sq_transport q;sq_bind(&q,&bank);count=0;
    for(unsigned t=0;t<2;t++)for(unsigned step=0;step<3;step++)assert(sq_put(&bank,0,t,step,60+t,100,3)==1);
    sq_start(&q,0);grid=0;sq_tick(&q,0,emit,0);
    assert(occurred(SQ_ON,0,60,0)==1&&occurred(SQ_ON,1,61,0)==1);
    sq_mixer(&q,1,0,emit,0);assert(occurred(SQ_MUTE_TRACK,0,0,0)==1&&!q.release[0][60]&&q.release[1][61]);
    grid=1;sq_tick(&q,1,emit,0);assert(!occurred(SQ_ON,0,60,1)&&occurred(SQ_ON,1,61,1)==1&&q.step[0]==1);
    sq_mixer(&q,0,1,emit,0);assert(occurred(SQ_MUTE_TRACK,1,0,1)==1);
    grid=2;sq_tick(&q,2,emit,0);assert(occurred(SQ_ON,0,60,2)==1&&!occurred(SQ_ON,1,61,2)&&q.step[1]==2);
    sq_mixer(&q,0,0,emit,0);assert(!q.mute_mask&&!q.solo_mask);
    puts("sequencer: mute/solo keeps playheads advancing and releases only disabled lanes PASS");
}
static void timing_replace_test(void){
    unsigned next=99;
    assert(sq_quant_phase(9,0,&next)==9&&!next);
    assert(sq_quant_phase(10,50,&next)==5&&!next);
    assert(sq_quant_phase(18,50,&next)==21&&!next);
    assert(sq_quant_phase(18,100,&next)==0&&next);
    assert(sq_quant_phase(9,100,&next)==0&&!next);
    sq_init(&bank);sq_length(&bank,0,0,4);bank.swing=6;
    assert(sq_put_timed(&bank,0,0,1,60,91,1,5)==1);
    assert(sq_put_timed(&bank,0,0,2,60,80,1,3)==1);
    assert(!sq_encode(&bank,wire)&&!sq_decode(&decoded,wire));
    assert(sq_get(&decoded,0,0,1,60)->phase==5);
    uint8_t pattern[MP_WIRE_MAX];int len=mp_encode(&bank,0,pattern,sizeof pattern);
    assert(len>0&&!memcmp(pattern,"MPT2",4)&&!mp_decode(&decoded,1,pattern,(unsigned)len));
    assert(sq_get(&decoded,1,0,2,60)->phase==3);
    sq_transport q;sq_bind(&q,&bank);count=0;grid=0;sq_start(&q,0);sq_tick(&q,0,emit,0);
    grid=1;sq_tick(&q,1,emit,0);assert(!occurred(SQ_ON,0,60,1)&&sq_next_phase(&q)==11);
    assert(occurred(SQ_PREPARE,0,60,1)==1); /* next step already staged */
    sq_phase(&q,11,emit,0);assert(occurred(SQ_ON,0,60,1)==1);
    grid=2;sq_tick(&q,2,emit,0);assert(sq_next_phase(&q)==3);
    sq_phase(&q,3,emit,0);assert(occurred(SQ_OFF,0,60,2)==1&&occurred(SQ_ON,0,60,2)==1);
    sq_phase(&q,11,emit,0);assert(occurred(SQ_OFF,0,60,2)==1); /* old delayed off cannot cut retrigger */
    grid=3;sq_tick(&q,3,emit,0);assert(sq_next_phase(&q)==3);sq_phase(&q,3,emit,0);
    assert(occurred(SQ_OFF,0,60,3)==1);
    static uint8_t midi[16384];uint8_t channels[SQ_TRACKS]={0};
    len=sq_midi_export(&bank,0,120,channels,midi,sizeof midi);assert(len>0);
    const uint8_t *p=midi+22+be32(midi+18);assert(!memcmp(p,"MTrk",4));p+=8;
    assert(vlq(&p,midi+len)==35&&*p++==0x90&&*p++==60&&*p++==91);
    assert(vlq(&p,midi+len)==16&&*p++==0x80&&*p++==60&&*p++==0);
    assert(vlq(&p,midi+len)==0&&*p++==0x90&&*p++==60&&*p++==80);
    sq_stop(&q,emit,0);sq_init(&bank);sq_bind(&q,&bank);count=0;
    /* A completely full pool is recycled in constant list splices only
       when the counted take truly launches; cancel is nondestructive. */
    for(unsigned ptn=0;ptn<3;ptn++)for(unsigned i=0;i<SQ_EVENTS;i++)
        assert(sq_put(&bank,ptn,ptn==0&&i==SQ_EVENTS-1?1:0,i/128,i%128,100,1)==1);
    assert(bank.count==SQ_POOL_EVENTS&&!bank.free);
    assert(!sq_prepare_replace(&q,0,0));sq_start_counted(&q,0,16,1);q.replace_armed=1;
    sq_tick(&q,0,emit,0);assert(q.count_in==1&&bank.count==SQ_POOL_EVENTS);sq_stop(&q,emit,0);
    assert(bank.count==SQ_POOL_EVENTS&&sq_get(&bank,0,0,0,0));
    assert(!sq_prepare_replace(&q,0,0));sq_start_counted(&q,0,16,1);q.replace_armed=1;
    sq_tick(&q,16,emit,0);sq_tick(&q,31,emit,0);assert(q.prepared&&bank.count==SQ_POOL_EVENTS);
    sq_tick(&q,32,emit,0);assert(q.running&&!q.replace_armed&&bank.count==SQ_POOL_EVENTS-SQ_EVENTS+1u&&bank.used[0]==1);
    assert(sq_get(&bank,0,1,7,127)&&!sq_get(&bank,0,0,0,0));
    static sq_capture capture;assert(sq_record_on_timed(&bank,&q,&capture,0,0,60,100,0,7)==1);
    sq_record_off(&bank,&q,&capture,0,60,1);assert(sq_get(&bank,0,0,0,60)->phase==7);
    for(unsigned i=0;i<SQ_EVENTS-2u;i++)assert(sq_put(&bank,0,0,1+i/128,i%128,90,1)==1);
    assert(bank.count==SQ_POOL_EVENTS&&!bank.free);
    puts("substep quantization, swing, timed releases/retrigger, MPT/MSP/MIDI, replace count-in cancel and full-pool recycle PASS");
}
int main(void){
    timing_replace_test();count=0;
    sq_init(&bank);assert(!bank.count&&bank.free==1);
    assert(sq_put(&bank,0,0,0,60,100,2)==1);
    assert(sq_put(&bank,0,0,0,64,80,1)==1);
    assert(sq_put(&bank,0,0,0,60,90,3)==1&&bank.count==2);
    assert(sq_get(&bank,0,0,0,60)->velocity==90);
    assert(sq_put(&bank,0,0,0,60,0,1)==-1);
    assert(sq_put(&bank,0,0,0,128,100,1)==-1);
    assert(sq_put(&bank,0,1,2,50,127,1)==1);
    assert(!sq_length(&bank,0,0,3)&&!sq_length(&bank,0,1,5));
    assert(sq_put(&bank,1,0,0,70,127,1)==1);
    assert(sq_remove(&bank,0,0,0,64)==1&&sq_remove(&bank,0,0,0,64)==0);
    assert(!sq_encode(&bank,wire)&&!sq_decode(&decoded,wire));
    assert(decoded.count==3&&decoded.length[0][0]==3&&decoded.length[0][1]==5);
    assert(sq_get(&decoded,0,0,0,60)->duration==3);
    wire[SQ_WIRE_SIZE-1]=1;assert(sq_decode(&decoded,wire)<0);wire[SQ_WIRE_SIZE-1]=0;
    sq_transport t;sq_bind(&t,&bank);sq_start(&t,0);
    for(grid=5;grid<32;grid++){
        if(grid==20)sq_start(&t,1);
        sq_tick(&t,grid,emit,0);
    }
    assert(occurred(SQ_PREPARE,0,60,15)==1);
    assert(occurred(SQ_ON,0,60,16)==1&&occurred(SQ_ON,0,60,19)==1);
    assert(occurred(SQ_OFF,0,60,19)==1&&occurred(SQ_ON,1,50,18)==1&&occurred(SQ_ON,1,50,23)==1);
    assert(occurred(SQ_PREPARE,0,70,31)==1);
    grid=32;sq_tick(&t,grid,emit,0);assert(t.pattern==1&&occurred(SQ_ON,0,70,32)==1);
    sq_stop(&t,emit,0);assert(!t.running&&!t.armed);assert(occurred(SQ_STOP,0,0,32)==1);
    /* A request arriving after the preceding lookahead waits a full bar. */
    sq_bind(&t,&bank);sq_start(&t,0);count=0;
    for(grid=0;grid<=15;grid++)sq_tick(&t,grid,emit,0);
    sq_start(&t,1);grid=16;sq_tick(&t,grid,emit,0);assert(t.pattern==0&&t.armed);
    for(grid=17;grid<=32;grid++)sq_tick(&t,grid,emit,0);
    assert(t.pattern==1&&!t.armed);
    grid=32;sq_stop(&t,emit,0);

    assert(occurred(SQ_STOP,0,0,32)==1);
    sq_init(&bank);sq_bind(&t,&bank);sq_start(&t,0);grid=0;sq_tick(&t,0,emit,0);
    static sq_capture rec;
    assert(sq_record_on(&bank,&t,&rec,0,2,72,83,1)==1);
    assert(sq_get(&bank,0,2,1,72)->velocity==83);
    grid=1;sq_tick(&t,grid,emit,0);assert(!occurred(SQ_ON,2,72,1));
    grid=2;sq_tick(&t,grid,emit,0);
    sq_record_off(&bank,&t,&rec,0,72,1);
    assert(sq_get(&bank,0,2,1,72)->duration==2);
    grid=3;sq_tick(&t,grid,emit,0);
    assert(sq_record_on(&bank,&t,&rec,1,3,60,127,0)==1);
    sq_record_finish(&bank,&t,&rec,0);assert(!sq_capture_active(&rec,1,60)&&sq_get(&bank,0,3,3,60)->duration==1);
    sq_stop(&t,emit,0);
    sq_init(&bank);
    for(unsigned i=0;i<SQ_EVENTS;i++)assert(sq_put(&bank,0,0,i/128,i%128,127,1)==1);
    assert(sq_put(&bank,0,5,63,127,1,1)==0);
    assert(sq_remove(&bank,0,0,0,1)==1&&sq_put(&bank,7,5,63,127,1,1)==1);
    assert(!sq_encode(&bank,wire)&&!sq_decode(&decoded,wire)&&decoded.count==SQ_EVENTS);
    count=0;sq_bind(&t,&bank);sq_start(&t,0);grid=0;sq_tick(&t,0,emit,0);
    assert(t.dropped==127-17); /* note 1 was removed */
    unsigned ons=0;for(unsigned i=0;i<count;i++)ons+=logbuf[i].kind==SQ_ON;assert(ons==SQ_EDGE_MAX);
    sq_init(&bank);
    for(unsigned p=0;p<3;p++)for(unsigned i=0;i<SQ_EVENTS;i++)assert(sq_put(&bank,p,0,i/128,i%128,127,1)==1);
    assert(bank.count==SQ_POOL_EVENTS&&sq_put(&bank,3,0,0,60,100,1)==0);
    static uint8_t one[MP_WIRE_MAX];int n=mp_encode(&bank,1,one,sizeof one);
    assert(n==(int)MP_WIRE_MAX&&mp_validate(one,(unsigned)n)==SQ_EVENTS);
    mp_clear(&bank,2);assert(!mp_decode(&bank,3,one,(unsigned)n)&&bank.count==SQ_POOL_EVENTS);
    assert(sq_get(&bank,0,0,0,60)&&sq_get(&bank,3,0,0,60));
    assert(!sq_encode(&bank,wire)&&!sq_decode(&decoded,wire)&&decoded.count==SQ_POOL_EVENTS);
    assert(!sq_encode_mask(&bank,wire,1u<<3)&&!sq_decode(&decoded,wire)&&decoded.count==SQ_EVENTS&&decoded.used[3]==SQ_EVENTS&&!decoded.used[0]);
    sq_init(&bank);sq_length(&bank,0,0,32);
    assert(sq_put(&bank,0,0,14,60,90,5)==1);
    assert(sq_put(&bank,0,0,14,64,100,3)==1);
    assert(sq_put(&bank,0,0,16,60,80,2)==1);
    unsigned onset=99;const sq_note *body=sq_cover(&bank,0,0,15,60,&onset);
    assert(body&&onset==14&&body->duration==5);
    body=sq_cover(&bank,0,0,17,60,&onset);assert(body&&onset==16&&body->velocity==80);
    assert(sq_remove(&bank,0,0,onset,60)==1);
    body=sq_cover(&bank,0,0,17,60,&onset);assert(body&&onset==14);
    assert(sq_cover(&bank,0,0,15,64,&onset)&&onset==14);
    assert(!sq_cover(&bank,0,0,19,60,&onset));
    midi_test();meter_test();mixer_test();
    puts("sequencer: SMF1 tempo, channels, polyrhythm and clipped note-off PASS");
    puts("sequencer: shared pool, polyphonic steps, lengths, lookahead, bar switch, gate order, overflow and wire validation PASS");
}
