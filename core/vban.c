/* SPDX-License-Identifier: GPL-3.0-only */
#include "vban.h"
#include <string.h>

static uint32_t le32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static int copy_name(char dst[17],const uint8_t *src,unsigned max){
    unsigned n=0;
    memset(dst,0,17);
    for(;n<max&&src[n];n++){
        if(src[n]<32||src[n]>126)return -1;
        dst[n]=(char)src[n];
    }
    return n?0:-1;
}
int vb_parse(const uint8_t *d,unsigned len,vb_packet *p){
    if(!d||!p||len<VB_HEADER||len>VB_MAX_PACKET||memcmp(d,"VBAN",4)||
       (d[4]&0xe0u)||d[7]!=1u||d[6]>1)return -1;
    uint32_t rate;
    switch(d[4]){
    case 3:rate=48000;break;
    case 8:rate=16000;break;
    case 9:rate=32000;break;
    case 14:rate=11025;break;
    case 15:rate=22050;break;
    case 16:rate=44100;break;
    default:return -1;
    }
    unsigned channels=d[6]+1u,frames=d[5]+1u,bytes=frames*channels*2u;
    if(len!=VB_HEADER+bytes||copy_name(p->name,d+8,16))return -1;
    p->rate=rate;p->channels=channels;p->frames=frames;p->bytes=bytes;
    p->sequence=le32(d+24);p->pcm=d+VB_HEADER;return 0;
}
int vb_receiver_init(vb_receiver *r,sr_capture *c,const char *name){
    if(!r||!c||!c->in_rate||(c->channels!=1&&c->channels!=2)||c->bytes!=2||c->failed||c->packets||c->used)return -1;
    char filter[17]={0};
    if(name){
        unsigned n=0;while(n<17&&name[n])n++;
        if(!n||n>16||copy_name(filter,(const uint8_t *)name,n))return -1;
    }
    memset(r,0,sizeof *r);r->capture=c;memcpy(r->name,filter,sizeof filter);return 0;
}
static int interrupted(vb_receiver *r,unsigned reason){sr_capture_fail(r->capture,reason);return -1;}
static int feed(vb_receiver *r,const uint8_t *data,unsigned len){
    if(sr_capture_network(r->capture,data,len))return -1;
    ++r->accepted;++r->next;return 0;
}
int vb_receiver_push(vb_receiver *r,uint32_t ip,const uint8_t *data,unsigned len,uint32_t now){
    if(!r||!r->capture||r->capture->failed)return -1;
    if(r->capture->full)return 0;
    vb_packet p;
    if(vb_parse(data,len,&p)){r->invalid++;return 0;}
    if(!ip||(r->name[0]&&memcmp(r->name,p.name,17))||(r->locked&&ip!=r->source_ip)){
        r->ignored++;return 0;
    }
    if(p.rate!=r->capture->in_rate||p.channels!=r->capture->channels){
        if(r->locked)return interrupted(r,SR_FAIL_NET_FORMAT);
        r->ignored++;return 0;
    }
    if(!r->locked){
        r->locked=1;r->source_ip=ip;r->next=p.sequence;
        memcpy(r->name,p.name,17);
    }
    /* Unsigned subtraction handles wrap; old sequence numbers are ignored.
       Future packets up to the bounded window can arrive out of order. */
    uint32_t delta=p.sequence-r->next;
    if(delta>=0x80000000u){r->duplicates++;return 0;}
    if(delta>VB_REORDER){r->missing++;return interrupted(r,SR_FAIL_NET_GAP);}
    if(delta){
        vb_slot *s=&r->slots[p.sequence%VB_REORDER];
        if(s->present){
            if(s->sequence!=p.sequence){r->missing++;return interrupted(r,SR_FAIL_NET_GAP);}
            r->duplicates++;return 0;
        }
        s->sequence=p.sequence;s->bytes=(uint16_t)p.bytes;s->present=1;
        memcpy(s->pcm,p.pcm,p.bytes);r->queued++;r->reordered++;
        if(!r->gap){r->gap=1;r->gap_at=now;}
        r->last_rx=now;return 1;
    }
    r->last_rx=now;
    if(feed(r,p.pcm,p.bytes))return -1;
    while(r->queued&&!r->capture->full){
        vb_slot *s=&r->slots[r->next%VB_REORDER];
        if(!s->present||s->sequence!=r->next)break;
        if(feed(r,s->pcm,s->bytes))return -1;
        s->present=0;r->queued--;
    }
    /* A new gap starts only after actual forward progress. */
    r->gap=!!r->queued;r->gap_at=now;
    return 1;
}
int vb_receiver_poll(vb_receiver *r,uint32_t now){
    if(!r||!r->capture||r->capture->failed)return -1;
    if(!r->locked||r->capture->full)return 0;
    if(r->gap&&now-r->gap_at>=VB_GAP_MS){r->missing++;return interrupted(r,SR_FAIL_NET_GAP);}
    if(now-r->last_rx>=VB_IDLE_MS)return interrupted(r,SR_FAIL_NET_TIMEOUT);
    return 0;
}
