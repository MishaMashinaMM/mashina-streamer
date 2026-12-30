/* SPDX-License-Identifier: GPL-3.0-only */
#include "record.h"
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
