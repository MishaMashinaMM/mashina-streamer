/* SPDX-License-Identifier: GPL-3.0-only */
#include "usb_host.h"
#include <string.h>
static unsigned le16(const uint8_t *b){return b[0]|(unsigned)b[1]<<8;}
static uint32_t le24(const uint8_t *b){return b[0]|(uint32_t)b[1]<<8|(uint32_t)b[2]<<16;}
static const uint32_t rates[]={44100,48000,22050,11025,32000,16000};
typedef struct {
    unsigned iface,alt,kind,bin,bout,ep,packet,channels,bytes,pcm,ctl,multiple;
    uint32_t rate;
} alt_info;
static unsigned rank(uint32_t r){for(unsigned i=0;i<sizeof rates/sizeof rates[0];i++)if(rates[i]==r)return i;return 99;}
static void select_alt(const alt_info *t,uh_msc *m,uh_audio *a){
    if(t->kind==1&&t->bin&&t->bout&&!m->in){m->iface=t->iface;m->in=t->bin;m->out=t->bout;}
    if(t->kind!=2||!t->pcm||!t->ep||!t->rate||!t->channels||!t->bytes||
       (t->multiple&&!t->ctl)||t->packet<((t->rate+999u)/1000u)*t->channels*t->bytes)return;
    if(a->ep&&rank(a->rate)<=rank(t->rate))return;
    a->rate=t->rate;a->packet=t->packet;a->iface=t->iface;a->alt=t->alt;
    a->ep=t->ep;a->channels=t->channels;a->bytes=t->bytes;a->frequency_control=t->ctl;
}
int uh_parse_config(const uint8_t *b,unsigned n,uh_msc *m,uh_audio *a){
    if(n<9||b[0]!=9||b[1]!=2||le16(b+2)!=n||!b[5])return -1;
    uh_msc mm=*m;uh_audio aa=*a;mm.in=mm.out=aa.ep=0;alt_info t={0};unsigned cs_ep=0;
    for(unsigned off=9;off<n;){
        const uint8_t *p=b+off;unsigned len=p[0];if(len<2||len>n-off)return -1;
        if(p[1]==4){
            if(len<9)return -1;
            select_alt(&t,&mm,&aa);t=(alt_info){0};cs_ep=0;
            t.iface=p[2];t.alt=p[3];
            if(!p[3]&&p[5]==8&&p[6]==6&&p[7]==0x50)t.kind=1;
            if(p[3]&&p[5]==1&&p[6]==2&&!p[7])t.kind=2;
        }else if(p[1]==5){
            if(len<7)return -1;
            unsigned ep=p[2]&15u,packet=le16(p+4);cs_ep=0;
            if(ep&&!(p[2]&0x70u)){
                if(t.kind==1&&(p[3]&3u)==2&&packet==64){if(p[2]&128)t.bin=ep;else t.bout=ep;}
                if(t.kind==2&&(p[2]&128)&&(p[3]&0x33u)==1&&p[6]==1&&packet&&packet<=384&&!t.ep){
                    t.ep=ep;t.packet=packet;cs_ep=1;
                }
            }
        }else if(t.kind==2&&p[1]==0x24&&len>=3){
            if(p[2]==1&&len>=7)t.pcm=le16(p+5)==1;
            if(p[2]==2&&len>=8&&p[3]==1){
                unsigned c=p[4],bytes=p[5],bits=p[6],nr=p[7];
                if((c==1||c==2)&&(bytes==2||bytes==3)&&bits==bytes*8u){
                    t.channels=c;t.bytes=bytes;t.multiple=nr!=1;
                    if(nr){if(len<8u+3u*nr)return -1;
                        for(unsigned i=0;i<nr;i++){uint32_t r=le24(p+8+3*i);if(rank(r)<rank(t.rate))t.rate=r;}
                    }else{if(len<14)return -1;uint32_t lo=le24(p+8),hi=le24(p+11);
                        for(unsigned i=0;i<sizeof rates/sizeof rates[0];i++)if(rates[i]>=lo&&rates[i]<=hi){t.rate=rates[i];break;}
                    }
                }
            }
        }else if(t.kind==2&&cs_ep&&p[1]==0x25&&len>=4&&p[2]==1)t.ctl=p[3]&1u;
        off+=len;
    }
    select_alt(&t,&mm,&aa);mm.configuration=aa.configuration=b[5];*m=mm;*a=aa;return 0;
}
typedef struct {uh_control ctl;uh_wait wait;void *ctx;uint8_t *b;unsigned cap;} bus;
static int control(bus *u,unsigned addr,unsigned mps,unsigned rt,unsigned rq,unsigned val,unsigned idx,unsigned n){
    if(n>u->cap)return -1;
    return u->ctl(u->ctx,addr,mps,rt,rq,val,idx,u->b,n);
}
static int enum_one(bus *u,unsigned addr,unsigned port,uh_msc *m,uh_audio *a,unsigned *hub){
    if(control(u,0,8,0x80,6,0x100,0,8)!=8||u->b[0]!=18||u->b[1]!=1)return -1;
    unsigned mps=u->b[7];if(mps!=8&&mps!=16&&mps!=32&&mps!=64)return -1;
    if(control(u,0,mps,0,5,addr,0,0)<0)return -1;
    u->wait(u->ctx,5);
    if(control(u,addr,mps,0x80,6,0x100,0,18)!=18||u->b[0]!=18||u->b[1]!=1||!u->b[17])return -1;
    *hub=u->b[4]==9;
    if(control(u,addr,mps,0x80,6,0x200,0,9)!=9||u->b[0]!=9||u->b[1]!=2)return -1;
    unsigned len=le16(u->b+2);if(len<9||len>u->cap)return -1;
    if(control(u,addr,mps,0x80,6,0x200,0,len)!=(int)len)return -1;
    *m=(uh_msc){0};*a=(uh_audio){0};
    if(uh_parse_config(u->b,len,m,a))return -1;
    m->address=a->address=addr;m->mps=a->mps=mps;m->port=a->port=port;
    if(!*hub&&!m->in&&!a->ep)return 0;
    if(control(u,addr,mps,0,9,m->configuration,0,0)<0)return -1;
    return 0;
}
int uh_discover(uh_devices *d,uh_control ctl,uh_wait wait,void *ctx,uint8_t *scratch,unsigned cap){
    if(!d||!ctl||!wait||!scratch||cap<64)return -1;
    *d=(uh_devices){0};bus u={ctl,wait,ctx,scratch,cap};uh_msc m;uh_audio a;unsigned hub;
    if(enum_one(&u,1,0,&m,&a,&hub))return -1;
    if(!hub){d->msc=m;d->audio=a;return m.in?0:-1;}
    d->hub_address=1;d->hub_mps=m.mps;
    if(control(&u,1,m.mps,0xa0,6,0x2900,0,7)!=7||scratch[1]!=0x29||!scratch[2]||scratch[2]>7)return -1;
    unsigned ports=scratch[2],delay=2u*scratch[5];d->hub_ports=ports;
    for(unsigned p=1;p<=ports;p++)if(control(&u,1,d->hub_mps,0x23,3,8,p,0)<0)return -1;
    wait(ctx,(delay>100?delay:100)+100);
    for(unsigned p=1;p<=ports;p++){
        if(control(&u,1,d->hub_mps,0xa3,0,0,p,4)!=4)return -1;
        unsigned st=le16(scratch),change=le16(scratch+2);
        if(!(st&1u)||(st&0x608u))continue; /* disconnected, LS/HS or overcurrent */
        if((change&1u)&&control(&u,1,d->hub_mps,0x23,1,16,p,0)<0)return -1;
        if(control(&u,1,d->hub_mps,0x23,3,4,p,0)<0)return -1;
        unsigned ready=0;
        for(unsigned t=0;t<100;t++){
            wait(ctx,5);
            if(control(&u,1,d->hub_mps,0xa3,0,0,p,4)!=4)return -1;
            st=le16(scratch);change=le16(scratch+2);
            if(!(st&1u))break;
            if((change&16u)&&!(st&16u)){ready=1;break;}
        }
        if(!ready||!(st&2u)||(st&0x608u))return -1; /* no further addr0 enumeration if reset uncertain */
        if(control(&u,1,d->hub_mps,0x23,1,20,p,0)<0)return -1;
        wait(ctx,20);
        if(enum_one(&u,1+p,p,&m,&a,&hub))return -1;
        if(hub)continue; /* no cascaded hub */
        if(m.in&&!d->msc.in)d->msc=m;
        if(a.ep&&!d->audio.ep)d->audio=a;
    }
    return d->msc.in?0:-1;
}

