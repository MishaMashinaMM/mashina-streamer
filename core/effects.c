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
        p->resonance<=100&&p->filter_dry<=100&&p->crush<=15&&p->crush_dry<=100&&p->down<=63&&p->down_dry<=100;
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
    if(p->drive){
        int32_t d=clip(x,262144)*(100+7*(int32_t)p->drive)/100;
        x=wet(x,clip(d,32767),100-p->drive);
    }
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
void fx_returns(fx_state *s,int32_t *out,unsigned frames,unsigned mask){
    static const unsigned len[3]={109,127,148},base[3]={0,109,236};
    if(!(mask&1))s->cp=s->cv=s->lfo=0;
    if(!(mask&2)){s->dp=s->dv=s->delay_phase=0;s->delay_input=s->delay_out=0;}
    if(!(mask&4))for(unsigned i=0;i<3;i++)s->rp[i]=s->rv[i]=0;
    for(unsigned j=0;j<frames;j+=4){
        unsigned n=frames-j<4?frames-j:4;int32_t l=0,r=0;
        if(mask&1){
            unsigned tri=s->lfo<8192?s->lfo:16383-s->lfo;
            unsigned tap=55+tri/64,idx=(s->cp+256-tap)&255;
            int32_t a=s->cv>=tap?s->chorus[idx]:0,b=s->cv>=tap+15?s->chorus[(idx+241)&255]:0;
            s->chorus[s->cp]=(int16_t)clip(s->send[0][j/4]/(int)n,32767);
            s->cp=(s->cp+1)&255;if(s->cv<256)s->cv++;
            s->lfo=(s->lfo+1)&16383;l+=a/2;r+=b/2;
        }
        if(mask&2){
            /* 185.8 ms at 5.5125 kHz, compact feedback tail. */
            int32_t in=s->send[1][j/4]/(int)n;
            if(s->delay_phase){
                int32_t a=s->dv==1024?expand(s->delay[s->dp]):0;
                s->delay[s->dp]=compact(clip((s->delay_input+in)/2+a*2/5,32767));
                s->dp=(s->dp+1)&1023;if(s->dv<1024)s->dv++;
                s->delay_out=a;s->delay_phase=0;
            }else{s->delay_input=in;s->delay_phase=1;}
            l+=s->delay_out/2;r+=s->delay_out/2;
        }
        if(mask&4){
            int32_t in=s->send[2][j/4]/(int)n,a[3];
            for(unsigned i=0;i<3;i++){
                unsigned pos=base[i]+s->rp[i];
                a[i]=s->rv[i]==len[i]?s->reverb[pos]:0;
                s->reverb[pos]=(int16_t)clip(in+a[i]*4/5,32767);
                if(++s->rp[i]==len[i])s->rp[i]=0;
                if(s->rv[i]<len[i])s->rv[i]++;
            }
            l+=(a[0]+a[1])/4;r+=(a[1]+a[2])/4;
        }
        for(unsigned k=0;k<n;k++){out[2*(j+k)]+=l;out[2*(j+k)+1]+=r;}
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
