/* SPDX-License-Identifier: GPL-3.0-only */
#include "sel_tree.h"
#include <string.h>
static unsigned upper(unsigned c){return c>='a'&&c<='z'?c-32:c;}
static int same(const char *a,const char *b){
    while(*a&&*b&&upper((unsigned char)*a)==upper((unsigned char)*b)){a++;b++;}
    return !*a&&!*b;
}
typedef struct {sb_tree *t;const st_catalog *cat;uint32_t at;const sb_row *find;unsigned found;} scan;
static int emit(scan *s,const sb_row *row){
    sb_tree *t=s->t;uint32_t i=s->at++;
    if(s->find&&!s->found){
        /* Keep the last screen of rows while searching for the old selection. */
        if(t->count==SB_ROWS/2){for(unsigned j=1;j<t->count;j++)t->rows[j-1]=t->rows[j];t->count--;t->top++;}
        t->rows[t->count++]=*row;
        if(row->parent==s->find->parent&&row->entry.cluster==s->find->entry.cluster&&same(row->entry.name,s->find->entry.name)){
            t->index=i;s->found=1;
        }
        return 0;
    }
    if(i<t->top)return 0;
    if(t->count==SB_ROWS){t->more=1;return 1;}
    t->rows[t->count++]=*row;return 0;
}
static int walk(mf_volume *v,scan *s,uint32_t parent,unsigned depth,unsigned cat){
    sb_tree *t=s->t;
    for(unsigned dirs=1;;dirs--){
        if(!dirs&&cat==ST_PROJECTS)break;
        mf_dir d;mf_entry e;if(mf_open_dir(v,parent,&d))return -1;
        int rc;
        while((rc=dirs?mf_next_dir(&d,&e):mf_next_wav(&d,&e))==1){
            sb_row row={.entry=e,.parent=parent,.depth=(uint8_t)depth,.flags=dirs?SB_DIR:0,.category=(uint8_t)cat};
            if(dirs&&!depth){
                for(unsigned c=ST_INSTRUMENTS;c<=ST_PROJECTS;c++)if(e.cluster==s->cat->category[c]){row.category=(uint8_t)c;row.flags|=SB_PROTECTED;}
            }
            if(dirs&&depth==1&&cat==ST_PROJECTS)row.flags|=SB_PROJECT;
            if(dirs&&depth==1&&cat==ST_SAMPLES&&(same(e.name,"RECORDINGS")||same(e.name,"EDITED")||same(e.name,"CHOPS")))row.flags|=SB_PROTECTED;
            if(dirs&&depth<SB_DEPTH&&t->expanded[depth]==e.cluster&&!(row.flags&SB_PROJECT)){
                /* Reject loops rather than walking a malformed filesystem. */
                if(e.cluster==t->root)return -1;
                for(unsigned j=0;j<depth;j++)if(t->expanded[j]==e.cluster)return -1;
                row.flags|=SB_OPEN;
            }
            if(emit(s,&row))return 1;
            if(row.flags&SB_OPEN){
                rc=walk(v,s,e.cluster,depth+1,row.category);
                if(rc)return rc;
            }
        }
        if(rc<0)return -1;
        if(!dirs)break;
    }
    return 0;
}
static int window(mf_volume *v,const st_catalog *cat,sb_tree *t,const sb_row *find){
    t->count=t->more=0;if(find)t->top=0;
    if(!t->root)return 0;
    scan s={.t=t,.cat=cat,.find=find};
    int rc=walk(v,&s,t->root,0,0);if(rc<0)return -1;
    if(find&&!s.found){t->index=t->top=0;return window(v,cat,t,0);}
    if(!t->count&&t->top){t->index=t->top=0;return window(v,cat,t,0);}
    if(t->count&&t->index>=t->top+t->count)t->index=t->top+t->count-1;
    return 0;
}
int sb_open(mf_volume *v,const st_catalog *cat,sb_tree *t){
    memset(t,0,sizeof *t);t->root=cat->root;return window(v,cat,t,0);
}
int sb_refresh(mf_volume *v,const st_catalog *cat,sb_tree *t){
    if(t->root!=cat->root)return sb_open(v,cat,t);
    const sb_row *p=sb_selected(t);
    if(!p)return window(v,cat,t,0);
    sb_row row=*p;return window(v,cat,t,&row);
}
const sb_row *sb_selected(const sb_tree *t){
    return t->index>=t->top&&t->index-t->top<t->count?&t->rows[t->index-t->top]:0;
}
int sb_move(mf_volume *v,const st_catalog *cat,sb_tree *t,int steps){
    if(!t->count)return 0;
    if(steps<0){
        unsigned n=0u-(unsigned)steps;t->index=n>t->index?0:t->index-n;
        if(t->index<t->top){t->top=t->index;return window(v,cat,t,0);}
    }else if(steps){
        unsigned n=(unsigned)steps;
        while(n&&t->count){
            uint32_t last=t->top+t->count-1,room=last-t->index;
            if(n<=room){t->index+=n;break;}
            if(!t->more){t->index=last;break;}
            n-=room+1;t->index=last+1;t->top=t->index;
            if(window(v,cat,t,0))return -1;
        }
    }
    return 0;
}
int sb_expand(mf_volume *v,const st_catalog *cat,sb_tree *t,int open){
    const sb_row *r=sb_selected(t);if(!r||!(r->flags&SB_DIR)||(r->flags&SB_PROJECT))return 0;
    if(!!(r->flags&SB_OPEN)==!!open)return 0;
    sb_row row=*r;if(row.depth>=SB_DEPTH)return 0;
    for(unsigned i=row.depth;i<SB_DEPTH;i++)t->expanded[i]=0;
    if(open)t->expanded[row.depth]=row.entry.cluster;
    return window(v,cat,t,&row);
}
