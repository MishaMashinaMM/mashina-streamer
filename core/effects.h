/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_EFFECTS_H
#define STREAMER_EFFECTS_H
#include <stdint.h>
#define FX_FRAMES 128u
typedef struct {
    uint8_t drive,chorus,delay,reverb,cutoff,type,resonance,filter_dry,crush,crush_dry,down,down_dry;
} fx_params;
typedef struct {int8_t low,mid,high;uint8_t on;} fx_eq;
typedef struct {int32_t x1,x2,y1,y2,held;unsigned phase;} fx_track_state;
typedef struct {int32_t b0,b1,b2,a1,a2;} fx_coeff;
typedef struct {
    fx_track_state track[6];
    int32_t scratch[FX_FRAMES],send[3][FX_FRAMES/4];
    int8_t delay[1024];
    int16_t chorus[256],reverb[384];
    unsigned dp,cp,rp[3],dv,cv,rv[3],lfo,was_active;
    int32_t eq_low[2],eq_mid[2],delay_input,delay_out;
    unsigned delay_phase;
} fx_state;
unsigned fx_hz(unsigned cutoff);
int fx_valid(const fx_params *p);
int fx_eq_valid(const fx_eq *p);
int fx_active(const fx_params *p);
fx_coeff fx_coefficients(const fx_params *p);
int32_t fx_sample(fx_track_state *s,const fx_params *p,const fx_coeff *c,int32_t x);
void fx_returns(fx_state *s,int32_t *out,unsigned frames,unsigned mask);
void fx_equalize(fx_state *s,const fx_eq *p,int32_t *out,unsigned frames);
#endif
