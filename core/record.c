/* SPDX-License-Identifier: GPL-3.0-only */
#include "record.h"
#include "pitch.h"
#include <string.h>
static unsigned lower(unsigned c){return c>='A'&&c<='Z'?c+32u:c;}
static unsigned rec_number(const char *s){
    if(lower((uint8_t)s[0])!='r'||lower((uint8_t)s[1])!='e'||lower((uint8_t)s[2])!='c')return 0;
    unsigned n=0,i=3;
    while(i<8&&s[i]>='0'&&s[i]<='9'){n=n*10u+(unsigned)(s[i]-'0');i++;}
    if(i<6||s[i]!='.'||lower((uint8_t)s[i+1])!='w'||lower((uint8_t)s[i+2])!='a'||lower((uint8_t)s[i+3])!='v'||s[i+4])return 0;
    return n;
}
int sr_next_name(mf_volume *v,uint32_t parent,char name[13]){
    unsigned max=0;
    for(unsigned dirs=0;dirs<2;dirs++){
        mf_dir d;mf_entry e;if(mf_open_dir(v,parent,&d))return -1;
        int rc;while((rc=dirs?mf_next_dir(&d,&e):mf_next_file(&d,&e))==1){
            unsigned n=rec_number(e.name);if(n>max)max=n;
        }
        if(rc<0)return -1;
    }
    if(max>=99999u)return -2;
    unsigned n=max+1u,digits=n>=10000u?5u:n>=1000u?4u:3u;
    memcpy(name,"rec",3);
    for(unsigned i=digits;i;i--){name[2u+i]=(char)('0'+n%10u);n/=10u;}
    memcpy(name+3u+digits,".wav",5);return 0;
}
int sr_destination(mf_volume *v,uint32_t root,uint32_t *samples,uint32_t *recordings,char name[13]){
    mf_entry e,base;
    if(!v->writing||mf_find_dir(v,v->root,"STREAMER",&base)!=1||base.cluster!=root)return -1;
    if(mf_mkdir(v,root,"SAMPLES",&e))return -1;
    *samples=e.cluster;
    if(mf_mkdir(v,*samples,"RECORDINGS",&e))return -1;
    *recordings=e.cluster;return sr_next_name(v,*recordings,name);
}

void sr_bank_name(char name[8],unsigned bank){
    memcpy(name,"rec",3);for(unsigned i=6;i>3;i--){name[i-1]=(char)('0'+bank%10u);bank/=10u;}name[6]=0;
}
void sr_note_name(char name[13],unsigned note){
    memcpy(name,"note",4);for(unsigned i=7;i>4;i--){name[i-1]=(char)('0'+note%10u);note/=10u;}memcpy(name+7,".wav",5);
}
int sr_instrument_destination(mf_volume *v,uint32_t root,uint32_t *inst,uint32_t *folder,char name[13],unsigned bank,unsigned note){
    mf_entry e;
    if(!v->writing||!bank||bank>999||note>127||mf_find_dir(v,v->root,"STREAMER",&e)!=1||e.cluster!=root)return -1;
    if(mf_mkdir(v,root,"INSTRUMENTS",&e))return -1;
    *inst=e.cluster;char b[8];sr_bank_name(b,bank);
    if(mf_mkdir(v,*inst,b,&e))return -1;
    *folder=e.cluster;sr_note_name(name,note);
    int a=mf_find_file(v,*folder,name,&e),d=mf_find_dir(v,*folder,name,&e);
    if(a<0||d<0)return -1;
    if(a||d)return -2;
    mf_dir list;if(mf_open_dir(v,*folder,&list))return -1;
    while((a=mf_next_wav(&list,&e))==1)if(pv_note_number(e.name)==(int)note)return -2;
    return a<0?-1:0;
}

#define SR_WIFI_BYTES 30u
static uint32_t identity_check(const uint8_t *p){
    uint32_t h=2166136261u;for(unsigned i=0;i<26;i++)h=(h^p[i])*16777619u;return h;
}
static int identity_source(void *ctx,uint32_t off,uint8_t *dst,uint32_t n){
    if(off>SR_WIFI_BYTES||n>SR_WIFI_BYTES-off)return -1;
    memcpy(dst,(uint8_t *)ctx+off,n);return 0;
}
int sr_wifi_identity(mf_volume *v,uint32_t root,void (*random)(uint8_t *,uint8_t),mf_sector_fn write,int (*sync)(void *),uint8_t mac[6],char pass[17]){
    uint8_t p[SR_WIFI_BYTES];mf_entry e;
    if(!v||!random||!mac||!pass||v->writing||v->write_failed||
       mf_find_dir(v,v->root,"STREAMER",&e)!=1||e.cluster!=root)return -1;
    int rc=mf_find_file(v,root,"WIFI.KEY",&e);
    if(rc<0)return -1;
    if(!rc){
        if(mf_find_dir(v,root,"WIFI.KEY",&e)!=0)return -1;
        memcpy(p,"SWP1",4);random(p+4,22);p[4]=(p[4]&0xfcu)|2u;
        static const char hex[]="0123456789ABCDEF";
        for(unsigned i=10;i<26;i++)p[i]=(uint8_t)hex[p[i]&15u];
        uint32_t check=identity_check(p);for(unsigned i=0;i<4;i++)p[26+i]=(uint8_t)(check>>(8*i));
        rc=mf_write_begin(v,write,sync);if(rc)return rc;
        rc=mf_put(v,root,"WIFI.KEY",sizeof p,identity_source,p,0,&e);
        if(mf_write_end(v))rc=-1;
        if(rc)return -1;
    }
    mf_file f;if(e.size!=sizeof p||mf_open(v,&f,&e)||mf_read_at(&f,0,p,sizeof p))return -1;
    if(memcmp(p,"SWP1",4)||(p[4]&3u)!=2u)return -1;
    uint32_t check=identity_check(p);for(unsigned i=0;i<4;i++)if(p[26+i]!=(uint8_t)(check>>(8*i)))return -1;
    for(unsigned i=10;i<26;i++)if(!((p[i]>='0'&&p[i]<='9')||(p[i]>='A'&&p[i]<='F')))return -1;
    memcpy(mac,p+4,6);memcpy(pass,p+10,16);pass[16]=0;return 0;
}
