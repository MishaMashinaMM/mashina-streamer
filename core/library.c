/* SPDX-License-Identifier: GPL-3.0-only */
#include "library.h"
#include "wav.h"
#include <string.h>
#define LB_DEPTH 32u
typedef struct {mf_volume *v;const st_catalog *cat;const lb_job *j;lb_work *w;const lb_callbacks *cb;} lib;
typedef struct {unsigned depth,cat;} path;
static unsigned up(unsigned c){return c>='a'&&c<='z'?c-32:c;}
static int same(const char *a,const char *b){while(*a&&*b&&up((uint8_t)*a)==up((uint8_t)*b)){a++;b++;}return !*a&&!*b;}
static void namecpy(char *d,const char *s){unsigned i=0;while(i<22&&s[i]){d[i]=s[i];i++;}d[i]=0;}
/* Follow checked FAT dot-parent links, and require each directory to be
   actually published in that parent. A cycle/depth violation fails closed. */
static int getpath(mf_volume *v,const st_catalog *cat,uint32_t c,path *out,uint32_t forbid){
    out->depth=out->cat=0;
    mf_entry root;if(!cat->root||mf_find_dir(v,v->root,"STREAMER",&root)!=1||root.cluster!=cat->root)return -1;
    while(c!=cat->root){
        if(!c||c==forbid||out->depth++>=LB_DEPTH)return -1;
        uint32_t p;if(mf_mut_parent(v,c,&p))return -1;
        mf_dir d;mf_entry e;if(mf_open_dir(v,p,&d))return -1;
        int rc;while((rc=mf_next_dir(&d,&e))==1&&e.cluster!=c){}
        if(rc!=1)return -1;
        if(p==cat->root)for(unsigned i=1;i<=ST_PROJECTS;i++)if(c==cat->category[i])out->cat=i;
        c=p;
    }
    return c==forbid?-1:0;
}
static int protected_item(const st_catalog *c,const lb_item *s){
    if(s->parent==c->root){
        if(same(s->entry.name,"WIFI.KEY")||same(s->entry.name,"INSTRUMENTS")||same(s->entry.name,"SAMPLES")||same(s->entry.name,"PROJECTS"))return 1;
        for(unsigned i=1;i<=ST_PROJECTS;i++)if(s->entry.cluster&&s->entry.cluster==c->category[i])return 1;
    }
    return s->dir&&s->parent==c->category[ST_SAMPLES]&&(same(s->entry.name,"RECORDINGS")||same(s->entry.name,"EDITED")||same(s->entry.name,"CHOPS"));
}
static int bank(const lib *l){return l->j->source.dir&&l->j->source.parent==l->cat->category[ST_INSTRUMENTS];}
static int wavname(const char *s){
    unsigned n=0;while(s[n])n++;
    return n>=4&&s[n-4]=='.'&&up((uint8_t)s[n-3])=='W'&&up((uint8_t)s[n-2])=='A'&&up((uint8_t)s[n-1])=='V';
}
static void note_name(char out[23],const char *bankname,unsigned note){
    unsigned i=0;while(i<5&&bankname[i]){
        unsigned c=up((uint8_t)bankname[i]);out[i++]=(char)((c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'?c:'_');
    }
    out[i++]=(char)('0'+note/100);out[i++]=(char)('0'+note/10%10);out[i++]=(char)('0'+note%10);memcpy(out+i,".WAV",5);
}
static void copied_name(const lib *l,unsigned depth,const lb_item *s,char out[23]){
    int n=!s->dir&&depth==1&&l->w->normalize?pv_note_number(s->entry.name):-1;
    if(n>=0)note_name(out,l->j->name,(unsigned)n);
    else namecpy(out,s->entry.name);
}
static int note_scan(lib *l,int shift,const char *new_name){
    memset(l->w->present,0,sizeof l->w->present);
    uint32_t folder=l->j->source.entry.cluster;
    mf_dir d;if(mf_open_dir(l->v,folder,&d))return LB_ERROR;
    mf_entry e;unsigned dir;int rc;unsigned count=0;
    while((rc=mf_mut_next(&d,&e,&dir))==1){
        if(dir||!wavname(e.name))continue;
        int note=pv_note_number(e.name);
        if(note<0)continue; /* non-note WAV remains unchanged */
        if(l->w->present[note])return LB_DUPLICATE;
        if(note+shift<0||note+shift>127)return LB_RANGE;
        l->w->present[note]=1;l->w->notes[note]=e;count++;
        if(mf_mut_validate(l->v,folder,&e,0))return LB_ERROR;
    }
    if(rc<0)return LB_ERROR;
    if(!count&&l->j->op==LB_RENUMBER)return LB_INVALID;
    /* A target may be another note being shifted out of the way. Any
       directory or non-note occupying a generated name is rejected. */
    for(unsigned n=0;n<128;n++)if(l->w->present[n]){
        char name[23];note_name(name,new_name,(unsigned)((int)n+shift));
        unsigned kind;mf_entry old;rc=mf_mut_find(l->v,folder,name,&old,&kind);
        if(rc<0)return LB_ERROR;
        if(rc){int k=pv_note_number(old.name);if(kind||k<0||!l->w->present[k]||old.cluster!=l->w->notes[k].cluster)return LB_TYPE;}
    }
    return LB_OK;
}
static unsigned pct(uint64_t done,uint64_t total){
    if(!total)return 0;
    while(total>UINT32_MAX/100u){total>>=1;done>>=1;}
    unsigned p=(unsigned)done*100u/(unsigned)total;return p>99?99:p;
}
static void advance(lib *l,uint32_t n){
    l->w->done+=n;l->w->completed=1;
    if(l->cb&&l->cb->progress)l->cb->progress(l->cb->ctx,pct(l->w->done,l->w->total));
}
static void copying_progress(void *ctx,uint32_t bytes){
    lib *l=ctx;
    if(l->cb&&l->cb->progress)l->cb->progress(l->cb->ctx,pct(l->w->done+bytes/512u,l->w->total));
}
static void changed(lib *l,const lb_item *a,const lb_item *b){if(l->cb&&l->cb->change)l->cb->change(l->cb->ctx,a,b);}
static uint32_t weight(const lb_item *s){return s->dir?1:1+s->entry.size/512u+!!(s->entry.size%512u);}
/* Read-only recursive preflight. Destination 0 denotes an as-yet
   nonexistent destination subtree; no allocations until all checks pass. */
static int inspect(lib *l,const lb_item *s,uint32_t dest,const char *name,unsigned depth,int copying){
    if(depth>LB_DEPTH||mf_mut_validate(l->v,s->parent,&s->entry,s->dir))return LB_ERROR;
    lb_item old={.parent=dest};
    int found=copying&&dest?mf_mut_find(l->v,dest,name,&old.entry,&old.dir):0;
    if(found<0)return LB_ERROR;
    if(found){
        if(old.dir!=s->dir)return LB_TYPE;
        if(old.entry.cluster&&old.entry.cluster==s->entry.cluster)return LB_INVALID;
        if(mf_mut_validate(l->v,dest,&old.entry,old.dir))return LB_ERROR;
        l->w->conflicts=1;
    }
    l->w->total+=copying?weight(s):1u;
    if(copying&&(l->j->op==LB_MOVE||l->j->op==LB_RENAME))l->w->total++;
    if(!s->dir)return LB_OK;
    /* Unsupported or corrupt descendants must not cause a half-deletion. */
    mf_dir d;if(mf_open_dir(l->v,s->entry.cluster,&d))return LB_ERROR;
    lb_item child={.parent=s->entry.cluster};int rc;
    while((rc=mf_mut_next(&d,&child.entry,&child.dir))==1){
        char n[23];copied_name(l,depth+1,&child,n);
        int er=inspect(l,&child,found?old.entry.cluster:0,n,depth+1,copying);
        if(er)return er;
    }
    return rc<0?LB_ERROR:LB_OK;
}
static int bank_merge_check(lib *l,uint32_t target){
    /* Each destination MIDI note must remain unique. A same-name note
       may be explicitly overwritten; a different name at the same note
       must be removed/renumbered first, not silently shadowed. */
    mf_dir d;mf_entry e;unsigned dir;int rc;
    char other[128][23];memset(other,0,sizeof other);
    if(target){
        if(mf_open_dir(l->v,target,&d))return LB_ERROR;
        while((rc=mf_mut_next(&d,&e,&dir))==1){
            int n=dir?-1:pv_note_number(e.name);if(n<0)continue;
            if(other[n][0])return LB_DUPLICATE;
            namecpy(other[n],e.name);
        }
        if(rc<0)return LB_ERROR;
    }
    uint8_t seen[128]={0};if(mf_open_dir(l->v,l->j->source.entry.cluster,&d))return LB_ERROR;
    while((rc=mf_mut_next(&d,&e,&dir))==1){
        int n=dir?-1:pv_note_number(e.name);if(n<0)continue;
        if(seen[n])return LB_DUPLICATE;
        seen[n]=1;
        char name[23];lb_item child={.entry=e,.dir=dir};copied_name(l,1,&child,name);
        if(other[n][0]&&!same(other[n],name))return LB_DUPLICATE;
    }
    return rc<0?LB_ERROR:LB_OK;
}
static int metadata_space(lib *l,int rename_folder,const char *name){
    unsigned slots=0;
    int shift=l->j->op==LB_RENUMBER?l->j->shift:0;
    for(unsigned n=0;n<128;n++)if(l->w->present[n]){
        char target[23];note_name(target,name,(unsigned)((int)n+shift));
        if(!same(target,l->w->notes[n].name))slots+=2; /* 8.3 or one LFN + SFN */
    }
    uint32_t need=0,extra=0;
    if(slots&&mf_mut_name_clusters(l->v,l->j->source.entry.cluster,slots,&need))return LB_ERROR;
    if(rename_folder&&mf_mut_name_clusters(l->v,l->j->source.parent,3,&extra))return LB_ERROR;
    int free=mf_mut_has_free(l->v,need+extra);return free<0?LB_ERROR:free?LB_OK:LB_SPACE;
}
static int check(lib *l,const char *active){
    const lb_job *j=l->j;const lb_item *s=&j->source;path src,dst;mf_entry e;unsigned dir;
    if(j->op<LB_COPY||j->op>LB_RENUMBER)return LB_INVALID;
    if(j->op==LB_NEW){
        if(!mf_mut_legal(j->name)||getpath(l->v,l->cat,j->dest,&dst,0)||dst.cat==ST_PROJECTS)return LB_PROTECTED;
        if(j->dest==l->cat->root)return LB_PROTECTED;
        int rc=mf_mut_find(l->v,j->dest,j->name,&e,&dir);
        l->w->total=1;return rc<0?LB_ERROR:rc?LB_COLLISION:LB_OK;
    }
    if(getpath(l->v,l->cat,s->parent,&src,0)||protected_item(l->cat,s))return LB_PROTECTED;
    if(src.cat==ST_PROJECTS&&!(j->op==LB_DELETE&&s->dir&&s->parent==l->cat->category[ST_PROJECTS]&&(!active||!same(active,s->entry.name))))return LB_PROTECTED;
    if(mf_mut_validate(l->v,s->parent,&s->entry,s->dir))return LB_ERROR;
    if(j->op==LB_DELETE)return inspect(l,s,0,s->entry.name,0,0);
    if(j->op==LB_RENUMBER){
        if(!bank(l)||!j->shift||j->shift< -127||j->shift>127)return LB_INVALID;
        l->w->total=128;int rc=note_scan(l,j->shift,s->entry.name);return rc?rc:metadata_space(l,0,s->entry.name);
    }
    if(!mf_mut_legal(j->name)||(!s->dir&&wavname(s->entry.name)&&!wavname(j->name)))return LB_INVALID;
    if(getpath(l->v,l->cat,j->dest,&dst,s->dir?s->entry.cluster:0)||dst.cat==ST_PROJECTS)return LB_PROTECTED;
    if(j->dest==s->parent&&same(j->name,s->entry.name)){
        if(j->op!=LB_RENAME)return LB_INVALID;
        return LB_OK;
    }
    /* Renames are local; COPY/MOVE are the only cross-directory actions. */
    if(j->op==LB_RENAME&&j->dest!=s->parent)return LB_INVALID;
    /* Do not allow an otherwise unprotected item to replace a system entry. */
    lb_item dest={.parent=j->dest};int found=mf_mut_find(l->v,j->dest,j->name,&dest.entry,&dest.dir);
    if(found<0)return LB_ERROR;
    if(found&&protected_item(l->cat,&dest))return LB_PROTECTED;
    if(j->dest==l->cat->root&&(same(j->name,"WIFI.KEY")||same(j->name,"INSTRUMENTS")||same(j->name,"SAMPLES")||same(j->name,"PROJECTS")))return LB_PROTECTED;
    if(j->op==LB_RENAME&&bank(l)){
        l->w->normalize=1;int rc=note_scan(l,0,j->name);if(rc)return rc;
    }
    if(s->dir&&j->dest==l->cat->category[ST_INSTRUMENTS]&&(j->op!=LB_RENAME||found)){
        if(found&&!dest.dir)return LB_TYPE;
        int rc=bank_merge_check(l,found?dest.entry.cluster:0);if(rc)return rc;
    }
    if(j->op==LB_RENAME&&!found){
        l->w->total=1+(l->w->normalize?128:0);return metadata_space(l,1,j->name);
    }
    int rc=inspect(l,s,j->dest,j->name,0,1);if(rc)return rc;
    return l->w->conflicts&&!j->replace?LB_COLLISION:LB_OK;
}
static int copy_tree(lib *l,const lb_item *s,uint32_t dest,const char *name,unsigned depth,lb_item *result){
    lb_item old={.parent=dest};int found=mf_mut_find(l->v,dest,name,&old.entry,&old.dir);
    if(found<0||(found&&(old.dir!=s->dir||!l->j->replace)))return LB_ERROR;
    *result=(lb_item){.parent=dest,.dir=s->dir};
    if(!s->dir){
        int rc=mf_mut_copy(l->v,s->parent,&s->entry,dest,name,found,&result->entry,copying_progress,l);
        if(rc)return rc==MF_NO_SPACE?LB_SPACE:LB_ERROR;
        if(found)changed(l,&old,result);
        advance(l,weight(s));return LB_OK;
    }
    int mk=mf_mkdir(l->v,dest,name,&result->entry);if(mk)return mk==MF_NO_SPACE?LB_SPACE:LB_ERROR;
    advance(l,1);
    mf_dir d;if(depth>LB_DEPTH||mf_open_dir(l->v,s->entry.cluster,&d))return LB_ERROR;
    lb_item child={.parent=s->entry.cluster};int rc;
    while((rc=mf_mut_next(&d,&child.entry,&child.dir))==1){
        char n[23];copied_name(l,depth+1,&child,n);lb_item copied;
        int er=copy_tree(l,&child,result->entry.cluster,n,depth+1,&copied);if(er)return er;
    }
    return rc<0?LB_ERROR:LB_OK;
}
static int erase_tree(lib *l,const lb_item *s,const lb_item *dest,unsigned depth){
    if(s->dir){
        mf_dir d;if(depth>LB_DEPTH||mf_open_dir(l->v,s->entry.cluster,&d))return LB_ERROR;
        lb_item child={.parent=s->entry.cluster};int rc;
        while((rc=mf_mut_next(&d,&child.entry,&child.dir))==1){
            lb_item copy={0};
            if(dest){
                char n[23];copied_name(l,depth+1,&child,n);copy.parent=dest->entry.cluster;
                if(mf_mut_find(l->v,copy.parent,n,&copy.entry,&copy.dir)!=1||copy.dir!=child.dir)return LB_ERROR;
            }
            if(erase_tree(l,&child,dest?&copy:0,depth+1))return LB_ERROR;
        }
        if(rc<0)return LB_ERROR;
    }
    if(mf_mut_remove(l->v,s->parent,&s->entry,s->dir))return LB_ERROR;
    changed(l,s,dest);advance(l,1);return LB_OK;
}
static int rename_notes(lib *l,int shift,const char *name){
    /* Positive shifts move high notes first; negative shifts move low
       notes first. No temporary names and no overwriting other notes. */
    for(unsigned i=0;i<128;i++){
        unsigned n=shift>0?127-i:i;
        if(!l->w->present[n]){l->w->done++;continue;}
        lb_item old={.parent=l->j->source.entry.cluster,.entry=l->w->notes[n]},new=old;
        char target[23];note_name(target,name,(unsigned)((int)n+shift));
        int rc=mf_mut_rename(l->v,old.parent,&old.entry,0,target,&new.entry);
        if(rc)return rc==MF_NO_SPACE?LB_SPACE:LB_ERROR;
        changed(l,&old,&new);advance(l,1);
    }
    return LB_OK;
}
int lb_execute(mf_volume *v,const st_catalog *cat,const char *active,const lb_job *j,lb_work *w,mf_sector_fn write,int (*sync)(void *),const lb_callbacks *cb){
    if(!v||!cat||!j||!w||v->writing||v->write_failed)return LB_ERROR;
    memset(w,0,sizeof *w);lib l={v,cat,j,w,cb};
    int rc=check(&l,active);if(rc)return rc;
    if(j->op==LB_RENAME&&same(j->name,j->source.entry.name))return LB_OK;
    if(cb&&cb->progress)cb->progress(cb->ctx,0);
    rc=mf_write_begin(v,write,sync);if(rc)return rc==MF_WRITE_DIRTY?LB_DIRTY:LB_ERROR;
    const lb_item *s=&j->source;lb_item out={.parent=j->dest,.dir=1};
    if(j->op==LB_NEW){rc=mf_mkdir(v,j->dest,j->name,&out.entry);if(rc==MF_NO_SPACE)rc=LB_SPACE;}
    else if(j->op==LB_DELETE)rc=erase_tree(&l,s,0,0);
    else if(j->op==LB_RENUMBER)rc=rename_notes(&l,j->shift,s->entry.name);
    else if(j->op==LB_RENAME&&!w->conflicts){
        if(w->normalize)rc=rename_notes(&l,0,j->name);
        if(!rc){out.dir=s->dir;rc=mf_mut_rename(v,s->parent,&s->entry,s->dir,j->name,&out.entry);if(rc==MF_NO_SPACE)rc=LB_SPACE;if(!rc)changed(&l,s,&out);}
    }else{
        rc=copy_tree(&l,s,j->dest,j->name,0,&out);
        /* All destination data and metadata were individually verified and
           synced before any source entry is removed. */
        if(!rc&&(j->op==LB_MOVE||j->op==LB_RENAME))rc=erase_tree(&l,s,&out,0);
    }
    if(mf_write_end(v))return LB_DIRTY;
    if(rc==LB_SPACE)return w->completed?LB_SPACE_PARTIAL:LB_SPACE;
    if(rc)return w->completed?LB_PARTIAL:LB_ERROR;
    if(cb&&cb->progress)cb->progress(cb->ctx,100);
    return LB_OK;
}
static unsigned reachable(mf_volume *v,const st_catalog *cat,uint32_t folder){
    path p;if(getpath(v,cat,folder,&p,0)||p.depth!=2||(p.cat!=ST_INSTRUMENTS&&p.cat!=ST_SAMPLES))return 0;
    return p.cat;
}
void lb_repair(mf_volume *v,const st_catalog *cat,st_track tracks[PV_TRACKS],const lb_item *old,const lb_item *next){
    if(!old)return;
    if(old->dir){
        for(unsigned t=0;t<PV_TRACKS;t++)if(tracks[t].instrument==old->entry.cluster){
            if(next&&next->dir&&next->parent==cat->category[ST_INSTRUMENTS])tracks[t].instrument=next->entry.cluster;
            else tracks[t].instrument=0;
        }
        return;
    }
    if(!old->entry.cluster)return;
    pv_map_ref replacement={0};unsigned checked=0;
    for(unsigned t=0;t<PV_TRACKS;t++)for(unsigned n=0;n<=128;n++){
        pv_map_ref *r=n==128?&tracks[t].classic:&tracks[t].map[n];
        if(r->cluster!=old->entry.cluster||r->size!=old->entry.size||st_folder(*r)!=old->parent||st_category(*r)>ST_SAMPLES)continue;
        if(!checked){
            checked=1;
            if(next&&!next->dir){
                unsigned c=reachable(v,cat,next->parent);
                mf_file f;mw_wav w;
                if(c&&wavname(next->entry.name)&&!mf_open(v,&f,&next->entry)&&!mw_parse(mf_read_at,&f,next->entry.size,&w))
                    replacement=st_reference(c,next->parent,&next->entry);
            }
        }
        *r=replacement;
    }
}
