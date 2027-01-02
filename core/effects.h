/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAMER_EFFECTS_H
#define STREAMER_EFFECTS_H
#include <stdint.h>
#define FX_FRAMES 128u
typedef struct {
    uint8_t drive,chorus,delay,reverb,cutoff,type,resonance,filter_dry,crush,crush_dry,down,down_dry;
    uint8_t drive_dry,drive_shape,drive_tone,delay_time,delay_feedback,delay_sync,reverb_size,reverb_decay,reverb_damp,chorus_rate,chorus_depth,chorus_width;
} fx_params;
typedef struct {int8_t low,mid,high;uint8_t on;} fx_eq;
typedef struct {int32_t x1,x2,y1,y2,held,tone;unsigned phase;} fx_track_state;
typedef struct {int32_t b0,b1,b2,a1,a2;} fx_coeff;
#define FX_DELAY_BYTES 1408u
typedef struct {
    uint16_t dp,dv,period,len,phase,cp,cv,lfo;
    uint8_t rp[3],rv[3],rl[3];
    int32_t ds,delay_out,damp[3];
    int32_t group_sum,group_l,group_r;
    uint8_t group_count;
} fx_wet_state;
typedef struct {
    fx_track_state track[6],right[6];
    fx_wet_state wet[6];
    int32_t scratch[FX_FRAMES],stereo[2*FX_FRAMES];
    int8_t delay[FX_DELAY_BYTES],chorus[6][64],reverb[6][128];
    unsigned delay_mask,was_active,bpm;
    int32_t eq_low[2],eq_mid[2];
    fx_coeff filter_coeff[6];uint32_t filter_key[6];
} fx_state;
void fx_defaults(fx_params *p);
unsigned fx_delay_ms(const fx_params *p,unsigned bpm);
void fx_delay_partition(fx_state *s,unsigned mask);
void fx_track_returns(fx_state *s,unsigned t,const fx_params *p,unsigned bpm,int32_t *out,const int32_t *in,unsigned frames,int32_t l,int32_t r);
unsigned fx_hz(unsigned cutoff);
int fx_valid(const fx_params *p);
int fx_eq_valid(const fx_eq *p);
int fx_active(const fx_params *p);
fx_coeff fx_coefficients(const fx_params *p);
int32_t fx_sample(fx_track_state *s,const fx_params *p,const fx_coeff *c,int32_t x);

void fx_equalize(fx_state *s,const fx_eq *p,int32_t *out,unsigned frames);
#endif
