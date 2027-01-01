/* SPDX-License-Identifier: GPL-3.0-only */
#include "scene.h"
#include <string.h>
void sl_init(sl_scene *s){memset(s,0,sizeof *s);s->quant=2;s->channel=15;s->base=53;}
int sl_assign(sl_scene *s,unsigned t,unsigned k,const char *bank,const char *file,unsigned lane){
    if(t>=SQ_TRACKS||k>=SL_KEYS||lane>=SQ_TRACKS)return -1;
    unsigned n=(unsigned)strlen(file);char name[9]={0},check[13];
    if(n<5||n>12||mp_name(bank,check))return -1;
    memcpy(name,file,n-4);if(mp_name(name,check)||strcmp(check,file))return -1;
    sl_clip *c=&s->clip[t][k];memset(c,0,sizeof *c);memcpy(c->bank,bank,strlen(bank));memcpy(c->name,name,n-4);c->lane=(uint8_t)lane;return 0;
}
void sl_unassign(sl_scene *s,unsigned t,unsigned k){
    if(t>=SQ_TRACKS||k>=SL_KEYS)return;
    memset(&s->clip[t][k],0,sizeof s->clip[t][k]);
    /* A now-empty clip must never cause a dangling preset launch. */
    for(unsigned p=0;p<SL_PRESETS;p++)if(s->combo[p][t]==SL_PLAY+k)s->combo[p][t]=SL_KEEP;
}
static uint32_t crc(const uint8_t *p,uint32_t n){uint32_t c=~0u;while(n--){c^=*p++;for(unsigned j=0;j<8;j++)c=(c>>1)^(0xedb88320u&(0u-(c&1u)));}return ~c;}
static uint32_t get32(const uint8_t *p){return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static int clip_ok(const uint8_t *a){
    if(!a[0]){for(unsigned i=0;i<19;i++)if(a[i])return 0;return 1;}
    char tmp[13];return !a[8]&&!a[17]&&a[18]<SQ_TRACKS&&!mp_name((const char *)a,tmp)&&!mp_name((const char *)a+9,tmp);
}
static int check(const uint8_t *in,uint32_t size){
    if(size!=SL_WIRE_SIZE||memcmp(in,"MSC1",4)||in[4]>4||in[5]>63||in[6]>15||in[7]>101||in[8]||in[9]||in[10]||in[11]||crc(in,size-4)!=get32(in+size-4))return -1;
    for(unsigned i=0;i<SQ_TRACKS*SL_KEYS;i++)if(!clip_ok(in+12+i*19u))return -1;
    const uint8_t *combo=in+12+SQ_TRACKS*SL_KEYS*19u;
    for(unsigned p=0;p<SL_PRESETS;p++)for(unsigned t=0;t<SQ_TRACKS;t++){
        unsigned a=combo[p*SQ_TRACKS+t];if(a>=SL_PLAY+SL_KEYS||(a>=SL_PLAY&&!in[12u+(t*SL_KEYS+a-SL_PLAY)*19u]))return -1;
    }
    return 0;
}
int sl_encode(const sl_scene *s,uint8_t *out,uint32_t cap){
    if(cap<SL_WIRE_SIZE)return -1;
    memset(out,0,SL_WIRE_SIZE);memcpy(out,"MSC1",4);out[4]=s->quant;out[5]=s->once;out[6]=s->channel;out[7]=s->base;
    unsigned at=12;for(unsigned t=0;t<SQ_TRACKS;t++)for(unsigned k=0;k<SL_KEYS;k++){
        const sl_clip *c=&s->clip[t][k];memcpy(out+at,c->bank,9);memcpy(out+at+9,c->name,9);out[at+18]=c->lane;at+=19;
    }
    memcpy(out+at,s->combo,sizeof s->combo);at+=sizeof s->combo;uint32_t c=crc(out,at);
    for(unsigned j=0;j<4;j++)out[at++]=(uint8_t)(c>>(8*j));
    return check(out,at)?-1:(int)at;
}
int sl_decode(sl_scene *s,const uint8_t *in,uint32_t size){
    if(check(in,size))return -1;
    sl_init(s);s->quant=in[4];s->once=in[5];s->channel=in[6];s->base=in[7];
    unsigned at=12;for(unsigned t=0;t<SQ_TRACKS;t++)for(unsigned k=0;k<SL_KEYS;k++){
        sl_clip *c=&s->clip[t][k];memcpy(c->bank,in+at,9);memcpy(c->name,in+at+9,9);c->lane=in[at+18];at+=19;
    }
    memcpy(s->combo,in+at,sizeof s->combo);return 0;
}
int sl_resolve(mf_volume *v,uint32_t root,const sl_scene *s,sg_ref refs[SQ_TRACKS][SL_KEYS]){
    unsigned missing=0;memset(refs,0,SQ_TRACKS*SL_KEYS*sizeof(sg_ref));
    for(unsigned t=0;t<SQ_TRACKS;t++)for(unsigned k=0;k<SL_KEYS;k++){
        const sl_clip *c=&s->clip[t][k];if(!c->bank[0])continue;
        mf_entry bank,e;char file[13];int rc=root?mf_find_dir(v,root,c->bank,&bank):0;if(rc<0)return -1;
        if(!rc||mp_name(c->name,file)){missing++;continue;}
        rc=mf_find_file(v,bank.cluster,file,&e);if(rc<0)return -1;
        if(!rc||e.size<16||e.size>MP_WIRE_MAX){missing++;continue;}
        refs[t][k]=(sg_ref){bank.cluster,e.cluster,e.size};
    }
    return (int)missing;
}
static int source(void *ctx,uint32_t off,uint8_t *out,uint32_t n){memcpy(out,(uint8_t *)ctx+off,n);return 0;}
int sl_save(mf_volume *v,uint32_t parent,const char *name,const sl_scene *s,uint8_t *buf,int replace,mf_entry *e){
    char file[13];if(mp_name(name,file)||sl_encode(s,buf,SL_WIRE_SIZE)<0)return -1;
    memcpy(file+strlen(file)-3,"MSC",3);return mf_put(v,parent,file,SL_WIRE_SIZE,source,buf,replace,e);
}
int sl_copy_files(mf_volume *v,uint32_t from,uint32_t to){
    mf_entry root,dest,e,copied;int rc=mf_find_dir(v,from,"SCENES",&root);if(rc<=0)return rc;
    if(mf_mkdir(v,to,"SCENES",&dest))return -1;
    mf_dir d;if(mf_open_dir(v,root.cluster,&d))return -1;
    while((rc=mf_next_file(&d,&e))==1){unsigned n=(unsigned)strlen(e.name);if(n>4&&n<=12&&!strcmp(e.name+n-4,".MSC")&&mf_mut_copy(v,root.cluster,&e,dest.cluster,e.name,0,&copied,0,0))return -1;}
    return rc<0?-1:0;
}