/* A valid SET_CUR ACK is sufficient if GET_CUR explicitly stalls; some
   UAC1 devices do not implement readback. Conversely, a SET_CUR stall may
   mean a fixed rate, so only accept it if GET_CUR confirms the exact rate.
   Never accept a timeout, malformed reply or confirmed rate mismatch. */
unsigned uh_audio_activate(const uh_audio *a,uh_control ctl,void *ctx){
    if(!a||!ctl||!a->ep||ctl(ctx,a->address,a->mps,1,11,a->alt,a->iface,0,0)!=0)return UH_ACT_ALT;
    if(!a->frequency_control)return UH_ACT_OK;
    uint8_t b[3]={(uint8_t)a->rate,(uint8_t)(a->rate>>8),(uint8_t)(a->rate>>16)};
    int set=ctl(ctx,a->address,a->mps,0x22,1,0x100,0x80u|a->ep,b,3);
    if(set!=3&&set!=UH_CTL_STALL)return UH_ACT_SET_RATE;
    int get=ctl(ctx,a->address,a->mps,0xa2,0x81,0x100,0x80u|a->ep,b,3);
    if(get==UH_CTL_STALL&&set==3)return UH_ACT_OK;
    if(get!=3)return UH_ACT_GET_RATE;
    return le24(b)==a->rate?UH_ACT_OK:UH_ACT_RATE_MISMATCH;
}

