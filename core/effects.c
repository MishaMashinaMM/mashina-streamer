/* SPDX-License-Identifier: GPL-3.0-only */
#include "effects.h"
#include <string.h>
static const int16_t hz[32]={100,118,139,163,192,227,267,315,371,436,514,605,713,840,989,1165,1373,1617,1905,2243,2642,3113,3666,4318,5086,5991,7057,8312,9791,11532,13584,16000};
static const int16_t sn[32]={233,275,324,380,448,530,623,735,866,1017,1199,1411,1662,1956,2301,2707,3185,3741,4392,5147,6023,7031,8174,9456,10860,12348,13835,15175,16131,16341,15307,12438};
static const int16_t cs[32]={16382,16382,16381,16380,16378,16375,16372,16368,16361,16352,16340,16323,16300,16267,16222,16159,16072,15951,15784,15554,15237,14799,14199,13380,12267,10769,8777,6176,2866,-1182,-5842,-10665};
static const int16_t db[31]={23,26,29,32,36,40,45,51,57,64,72,81,91,102,114,128,144,161,181,203,228,255,287,322,361,405,454,510,572,642,720};
static int32_t clip(int32_t x,int32_t n){return x>n?n:x< -n?-n:x;}
static int32_t wet(int32_t a,int32_t b,unsigned dry){return a+(b-a)*(int32_t)(100-dry)/100;}
unsigned fx_hz(unsigned n){return hz[n>31?31:n];}
int fx_valid(const fx_params *p){
    return p->drive<=100&&p->chorus<=100&&p->delay<=100&&p->reverb<=100&&p->cutoff<=31&&p->type<=4&&
        p->resonance<=100&&p->filter_dry<=100&&p->crush<=15&&p->crush_dry<=100&&p->down<=63&&p->down_dry<=100&&p->drive_dry<=100&&p->drive_shape<=2&&p->drive_tone<=100&&p->delay_time<=98&&p->delay_feedback<=90&&p->delay_sync<=5&&p->reverb_size<=100&&p->reverb_decay<=100&&p->reverb_damp<=100&&p->chorus_rate<=100&&p->chorus_depth<=100&&p->chorus_width<=100;
}
int fx_eq_valid(const fx_eq *p){return p->low>=-15&&p->low<=15&&p->mid>=-15&&p->mid<=15&&p->high>=-15&&p->high<=15&&p->on<=1;}
int fx_active(const fx_params *p){return p->drive||p->chorus||p->delay||p->reverb||(p->type&&p->filter_dry<100)||(p->crush&&p->crush_dry<100)||(p->down&&p->down_dry<100);}
static int32_t norm(int32_t n,int32_t d){return (n*16384+(n>=0?d/2:-d/2))/d;}
fx_coeff fx_coefficients(const fx_params *p){
    unsigned i=p->cutoff;int32_t cos=cs[i],sin=sn[i],a=sin*64/(90+7*p->resonance),d=16384+a;
    fx_coeff c={0};
    c.a1=norm(-2*cos,d);c.a2=norm(16384-a,d);
    if(c.a2>16380)c.a2=16380;
    if(c.a1<=-16384-c.a2)c.a1=-16383-c.a2;
    if(c.a1>=16384+c.a2)c.a1=16383+c.a2;
    if(p->type==1){c.b0=c.b2=norm((16384-cos)/2,d);c.b1=2*c.b0;}
    else if(p->type==2){c.b0=c.b2=norm((16384+cos)/2,d);c.b1=-2*c.b0;}
    else if(p->type==3){c.b0=norm(a,d);c.b2=-c.b0;}
    else {c.b0=c.b2=norm(16384,d);c.b1=norm(-2*cos,d);}
    return c;
}
int32_t fx_sample(fx_track_state *s,const fx_params *p,const fx_coeff *c,int32_t x){
    if(p->drive&&p->drive_dry<100){
        int32_t d=clip(x,262144)*(100+7*(int32_t)p->drive)/100;
        if(p->drive_shape==1){d=clip(d,65535);d=d*16383/(16383+(d<0?-d:d))*2;}
        else if(p->drive_shape==2){d=(int32_t)((uint32_t)(d+32768)&131071u)-32768;if(d>32767)d=65534-d;}
        else d=clip(d,32767);
        if(p->drive_tone){s->tone+=(d-s->tone)/(1+(int32_t)p->drive_tone/8);d=s->tone;}else s->tone=d;
        x=wet(x,wet(x,d,100-p->drive),p->drive_dry);
    }else s->tone=0;
    if(p->type&&p->filter_dry<100){
        int32_t in=clip(x/16,16383);
        int32_t y=clip((in*c->b0+s->x1*c->b1+s->x2*c->b2-s->y1*c->a1-s->y2*c->a2)/16384,16383);
        s->x2=s->x1;s->x1=in;s->y2=s->y1;s->y1=y;x=wet(x,y*16,p->filter_dry);
    }else s->x1=s->x2=s->y1=s->y2=0;
    if(p->crush&&p->crush_dry<100){
        int32_t step=1u<<p->crush,v=clip(x,32767);
        /* Mid-rise quantizer: one-bit is genuine two-level distortion. */
        int32_t q=v?((v<0?-1:1)*(((v<0?-v:v)/step)*step+step/2)):0;
        x=wet(x,q,p->crush_dry);
    }
    if(p->down&&p->down_dry<100){
        if(!s->phase||s->phase>p->down){s->held=x;s->phase=0;}
        s->phase++;x=wet(x,s->held,p->down_dry);
    }else s->phase=0;
    return x;
}
/* Compact low-rate wet returns; full-rate dry bus remains untouched. */
static int32_t expand(int8_t x){int32_t a=x<0?-x:x;return (x<0?-1:1)*a*a*2;}
static int8_t compact(int32_t x){
    unsigned a=(unsigned)(x<0?-x:x)/2,r=0;
    for(unsigned bit=64;bit;bit>>=1)if((r|bit)*(r|bit)<=a)r|=bit;
    return (int8_t)(x<0?-(int)r:(int)r);
}
void fx_defaults(fx_params *p){
    *p=(fx_params){.cutoff=24,.delay_time=17,.delay_feedback=40,.reverb_size=70,.reverb_decay=60,.reverb_damp=30,.chorus_rate=35,.chorus_depth=65,.chorus_width=100};
}
unsigned fx_delay_ms(const fx_params *p,unsigned bpm){
    static const unsigned num[]={0,1,1,1,3,1},den[]={1,4,3,2,4,1};
    if(!p->delay_sync)return 20+10*p->delay_time;
    if(bpm<40)bpm=40;
    if(bpm>240)bpm=240;
    return 60000u*num[p->delay_sync]/(bpm*den[p->delay_sync]);
}
void fx_delay_partition(fx_state *s,unsigned mask){
    if(s->delay_mask==mask)return;
    s->delay_mask=mask;
    for(unsigned i=0;i<6;i++){fx_wet_state *w=&s->wet[i];w->dp=w->dv=w->len=w->phase=0;w->ds=w->delay_out=0;}
}
void fx_track_returns(fx_state *s,unsigned t,const fx_params *p,unsigned bpm,int32_t *out,const int32_t *in,unsigned frames,int32_t l,int32_t r){
    fx_wet_state *w=&s->wet[t];
    unsigned cap=0,base=0;
    if(p->delay&&s->delay_mask&(1u<<t)){
        unsigned count=0,rank=0;
        for(unsigned i=0;i<6;i++)if(s->delay_mask&(1u<<i)){count++;if(i<t)rank++;}
        cap=FX_DELAY_BYTES/count;base=rank*cap;
        unsigned groups=(fx_delay_ms(p,bpm)*441u+79u)/80u; /* 44.1 frames/ms, groups of eight */
        unsigned period=(groups+cap-1)/cap;if(!period)period=1;
        unsigned len=(groups+period/2)/period;if(!len)len=1;if(len>cap)len=cap;
        if(w->len!=len||w->period!=period){w->dp=w->dv=w->phase=0;w->ds=w->delay_out=0;w->len=len;w->period=period;}
    }else {w->len=w->dp=w->dv=w->phase=0;w->ds=w->delay_out=0;}
    if(!p->chorus)w->cp=w->cv=w->lfo=0;
    static const unsigned offsets[]={0,37,80},limits[]={37,43,48};
    for(unsigned i=0;i<3;i++){
        unsigned len=limits[i]*(50+p->reverb_size/2)/100;
        if(!p->reverb||w->rl[i]!=len){w->rp[i]=w->rv[i]=0;w->damp[i]=0;w->rl[i]=len;}
    }
    if(!cap&&!p->chorus&&!p->reverb){w->group_count=0;w->group_sum=w->group_l=w->group_r=0;return;}
    for(unsigned j=0;j<frames;){
        unsigned n=8u-w->group_count;if(n>frames-j)n=frames-j;
        if(in)for(unsigned k=0;k<n;k++)w->group_sum+=clip(in[j+k],32767);
        w->group_count=(uint8_t)(w->group_count+n);
        if(w->group_count==8u){
        int32_t sample=w->group_sum/8,a=0,b=0;
        w->group_count=0;w->group_sum=0;
        if(p->chorus){
            unsigned tri=w->lfo<32768?w->lfo:65535-w->lfo;
            unsigned tap=10+tri*(8+p->chorus_depth*32/100)/32768;
            unsigned tap2=tap+1+p->chorus_width*8/100;
            int32_t x=w->cv>=tap?expand(s->chorus[t][(w->cp+64-tap)&63]):0;
            int32_t y=w->cv>=tap2?expand(s->chorus[t][(w->cp+64-tap2)&63]):0;
            s->chorus[t][w->cp]=compact(sample);w->cp=(w->cp+1)&63;if(w->cv<64)w->cv++;
            w->lfo=(uint16_t)(w->lfo+2+p->chorus_rate*35/100);
            a+=x*p->chorus/200;b+=y*p->chorus/200;
        }
        if(cap){
            w->ds+=sample;
            if(++w->phase>=w->period){
                int32_t v=w->dv==w->len?expand(s->delay[base+w->dp]):0;
                s->delay[base+w->dp]=compact(clip(w->ds/(int)w->period+v*p->delay_feedback/100,32767));
                if(++w->dp==w->len)w->dp=0;
                if(w->dv<w->len)w->dv++;
                w->phase=0;w->ds=0;w->delay_out=v;
            }
            a+=w->delay_out*p->delay/100;b+=w->delay_out*p->delay/100;
        }
        if(p->reverb){
            int32_t v[3];
            for(unsigned i=0;i<3;i++){
                unsigned pos=offsets[i]+w->rp[i];
                v[i]=w->rv[i]==w->rl[i]?expand(s->reverb[t][pos]):0;
                w->damp[i]+=(v[i]-w->damp[i])/(1+p->reverb_damp/12);
                s->reverb[t][pos]=compact(clip(sample+w->damp[i]*(35+p->reverb_decay*59/100)/100,32767));
                if(++w->rp[i]==w->rl[i])w->rp[i]=0;
                if(w->rv[i]<w->rl[i])w->rv[i]++;
            }
            a+=(v[0]+v[1])*p->reverb/300;b+=(v[1]+v[2])*p->reverb/300;
        }
        w->group_l=a;w->group_r=b;
        }
        /* A split inside a group holds its previous wet value until the
           complete input group is available. No extra delay/LFO ticks. */
        int32_t a=w->group_l*l/128,b=w->group_r*r/128;
        for(unsigned k=0;k<n;k++){out[2*(j+k)]+=a;out[2*(j+k)+1]+=b;}
        j+=n;
    }
}
void fx_equalize(fx_state *s,const fx_eq *p,int32_t *out,unsigned frames){
    if(!p->on||!(p->low||p->mid||p->high)){s->eq_low[0]=s->eq_low[1]=s->eq_mid[0]=s->eq_mid[1]=0;return;}
    int32_t gl=db[15+p->low],gm=db[15+p->mid],gh=db[15+p->high];
    for(unsigned j=0;j<frames;j++)for(unsigned c=0;c<2;c++){
        int32_t x=clip(out[2*j+c],1048576);
        s->eq_low[c]+=(x-s->eq_low[c])/35;s->eq_mid[c]+=(x-s->eq_mid[c])/3;
        int32_t y=(s->eq_low[c]*gl+(s->eq_mid[c]-s->eq_low[c])*gm+(x-s->eq_mid[c])*gh)/128;
        out[2*j+c]=clip(y,1048576);
    }
}
