/* SPDX-License-Identifier: GPL-3.0-only */
#include "browser.h"
#include <string.h>
static unsigned upper(unsigned c){return c>='a'&&c<='z'?c-32u:c;}
static int cmp(const mf_entry *a,const mf_entry *b){
    unsigned i=0;while(a->name[i]&&b->name[i]&&upper((uint8_t)a->name[i])==upper((uint8_t)b->name[i]))i++;
    int n=(int)upper((uint8_t)a->name[i])-(int)upper((uint8_t)b->name[i]);
    if(n)return n;
    if(a->cluster!=b->cluster)return a->cluster<b->cluster?-1:1;
    return a->size==b->size?0:a->size<b->size?-1:1;
}
int st_mount(mf_volume *v,st_catalog *c){
    memset(c,0,sizeof *c);mf_entry e;int rc=mf_find_dir(v,v->root,"STREAMER",&e);
    if(rc!=1)return rc<0?-1:0;
    c->root=e.cluster;
    static const char *const names[]={"","INSTRUMENTS","SAMPLES","PROJECTS"};
    for(unsigned i=1;i<4;i++){rc=mf_find_dir(v,c->root,names[i],&e);if(rc<0)return -1;if(rc)c->category[i]=e.cluster;}
    return 1;
}
static int next(mf_dir *d,unsigned dirs,mf_entry *e){return dirs?mf_next_dir(d,e):mf_next_wav(d,e);}
/* Sorted bounded window: scan one directory, retain only the next/previous
   eight names. No whole-directory allocation, file count cap or FAT writes. */
static int page(mf_volume *v,st_list *l,const mf_entry *anchor,int backward,int inclusive){
    l->count=l->selected=0;if(!l->parent)return 0;
    mf_dir d;if(mf_open_dir(v,l->parent,&d))return -1;
    mf_entry e;int rc;
    while((rc=next(&d,l->dirs,&e))==1){
        if(anchor){int c=cmp(&e,anchor);if(backward?c>=0:c<0||(!inclusive&&!c))continue;}
        unsigned i=0;while(i<l->count&&(backward?cmp(&l->row[i],&e)>0:cmp(&l->row[i],&e)<0))i++;
        if(i>=ST_ROWS)continue;
        if(l->count<ST_ROWS)l->count++;
        for(unsigned j=l->count-1;j>i;j--)l->row[j]=l->row[j-1];
        l->row[i]=e;
    }
    if(rc<0)return -1;
    if(backward&&l->count){
        for(unsigned i=0;i<l->count/2;i++){e=l->row[i];l->row[i]=l->row[l->count-1-i];l->row[l->count-1-i]=e;}
        l->selected=l->count-1;
    }
    return 0;
}
int st_list_open(mf_volume *v,st_list *l,uint32_t parent,unsigned dirs){
    memset(l,0,sizeof *l);l->parent=parent;l->dirs=dirs;return page(v,l,0,0,0);
}
int st_list_move(mf_volume *v,st_list *l,int steps){
    while(steps&&l->count){
        int back=steps<0;
        if(back&&l->selected)l->selected--;
        else if(!back&&l->selected+1<l->count)l->selected++;
        else{
            mf_entry anchor=l->row[l->selected];int rc=page(v,l,&anchor,back,0);if(rc)return rc;
            if(!l->count){rc=page(v,l,0,back,0);if(rc)return rc;}
        }
        steps+=back?1:-1;
    }
    return 0;
}
int st_list_find(mf_volume *v,st_list *l,uint32_t cluster,uint32_t size){
    if(!l->parent||!cluster)return 0;
    mf_dir d;if(mf_open_dir(v,l->parent,&d))return -1;mf_entry e;int rc;
    while((rc=next(&d,l->dirs,&e))==1){
        if(e.cluster==cluster&&(l->dirs||e.size==size)){
            if(page(v,l,&e,0,1))return -1;
            return l->count?1:0;
        }
    }
    return rc;
}
const mf_entry *st_selected(const st_list *l){return l->count?&l->row[l->selected]:0;}
pv_map_ref st_reference(unsigned category,uint32_t folder,const mf_entry *e){
    return e?(pv_map_ref){(category<<28)|(folder&0x0fffffffu),e->cluster,e->size}:(pv_map_ref){0};
}
unsigned st_category(pv_map_ref r){return r.folder>>28;}
int st_ref_equal(pv_map_ref a,pv_map_ref b){return a.folder==b.folder&&a.cluster==b.cluster&&a.size==b.size;}
int st_map_range_free(const st_track *t,unsigned first,unsigned count){
    if(!t||t->mode!=ST_MAP||!count||first>=128u||count>128u-first)return 0;
    for(unsigned i=0;i<count;i++)if(t->map[first+i].cluster)return 0;
    return 1;
}
int st_map_assign_batch(st_track *t,unsigned first,uint32_t folder,const mf_entry *files,unsigned count){
    if(!folder||!files||!st_map_range_free(t,first,count))return 0;
    for(unsigned i=0;i<count;i++)if(!files[i].cluster||files[i].size<46u)return 0;
    for(unsigned i=0;i<count;i++)t->map[first+i]=st_reference(ST_SAMPLES,folder,&files[i]);
    return 1;
}
void st_map_note(st_track *t,int delta){
    if(delta< -(int)t->note)t->note=0;
    else if(delta>127-(int)t->note)t->note=127;
    else t->note=(uint8_t)(t->note+delta);
}
unsigned st_map_status(const st_track *t,pv_map_ref selected){
    pv_map_ref actual=t->map[t->note];
    return !actual.cluster?ST_MAP_UNASSIGNED:st_ref_equal(actual,selected)?ST_MAP_SELECTED:ST_MAP_OTHER;
}
uint32_t st_folder(pv_map_ref r){return r.folder&0x0fffffffu;}
int st_prepare(pv_player *p,mf_volume *v,pv_memory *memory,const st_track tracks[PV_TRACKS],unsigned *failed){
    for(unsigned stage=0;stage<2;stage++)for(unsigned i=0;i<PV_TRACKS;i++){
        const st_track *t=&tracks[i];if(!t->enabled||((t->mode!=ST_CLASSIC)!=stage))continue;
        int rc=0;*failed=i;
        if(t->mode==ST_CLASSIC){
            if(!t->classic.cluster)continue;
            mf_entry e={.cluster=t->classic.cluster,.size=t->classic.size};
            rc=pv_prepare(p,i,v,&e,memory,t->root,t->channel);
        }else if(t->mode==ST_MULTI){
            if(!t->instrument)continue;
            rc=pv_prepare_multi(p,i,v,t->instrument,memory,t->channel);
        }else{
            unsigned any=0;for(unsigned n=0;n<128;n++)if(t->map[n].cluster){any=1;break;}
            if(!any)continue;
            rc=pv_prepare_map(p,i,v,t->map,memory,t->channel);
        }
        if(rc)return rc;
        if(t->mode==ST_MAP)p->track[i].notes=t->notes;
        p->track[i].attenuation=t->attenuation;p->track[i].pan=t->pan;
        p->track[i].quantize=t->quantize;p->track[i].sync=t->sync;
        p->track[i].transpose=t->transpose;p->track[i].delay_ms=t->delay_ms;p->track[i].fx=t->fx;
    }
    if(!p->mask)return -4;
    return pv_cache_multi(p);
}
