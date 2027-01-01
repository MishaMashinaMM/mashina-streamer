#include "performance.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
int main(void){
    static pr_work w;static pr_take copy;
    pr_take *p=&w.take;pr_init(p,PR_SCENE,7,8,123);
    int a=pr_reference(p,"DRUMS","PAT00017",0),b=pr_reference(p,"BASS","PAT00002",4);
    assert(a==2&&b==3&&pr_reference(p,"DRUMS","PAT00017",0)==a);
    pr_event e={.at=7,.cmd={2,0,0,0,0,0}};assert(!pr_append(p,&e));
    e=(pr_event){.at=31,.cmd={0,3,0,0,0,0},.once=2};assert(!pr_append(p,&e));
    e=(pr_event){.at=31,.cmd={1,0,0,0,0,0}};assert(!pr_append(p,&e)&&p->count==2&&p->event[1].cmd[0]==1&&p->event[1].cmd[1]==3);
    p->end=96;assert(pr_valid(p));assert(!pr_shift(p,1,44));assert(pr_shift(p,1,7)<0);
    int n=pr_encode(p,w.wire,sizeof w.wire);assert(n>0&&!pr_decode(&copy,w.wire,(unsigned)n));assert(copy.count==2&&copy.event[1].at==44&&copy.event[1].once==2);
    w.wire[21]^=1;assert(pr_decode(&copy,w.wire,(unsigned)n)<0&&copy.count==2);
    assert(!pr_remove(p,0)&&p->count==1&&pr_valid(p));
    pr_init(p,PR_SONG,4,4,120);assert(pr_reference(p,"A","B",0)==2);
    for(unsigned i=0;i<PR_EVENTS;i++){e=(pr_event){.at=i*24u,.cmd={2,0,0,0,0,0}};assert(!pr_append(p,&e));}
    e.at+=24;assert(pr_append(p,&e)<0);p->end=e.at;assert(pr_valid(p));assert(pr_encode(p,w.wire,sizeof w.wire)>0);
    static sq_bank bank;sq_init(&bank);assert(sq_first_note(&bank,0,2,60)==60);
    assert(sq_put(&bank,0,2,4,36,100,1)==1);assert(sq_put(&bank,0,2,8,24,100,1)==1);assert(sq_first_note(&bank,0,2,60)==36);
    puts("live take codec, capture, edits, capacity, initial roll pitch PASS");return 0;
}
