/* SPDX-License-Identifier: GPL-3.0-only */
#include "live_take.h"
#include <string.h>
#include "macros.h"
_Static_assert(sizeof(lt_work)<=39620u,"live take fits existing CHOP workspace");
_Static_assert(sizeof(lt_cmd)==20u,"portable command layout");
static uint32_t g32(const uint8_t *p){return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static unsigned g16(const uint8_t *p){return p[0]|(unsigned)p[1]<<8;}
static void p32(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));}
static uint32_t update(uint32_t c,const uint8_t *p,unsigned n){while(n--){c^=*p++;for(unsigned i=0;i<8;i++)c=(c>>1)^(0xedb88320u&(0u-(c&1u)));}return c;}
static uint32_t crc(const uint8_t *p,unsigned n){return ~update(~0u,p,n);}
static int settings(const lt_info *i){return i->type<=LT_BOTH&&i->mode<=PR_SCENE&&sq_meter_valid(i->beats,i->unit)&&i->bpm>=40u&&i->bpm<=240u&&(i->count||i->type)&&i->count<=LT_MAX_ROWS&&i->end&&i->end<=LT_MAX_TIME;}
int lt_header_encode(const lt_info *i,uint8_t h[LT_HEADER]){
    if(!settings(i))return -1;
    memset(h,0,LT_HEADER);memcpy(h,i->type?"MPR3":"MPR2",4);h[16]=i->type;p32(h+4,i->count);p32(h+8,i->end);h[12]=i->mode;h[13]=i->beats;h[14]=i->unit;h[15]=i->bpm;p32(h+40,crc(h,40));return 0;
}
static int cmd_valid(const lt_cmd *c){
    unsigned op=c->op&~LT_ONCE;char f[13];
    if(op>PR_PLAY||(op!=PR_PLAY&&(c->op&LT_ONCE)))return 0;
    if(op==PR_PLAY)return c->lane<6&&!c->bank[8]&&!c->name[8]&&!mp_name(c->bank,f)&&!mp_name(c->name,f);
    return !c->lane&&!c->bank[0]&&!c->name[0];
}
void lt_motion_row(lt_row *r,uint32_t at,unsigned key,unsigned value){
    memset(r,0,sizeof *r);r->at=at;r->cmd[0].op=LT_AUTO;r->cmd[0].lane=(uint8_t)key;r->cmd[0].bank[0]=(char)value;
}
uint32_t lt_motion_length(const lt_row *r){return g32((const uint8_t *)r->cmd[0].bank+1);}
unsigned lt_motion_end_value(const lt_row *r){return (uint8_t)r->cmd[0].bank[5];}
int lt_motion_ramp(lt_row *r,unsigned end,uint32_t length){
    unsigned key=r->cmd[0].lane;
    if(!lt_is_motion(r)||key>=SG_AUTO_KEYS||!length||length>LT_RAMP_MAX||r->at>LT_MAX_TIME-length||(uint8_t)r->cmd[0].bank[0]==SG_AUTO_RELEASE||end>cc_specs[key%SQ_AUTO_TARGETS].max)return -1;
    p32((uint8_t *)r->cmd[0].bank+1,length);r->cmd[0].bank[5]=(char)end;return 0;
}
static int motion_valid(const lt_row *r){
    unsigned key=r->cmd[0].lane,value=(uint8_t)r->cmd[0].bank[0];
    if(key>=SG_AUTO_KEYS||(value!=SG_AUTO_RELEASE&&value>cc_specs[key%SQ_AUTO_TARGETS].max))return 0;
    lt_row check;lt_motion_row(&check,r->at,key,value);
    uint32_t length=lt_motion_length(r);
    if(length&&lt_motion_ramp(&check,lt_motion_end_value(r),length))return 0;
    return !memcmp(&check,r,sizeof check);
}
int lt_row_encode(const lt_row *r,unsigned mode,uint8_t out[LT_ROW]){
    if(r->at>=LT_MAX_TIME)return -1;
    unsigned mask=0;p32(out,r->at);
    if(lt_is_motion(r)){
        if(!motion_valid(r))return -1;
        memset(out+4,0,120);out[4]=LT_AUTO;out[5]=r->cmd[0].lane;memcpy(out+6,r->cmd[0].bank,6);
        p32(out+124,crc(out,124));return 0;
    }
    for(unsigned t=0;t<6;t++){
        const lt_cmd *c=&r->cmd[t];if(!cmd_valid(c)||(mode==PR_SONG&&t&&c->op))return -1;
        mask|=c->op;uint8_t *p=out+4+20*t;memset(p,0,20);p[0]=c->op;p[1]=c->lane;
        if(c->op){memcpy(p+2,c->bank,9);memcpy(p+11,c->name,9);}
    }
    if(!mask)return -1;
    p32(out+124,crc(out,124));return 0;
}
int lt_row_decode(lt_row *r,unsigned mode,const uint8_t in[LT_ROW]){
    if(crc(in,124)!=g32(in+124))return -1;
    lt_row row={.at=g32(in)};if(row.at>=LT_MAX_TIME)return -1;
    if(in[4]==LT_AUTO){
        lt_motion_row(&row,row.at,in[5],in[6]);memcpy(row.cmd[0].bank,in+6,6);
        if(!motion_valid(&row))return -1;
        for(unsigned j=12;j<124;j++)if(in[j])return -1;
        *r=row;return 0;
    }
    unsigned mask=0;for(unsigned t=0;t<6;t++){
        const uint8_t *p=in+4+20*t;lt_cmd *c=&row.cmd[t];c->op=p[0];c->lane=p[1];memcpy(c->bank,p+2,9);memcpy(c->name,p+11,9);
        if(!cmd_valid(c)||(mode==PR_SONG&&t&&c->op))return -1;
        mask|=c->op;
    }
    if(!mask)return -1;
    *r=row;return 0;
}
int lt_read_row(mf_file *f,const lt_info *i,uint32_t index,lt_row *r){
    if(index>=i->count)return -1;
    if(!i->legacy){
        uint8_t b[LT_ROW];if(mf_read_at(f,LT_HEADER+index*LT_ROW,b,LT_ROW)||lt_row_decode(r,i->mode,b))return -1;
    }else{
        uint8_t b[17];lt_row row={0};
        if(mf_read_at(f,20u+i->refs*19u+index*17u,b,17))return -1;
        row.at=g32(b);if(b[16]&~63u)return -1;
        for(unsigned t=0;t<6;t++){
            unsigned x=g16(b+4+2*t);lt_cmd *c=&row.cmd[t];if(x>=PR_PLAY+i->refs)return -1;
            if(x<PR_PLAY)c->op=(uint8_t)x;
            else{uint8_t ref[19];if(mf_read_at(f,20u+(x-PR_PLAY)*19u,ref,19))return -1;
                c->op=PR_PLAY;memcpy(c->bank,ref,9);memcpy(c->name,ref+9,9);c->lane=ref[18];}
            if(b[16]&(1u<<t))c->op|=LT_ONCE;
        }
        uint8_t checked[LT_ROW];if(lt_row_encode(&row,i->mode,checked))return -1;*r=row;
    }
    return r->at<i->end&&(!lt_is_motion(r)||i->type!=LT_ARR)&&(lt_is_motion(r)||i->type!=LT_MOTION)?0:-1;
}
int lt_open(mf_volume *v,mf_file *f,const mf_entry *e,lt_info *i){
    uint8_t h[LT_HEADER];lt_info x={0};
    memset(h,0,sizeof h);if(e->size<24||mf_open(v,f,e)||mf_read_at(f,0,h,e->size<sizeof h?e->size:sizeof h))return -1;
    if(!memcmp(h,"MPR2",4)||!memcmp(h,"MPR3",4)){
        if(crc(h,40)!=g32(h+40))return -1;
        x.count=g32(h+4);x.end=g32(h+8);
        if(x.count>LT_MAX_ROWS||e->size!=LT_HEADER+x.count*LT_ROW)return -1;
        if(h[3]=='3'){x.type=h[16];if(!x.type||x.type>LT_BOTH)return -1;}
        else if(h[16])return -1;
        for(unsigned j=17;j<40;j++)if(h[j])return -1;
    }else if(!memcmp(h,"MPR1",4)){
        x.count=g16(h+4);x.refs=(uint16_t)g16(h+6);x.end=g32(h+8);x.legacy=1;
        if(!x.count||x.count>PR_EVENTS||x.refs>PR_REFS||g32(h+16)||e->size!=24u+x.refs*19u+x.count*17u)return -1;
        uint32_t c=~0u;uint8_t b[128];for(uint32_t at=0;at<e->size-4u;){unsigned n=e->size-4u-at;if(n>sizeof b)n=sizeof b;if(mf_read_at(f,at,b,n))return -1;c=update(c,b,n);at+=n;}
        if(mf_read_at(f,e->size-4u,b,4)||~c!=g32(b))return -1;
    }else return -1;
    x.mode=h[12];x.beats=h[13];x.unit=h[14];x.bpm=h[15];
    if(!settings(&x))return -1;
    /* Validate each row on demand; do not walk an entire large chain to open it. */
    lt_row row;if(x.count&&lt_read_row(f,&x,0,&row))return -1;
    *i=x;return 0;
}
int lt_cmd_equal(const lt_cmd *a,const lt_cmd *b){
    return (a->op&~LT_ONCE)==(b->op&~LT_ONCE)&&a->lane==b->lane&&!strcmp(a->bank,b->bank)&&!strcmp(a->name,b->name);
}
int lt_resolve(mf_volume *v,uint32_t root,const lt_cmd *c,sg_ref *r,mf_entry *e){
    char name[13];mf_entry dir;
    if((c->op&~LT_ONCE)!=PR_PLAY||mp_name(c->name,name)||mf_find_dir(v,root,c->bank,&dir)!=1||mf_find_file(v,dir.cluster,name,e)!=1||e->size<16||e->size>MP_WIRE_MAX)return -1;
    *r=(sg_ref){dir.cluster,e->cluster,e->size};return 0;
}
void lt_filename(char f[13],const char *name){
    unsigned n=(unsigned)strlen(name);memcpy(f,name,n);memcpy(f+n,".MPR",5);
}
static unsigned upper(unsigned c){return c>='a'&&c<='z'?c-32u:c;}
int lt_next_name(mf_volume *v,uint32_t dir,char name[9]){
    mf_dir d;mf_entry e;uint32_t high=0;if(mf_open_dir(v,dir,&d))return -1;
    int rc;while((rc=mf_next_file(&d,&e))==1){
        if(strlen(e.name)!=12||upper(e.name[0])!='T'||upper(e.name[1])!='A'||upper(e.name[2])!='K'||e.name[8]!='.')continue;
        unsigned a=upper(e.name[9]),b=upper(e.name[10]),c=upper(e.name[11]);if(!((a=='M'&&b=='P'&&c=='R')||(a=='W'&&b=='A'&&c=='V')))continue;
        unsigned n=0,ok=1;for(unsigned j=3;j<8;j++){if(e.name[j]<'0'||e.name[j]>'9'){ok=0;break;}n=n*10u+(unsigned)(e.name[j]-'0');}
        if(ok&&n>high)high=n;
    }
    if(rc<0||mp_generic(high,name))return -1;
    memcpy(name,"TAK",3);return 0;
}
typedef struct {mf_file *file;lt_info old,new;uint32_t index;unsigned change;const lt_row *row;uint32_t cached,prev,prev_launch,source_index,clear_at;unsigned clear_first,clear_last,have_launch;uint8_t data[LT_ROW];} lt_copy;
static int clear_match(const lt_row *r,unsigned first,unsigned last,uint32_t at){
    return lt_is_motion(r)&&r->cmd[0].lane>=first&&r->cmd[0].lane<last&&(at==UINT32_MAX||r->at==at);
}
static int copy_source(void *ctx,uint32_t off,uint8_t *dst,uint32_t n){
    lt_copy *c=ctx;
    while(n){
        if(off<LT_HEADER){uint8_t h[LT_HEADER];if(lt_header_encode(&c->new,h))return -1;unsigned k=LT_HEADER-off;if(k>n)k=n;memcpy(dst,h+off,k);off+=k;dst+=k;n-=k;continue;}
        uint32_t index=(off-LT_HEADER)/LT_ROW,pos=(off-LT_HEADER)%LT_ROW;
        if(index!=c->cached){
            lt_row row;
            if(c->change==LT_EDIT_ROW&&index==c->index)row=*c->row;
            else if(c->change==LT_EDIT_CLEAR){
                do {if(lt_read_row(c->file,&c->old,c->source_index++,&row))return -1;}while(clear_match(&row,c->clear_first,c->clear_last,c->clear_at));
            }else if(lt_read_row(c->file,&c->old,index+(c->change==LT_EDIT_DELETE&&index>=c->index),&row))return -1;
            if((index&&(row.at<c->prev||(!c->new.type&&row.at==c->prev)))||row.at>=c->new.end||lt_row_encode(&row,c->new.mode,c->data))return -1;
            if(!lt_is_motion(&row)){if(c->have_launch&&row.at<=c->prev_launch)return -1;c->prev_launch=row.at;c->have_launch=1;}
            c->cached=index;c->prev=row.at;
        }
        unsigned k=LT_ROW-pos;if(k>n)k=n;memcpy(dst,c->data+pos,k);off+=k;dst+=k;n-=k;
    }return 0;
}
int lt_edit_copy(mf_volume *v,uint32_t parent,const char *name,mf_file *f,const lt_info *i,uint32_t index,unsigned change,const lt_row *row,uint32_t end,int replace,mf_entry *out){
    lt_copy c={.file=f,.old=*i,.new=*i,.index=index,.change=change,.row=row,.cached=UINT32_MAX};
    if((i->count?index>=i->count:index||change!=LT_EDIT_NONE)||change>LT_EDIT_END)return -1;
    if(change==LT_EDIT_ROW&&(!row||(!i->type&&lt_is_motion(row))||(i->type==LT_MOTION&&!lt_is_motion(row))))return -1;
    if(change==LT_EDIT_DELETE)c.new.count--;
    if(change==LT_EDIT_END)c.new.end=end;
    c.new.legacy=0;c.new.refs=0;
    if(!settings(&c.new))return -1;
    char file[13];if(mp_name(name,file))return -1;lt_filename(file,name);
    return mf_put(v,parent,file,LT_HEADER+c.new.count*LT_ROW,copy_source,&c,replace,out);
}
int lt_clear_copy(mf_volume *v,uint32_t parent,const char *name,mf_file *f,const lt_info *i,unsigned first,unsigned last,uint32_t at,int replace,mf_entry *out){
    if(!i->type||first>=last||last>SG_AUTO_KEYS)return -1;
    lt_copy c={.file=f,.old=*i,.new=*i,.change=LT_EDIT_CLEAR,.cached=UINT32_MAX,.clear_at=at,.clear_first=first,.clear_last=last};
    uint32_t prev=0;for(uint32_t j=0;j<i->count;j++){
        lt_row r;if(lt_read_row(f,i,j,&r)||(j&&r.at<prev))return -1;prev=r.at;
        if(clear_match(&r,first,last,at))c.new.count--;
    }
    char file[13];if(mp_name(name,file)||!settings(&c.new))return -1;lt_filename(file,name);
    return mf_put(v,parent,file,LT_HEADER+c.new.count*LT_ROW,copy_source,&c,replace,out);
}
int lt_event_push(lt_capture *c,const lt_row *r){
    uint32_t wr=c->event_wr;if(wr-c->event_rd>=LT_EVENT_RING)return -1;
    c->event[wr&(LT_EVENT_RING-1u)]=*r;
    __asm__ volatile("" ::: "memory");c->event_wr=wr+1;return 0;
}
