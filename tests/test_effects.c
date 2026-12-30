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
    int32_t out[256]={0};
    for(unsigned i=0;i<32;i++)state.send[0][i]=state.send[1][i]=state.send[2][i]=40000;
    fx_returns(&state,out,128,7);memset(state.send,0,sizeof state.send);
    unsigned tail=0;
    for(unsigned i=0;i<80;i++){memset(out,0,sizeof out);fx_returns(&state,out,128,7);for(unsigned j=0;j<256;j++)if(out[j])tail|=1;}
    assert(tail);
    /* Entire return path invalidates old ring contents on bypass. */
    fx_returns(&state,out,128,0);memset(out,0,sizeof out);fx_returns(&state,out,128,7);
    for(unsigned j=0;j<256;j++)assert(!out[j]);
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