/* A conservative initial admission window: audio first; require a 500 us
   guard before the next frame to start a 64-byte MSC packet. This bounds
   admission, not completion: NAKs can keep a real controller busy longer. */
void uh_schedule_reset(uh_schedule *s){*s=(uh_schedule){0};s->bulk_window_us=UH_BULK_WINDOW_US;}
/* Give storage a short idle interval at confirmed WRITE data sector boundaries
   while the PCM ring has ample space. Remove added pacing under pressure.
   A recent long terminal transfer also narrows the admission window; this
   cannot bound a hardware NAK loop once it has begun. */
unsigned uh_record_bulk_window(unsigned queued,unsigned last_bulk_us){
    return queued<UH_RECORD_PRESSURE_BYTES&&last_bulk_us>400u?400u:UH_BULK_WINDOW_US;
}
unsigned uh_record_write_pause(unsigned queued,unsigned last_bulk_us){
    if(queued>=UH_RECORD_PRESSURE_BYTES)return 0;
    return last_bulk_us>400u?2000u:1000u;
}
static int observe(uh_schedule *s,unsigned frame,uint32_t now){
    frame&=2047u;
    if(!s->observed){s->observed=1;s->frame=frame;s->edge_us=s->seen_us=now;s->audio_done=1;return 0;}
    unsigned delta=(frame-s->frame)&2047u;
    if(delta){
        /* Before the first observed SOF edge no capture has begun. A delayed
           initial synchronization must not look like a lost recorded frame. */
        if(!s->failed&&s->observed==2){if(delta!=1)s->failed=UH_FAULT_GAP;else if(!s->audio_done)s->failed=UH_FAULT_DEADLINE;}
        s->frame=frame;s->edge_us=s->seen_us;s->audio_done=0;s->observed=2;
    }else if(!s->failed&&now-s->edge_us>25000u)s->failed=UH_FAULT_FROZEN; /* frozen SOF */
    s->seen_us=now;return s->failed?-1:0;
}
unsigned uh_schedule_next(uh_schedule *s,unsigned frame,uint32_t now,unsigned pending){
    /* Caller must poll the active hardware endpoint, never switch owners. */
    if(s->owner){(void)observe(s,frame,now);return UH_WAIT;}
    if(s->failed||observe(s,frame,now))return UH_ERROR;
    if(s->observed<2)return UH_WAIT;
    if(!s->audio_done)s->owner=UH_AUDIO;
    else if(pending&&now-s->edge_us<s->bulk_window_us)s->owner=UH_BULK;
    else return UH_WAIT;
    return s->owner;
}
int uh_schedule_complete(uh_schedule *s,unsigned owner,unsigned frame,uint32_t now,int ok){
    if(!s->owner||owner!=s->owner)return -1; /* retain ownership on caller bug */
    s->owner=0;
    if(!ok&&!s->failed)s->failed=UH_FAULT_TERMINAL;
    if(owner==UH_AUDIO&&((frame-s->frame)&2047u)==0)s->audio_done=1;
    /* Audio that completes in a later frame is ambiguous: fail closed. */
    if(observe(s,frame,now)||s->failed)return -1;
    return 0;
}
