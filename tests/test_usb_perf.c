/* SPDX-License-Identifier: GPL-3.0-only */
#include "usb_perf.h"
#include <assert.h>
#include <stdio.h>
typedef struct {uint32_t t,n,first,end,step;int scatter,fail;} fixture;
static uint32_t ticks(void *v){return ((fixture*)v)->t;}
static int read_sector(void *v,uint32_t lba){
    fixture *f=v;assert(lba>=f->first&&lba<f->end);
    uint32_t expected=f->first+(f->scatter?(f->n%6)*((f->end-f->first)/6)+f->n/6:f->n);
    assert(lba==expected);f->n++;f->t+=f->step;return f->fail&&f->n==3?-1:0;
}
int main(void){
    up_result r;fixture f={.t=UINT32_MAX-12000u,.first=2048,.end=100000,.step=24000};
    assert(!up_run(f.first,f.end,0,read_sector,ticks,&f,24,&r));
    assert(f.n==96&&r.kbps==512&&r.avg_us==1000&&r.peak_us==1000);
    f.n=0;f.scatter=1;f.step=48000;
    assert(!up_run(f.first,f.end,1,read_sector,ticks,&f,24,&r));
    assert(r.kbps==256&&r.avg_us==2000&&r.peak_us==2000);
    assert(up_capacity(638,11025)==23&&up_capacity(638,22050)==11&&up_capacity(638,44100)==5);
    f.n=0;f.fail=1;assert(up_run(f.first,f.end,1,read_sector,ticks,&f,24,&r)==-1&&!r.kbps&&f.n==3);
    f.n=0;assert(up_run(100,120,0,read_sector,ticks,&f,24,&r)<0&&!f.n);
    f.fail=0;f.n=0;f.step=24000000;assert(up_run(f.first,f.end,1,read_sector,ticks,&f,24,&r)==-2&&!r.kbps&&f.n==11);
    up_stats live={0};up_add(&live,1000);up_add(&live,3000);
    r=up_result_of(&live,1000000);assert(r.kbps==1&&r.avg_us==2000&&r.peak_us==3000);
    assert(!up_result_of(&(up_stats){0},1000000).kbps);
    puts("USB sequential/interleaved bounded read, timer wrap, latency, live rate and capacity PASS");
}
