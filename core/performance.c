/* SPDX-License-Identifier: GPL-3.0-only */
#include "performance.h"
#include <string.h>
_Static_assert(sizeof(pr_work)<39620u,"performance take must fit reusable CHOP region");
static unsigned get16(const uint8_t *p){return p[0]|(unsigned)p[1]<<8;}
static uint32_t get32(const uint8_t *p){return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static void put16(uint8_t *p,unsigned x){p[0]=(uint8_t)x;p[1]=(uint8_t)(x>>8);}
static void put32(uint8_t *p,uint32_t x){for(unsigned j=0;j<4;j++)p[j]=(uint8_t)(x>>(8*j));}
static uint32_t crc(const uint8_t *p,uint32_t n){
    uint32_t c=~0u;while(n--){c^=*p++;for(unsigned j=0;j<8;j++)c=(c>>1)^(0xedb88320u&(0u-(c&1u)));}return ~c;
}
static int name_ok(const char *s){char file[13];return !mp_name(s,file);}
static int settings(unsigned mode,unsigned beats,unsigned unit,unsigned bpm){return mode<=PR_SCENE&&sq_meter_valid(beats,unit)&&bpm>=40u&&bpm<=240u;}
void pr_init(pr_take *p,unsigned mode,unsigned beats,unsigned unit,unsigned bpm){
    memset(p,0,sizeof *p);p->mode=(uint8_t)mode;p->beats=(uint8_t)beats;p->unit=(uint8_t)unit;p->bpm=(uint8_t)bpm;
}
int pr_reference(pr_take *p,const char *bank,const char *name,unsigned lane){
    if(!name_ok(bank)||!name_ok(name)||lane>=SQ_TRACKS)return -1;
    for(unsigned i=0;i<p->refs;i++)if(p->ref[i].lane==lane&&!strcmp(p->ref[i].bank,bank)&&!strcmp(p->ref[i].name,name))return (int)(PR_PLAY+i);
    if(p->refs>=PR_REFS)return -1;
    pr_ref *r=&p->ref[p->refs];memset(r,0,sizeof *r);memcpy(r->bank,bank,strlen(bank));memcpy(r->name,name,strlen(name));r->lane=(uint8_t)lane;
    return (int)(PR_PLAY+p->refs++);
}
static int event_ok(const pr_event *e,unsigned mode,unsigned refs){
    if(e->at>=PR_MAX_TIME||(e->once&~63u))return 0;
    unsigned active=0;for(unsigned t=0;t<6;t++){
        unsigned cmd=e->cmd[t];if(cmd>=PR_PLAY+refs||(mode==PR_SONG&&t&&cmd)||((e->once&(1u<<t))&&cmd<PR_PLAY))return 0;
        active|=cmd;
    }return !!active;
}
int pr_append(pr_take *p,const pr_event *e){
    if(!event_ok(e,p->mode,p->refs)||(!p->count&&e->at>=SQ_PHASES))return -1;
    if(p->count){
        pr_event *last=&p->event[p->count-1u];
        if(e->at<last->at)return -1;
        /* At the capture resolution, the last action for each lane wins. */
        if(e->at==last->at){
            for(unsigned t=0;t<6;t++)if(e->cmd[t]){last->cmd[t]=e->cmd[t];last->once=(uint8_t)((last->once&~(1u<<t))|(e->once&(1u<<t)));}
            return 0;
        }
    }
    if(p->count>=PR_EVENTS)return -1;
    p->event[p->count++]=*e;return 0;
}
int pr_valid(const pr_take *p){
    if(!settings(p->mode,p->beats,p->unit,p->bpm)||!p->count||p->count>PR_EVENTS||p->refs>PR_REFS||p->end>PR_MAX_TIME||p->end<=p->event[p->count-1u].at)return 0;
    for(unsigned i=0;i<p->refs;i++)if(p->ref[i].bank[8]||p->ref[i].name[8]||!name_ok(p->ref[i].bank)||!name_ok(p->ref[i].name)||p->ref[i].lane>=6u)return 0;
    for(unsigned i=0;i<p->count;i++)if(!event_ok(&p->event[i],p->mode,p->refs)||(i&&p->event[i].at<=p->event[i-1u].at))return 0;
    return 1;
}
int pr_remove(pr_take *p,unsigned row){
    if(row>=p->count)return -1;
    for(unsigned i=row+1;i<p->count;i++)p->event[i-1u]=p->event[i];
    p->count--;return 0;
}
int pr_shift(pr_take *p,unsigned row,uint32_t at){
    if(row>=p->count||at>=p->end||(row&&at<=p->event[row-1u].at)||(row+1u<p->count&&at>=p->event[row+1u].at))return -1;
    p->event[row].at=at;return 0;
}
int pr_encode(const pr_take *p,uint8_t *out,uint32_t cap){
    if(!pr_valid(p))return -1;
    unsigned size=20u+p->refs*19u+p->count*17u+4u;if(size>cap)return -1;
    memset(out,0,20);memcpy(out,"MPR1",4);put16(out+4,p->count);put16(out+6,p->refs);put32(out+8,p->end);
    out[12]=p->mode;out[13]=p->beats;out[14]=p->unit;out[15]=p->bpm;
    unsigned at=20;
    for(unsigned i=0;i<p->refs;i++){const pr_ref *r=&p->ref[i];memcpy(out+at,r->bank,9);memcpy(out+at+9,r->name,9);out[at+18]=r->lane;at+=19;}
    for(unsigned i=0;i<p->count;i++){const pr_event *e=&p->event[i];put32(out+at,e->at);for(unsigned t=0;t<6;t++)put16(out+at+4+2*t,e->cmd[t]);out[at+16]=e->once;at+=17;}
    put32(out+at,crc(out,at));return (int)size;
}
int pr_decode(pr_take *p,const uint8_t *in,uint32_t size){
    if(size<24u||size>PR_WIRE_MAX||memcmp(in,"MPR1",4)||get32(in+16)||crc(in,size-4)!=get32(in+size-4))return -1;
    unsigned count=get16(in+4),refs=get16(in+6);uint32_t end=get32(in+8);
    if(!settings(in[12],in[13],in[14],in[15])||!count||count>PR_EVENTS||refs>PR_REFS||end>PR_MAX_TIME||size!=24u+refs*19u+count*17u)return -1;
    unsigned at=20;
    for(unsigned i=0;i<refs;i++,at+=19)if(in[at+8]||in[at+17]||!name_ok((const char *)in+at)||!name_ok((const char *)in+at+9)||in[at+18]>=6u)return -1;
    uint32_t last=0;
    for(unsigned i=0;i<count;i++,at+=17){pr_event e={0};e.at=get32(in+at);for(unsigned t=0;t<6;t++)e.cmd[t]=(uint16_t)get16(in+at+4+2*t);e.once=in[at+16];if(!event_ok(&e,in[12],refs)||(i&&e.at<=last)||e.at>=end)return -1;last=e.at;}
    /* All bytes validated before publishing the new take. */
    pr_init(p,in[12],in[13],in[14],in[15]);p->count=(uint16_t)count;p->refs=(uint16_t)refs;p->end=end;at=20;
    for(unsigned i=0;i<refs;i++,at+=19){memcpy(p->ref[i].bank,in+at,9);memcpy(p->ref[i].name,in+at+9,9);p->ref[i].lane=in[at+18];}
    for(unsigned i=0;i<count;i++,at+=17){pr_event *e=&p->event[i];e->at=get32(in+at);for(unsigned t=0;t<6;t++)e->cmd[t]=(uint16_t)get16(in+at+4+2*t);e->once=in[at+16];}
    return 0;
}
int pr_resolve(mf_volume *v,uint32_t root,const pr_take *p,sg_ref *refs){
    if(!pr_valid(p))return -1;
    memset(refs,0,PR_REFS*sizeof *refs);
    /* Resolve only referenced commands; a canceled request may have left
       an unused dictionary entry, which need not exist on disk. */
    for(unsigned i=0;i<p->count;i++)for(unsigned t=0;t<6;t++)if(p->event[i].cmd[t]>=PR_PLAY){
        unsigned id=p->event[i].cmd[t]-PR_PLAY;if(refs[id].cluster)continue;
        const pr_ref *r=&p->ref[id];mf_entry dir,e;char file[13];
        if(!root||mf_find_dir(v,root,r->bank,&dir)!=1||mp_name(r->name,file)||mf_find_file(v,dir.cluster,file,&e)!=1||e.size<16||e.size>MP_WIRE_MAX)return -1;
        refs[id]=(sg_ref){dir.cluster,e.cluster,e.size};
    }return 0;
}
static int source(void *ctx,uint32_t off,uint8_t *out,uint32_t n){memcpy(out,(uint8_t *)ctx+off,n);return 0;}
int pr_save(mf_volume *v,uint32_t parent,const char *name,const pr_take *p,uint8_t *scratch,int replace,mf_entry *e){
    char file[13];if(mp_name(name,file))return -1;memcpy(file+strlen(file)-3,"MPR",3);
    int n=pr_encode(p,scratch,PR_WIRE_MAX);return n<0?-1:mf_put(v,parent,file,(uint32_t)n,source,scratch,replace,e);
}
int pr_copy_files(mf_volume *v,uint32_t source_dir,uint32_t dest){
    mf_entry root,to,e,copied;int rc=mf_find_dir(v,source_dir,"TAKES",&root);if(rc<=0)return rc;
    if(mf_mkdir(v,dest,"TAKES",&to))return -1;
    mf_dir d;if(mf_open_dir(v,root.cluster,&d))return -1;
    while((rc=mf_next_file(&d,&e))==1){unsigned n=(unsigned)strlen(e.name);char ext[5]={0};if(n>4&&n<=12)for(unsigned j=0;j<4;j++){char ch=e.name[n-4+j];ext[j]=ch>='a'&&ch<='z'?ch-32:ch;}
        if((!strcmp(ext,".MPR")||!strcmp(ext,".WAV"))&&mf_mut_copy(v,root.cluster,&e,to.cluster,e.name,0,&copied,0,0))return -1;
    }return rc<0?-1:0;
}
