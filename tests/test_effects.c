/* SPDX-License-Identifier: GPL-3.0-only */
#include "effects.h"
#include "pitch.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static fx_state state;
int main(void){
    fx_params p={0};fx_coeff c={0};fx_track_state s={0};
    assert(fx_valid(&p)&&!fx_active(&p));
    assert(fx_sample(&s,&p,&c,12345)==12345);
    p.crush=15;assert(fx_sample(&s,&p,&c,12345)==16384);
    assert(fx_sample(&s,&p,&c,-12345)==-16384);
    p.crush=0;p.down=63;
    for(int i=0;i<64;i++)assert(fx_sample(&s,&p,&c,1000+i)==1000);
    assert(fx_sample(&s,&p,&c,2000)==2000);
    p.down=0;p.drive=100;assert(fx_sample(&s,&p,&c,20000)==32767);
    p.drive=0;
    for(unsigned type=1;type<=4;type++)for(unsigned f=0;f<32;f++)for(unsigned r=0;r<=100;r+=10){
        p.type=type;p.cutoff=f;p.resonance=r;c=fx_coefficients(&p);s=(fx_track_state){0};
        for(unsigned i=0;i<512;i++){int32_t x=i%2?-557056:557056;int32_t y=fx_sample(&s,&p,&c,x);assert(y>=-262144&&y<=262144);}
    }
    p=(fx_params){.type=1,.cutoff=10};c=fx_coefficients(&p);s=(fx_track_state){0};
    assert(fx_sample(&s,&p,&c,20000)<10000);
    int32_t out[256]={0},input[128];
    fx_params a_fx,b_fx;fx_defaults(&a_fx);fx_defaults(&b_fx);
    a_fx.delay=100;a_fx.delay_sync=5;a_fx.delay_feedback=0;
    b_fx.delay=100;b_fx.delay_sync=1;b_fx.delay_feedback=0;
    assert(fx_delay_ms(&a_fx,120)==500&&fx_delay_ms(&b_fx,120)==125);
    assert(fx_delay_ms(&a_fx,60)==1000);
    fx_delay_partition(&state,3);
    for(unsigned i=0;i<128;i++)input[i]=20000;
    fx_track_returns(&state,0,&a_fx,120,out,input,128,128,0);
    unsigned heard=0;
    for(unsigned i=0;i<200;i++){
        memset(out,0,sizeof out);
        fx_track_returns(&state,0,&a_fx,120,out,0,128,128,0);
        fx_track_returns(&state,1,&b_fx,120,out,0,128,0,128);
        for(unsigned j=0;j<128;j++){if(out[j*2]){assert(i>165&&i<177);heard=1;}assert(!out[j*2+1]);}
    }
    assert(heard);
    fx_delay_partition(&state,0);fx_delay_partition(&state,3);memset(out,0,sizeof out);
    fx_track_returns(&state,0,&a_fx,120,out,0,128,128,128);
    for(unsigned j=0;j<256;j++)assert(!out[j]);
    a_fx.delay=0;a_fx.chorus=a_fx.reverb=100;
    fx_track_returns(&state,0,&a_fx,120,out,input,128,128,128);
    heard=0;
    for(unsigned i=0;i<60;i++){memset(out,0,sizeof out);fx_track_returns(&state,0,&a_fx,120,out,0,128,128,128);for(unsigned j=0;j<256;j++)if(out[j])heard=1;}
    assert(heard);
    /* An arbitrary sample-clock split must not advance the low-rate
       delay/chorus/reverb state an extra group. */
    static fx_state whole,split;
    a_fx.delay=80;a_fx.delay_sync=4;a_fx.chorus=65;a_fx.reverb=75;
    fx_delay_partition(&whole,1);fx_delay_partition(&split,1);
    for(unsigned j=0;j<128;j++)input[j]=(int32_t)(j*300u)-18000;
    for(unsigned i=0;i<64;i++){
        memset(out,0,sizeof out);fx_track_returns(&whole,0,&a_fx,137,out,input,128,128,128);
        unsigned n=1u+(i*7u)%127u;memset(out,0,sizeof out);
        fx_track_returns(&split,0,&a_fx,137,out,input,n,128,128);
        fx_track_returns(&split,0,&a_fx,137,out+2*n,input+n,128-n,128,128);
        assert(!memcmp(&whole.wet[0],&split.wet[0],sizeof(fx_wet_state)));
        assert(!memcmp(whole.delay,split.delay,sizeof whole.delay)&&!memcmp(whole.chorus,split.chorus,sizeof whole.chorus)&&!memcmp(whole.reverb,split.reverb,sizeof whole.reverb));
    }
    fx_eq eq={0};
    for(unsigned j=0;j<256;j++)out[j]=10000;
    fx_equalize(&state,&eq,out,128);assert(out[255]==10000);
    eq=(fx_eq){15,0,0,1};
    for(unsigned i=0;i<20;i++){for(unsigned j=0;j<256;j++)out[j]=10000;fx_equalize(&state,&eq,out,128);}
    assert(out[255]>40000);
    /* Quiet player: same dry render, no unexpected output from bypassed FX. */
    static pv_player player;pv_output a={0},b={0};int32_t dry[256];eq=(fx_eq){0};
    pv_render_stereo(&player,dry,128,&a,0,0,0,128);
    pv_render_fx(&player,out,128,&b,&state,&eq,0,0,0,128);
    assert(!memcmp(dry,out,sizeof out));
    puts("DSP quantization, hold, drive, filter bounds, returns, EQ and bypass PASS");
}
