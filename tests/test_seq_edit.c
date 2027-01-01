/* SPDX-License-Identifier: GPL-3.0-only */
#include "seq_edit.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static sq_bank b;
static sqe_work w;
static uint8_t before[MP_WIRE_MAX],after[MP_WIRE_MAX];
static sqe_selection sel(unsigned t,unsigned first,unsigned last,unsigned note,unsigned scope){return (sqe_selection){t,first,last,note,scope};}
static void same(unsigned p,const uint8_t *image,int size){int n=mp_encode(&b,p,after,sizeof after);assert(n==size&&!memcmp(image,after,(unsigned)n));}
int main(void){
    sq_init(&b);sqe_init(&w);assert(sizeof w<39620u);
    sq_length(&b,0,0,32);assert(sq_put_timed(&b,0,0,3,60,90,4,17)==1&&sq_put(&b,0,0,3,64,70,2)==1);
    assert(sq_put(&b,0,0,6,67,100,1)==1);
    int n=mp_encode(&b,0,before,sizeof before);
    assert(sqe_transform(&w,&b,0,sel(0,3,3,60,SQE_NOTE),SQE_TRANSPOSE,4)==-3);same(0,before,n);
    assert(sqe_transform(&w,&b,0,sel(0,3,6,0,SQE_RANGE),SQE_TRANSPOSE,12)==1);
    assert(!sq_get(&b,0,0,3,60)&&sq_get(&b,0,0,3,72)->phase==17&&sq_get(&b,0,0,3,72)->duration==4&&sq_get(&b,0,0,6,79));
    assert(sqe_undo(&w,&b,0,0)==1);same(0,before,n);
    assert(sqe_undo(&w,&b,0,1)==1&&sq_get(&b,0,0,3,72));
    assert(sqe_transform(&w,&b,0,sel(0,3,6,0,SQE_RANGE),SQE_VELOCITY,50)==1);
    assert(sq_get(&b,0,0,3,72)->velocity==45&&sq_get(&b,0,0,6,79)->velocity==50);
    assert(sqe_transform(&w,&b,0,sel(0,3,6,0,SQE_RANGE),SQE_RANDOMIZE,126)==1);
    unsigned vel=sq_get(&b,0,0,3,72)->velocity;assert(vel>=1&&vel<=127);
    assert(sqe_undo(&w,&b,0,0)==1&&sq_get(&b,0,0,3,72)->velocity==45);
    assert(sqe_copy(&w,&b,0,sel(0,3,6,0,SQE_RANGE))==1&&w.clip_count==3);
    assert(sqe_paste(&w,&b,0,1,14)==-3&&!b.head[0][1][14]);
    assert(sqe_paste(&w,&b,0,1,4)==1&&sq_get(&b,0,1,4,72)->phase==17&&sq_get(&b,0,1,4,72)->duration==4&&sq_get(&b,0,1,7,79));
    assert(!sqe_undo(&w,&b,0,1)); /* paste invalidates redo */
    assert(sqe_undo(&w,&b,0,0)==1&&!b.head[0][1][4]);
    assert(sq_put(&b,0,0,63,91,120,8)==1); /* hidden event preserved by whole-track copy */
    assert(sqe_copy(&w,&b,0,sel(0,0,0,0,SQE_TRACK))==1&&w.clip_count==4);
    assert(sqe_paste(&w,&b,1,5,10)==1&&b.length[1][5]==32&&sq_get(&b,1,5,63,91)->duration==8);
    assert(sqe_undo(&w,&b,1,0)==1&&b.length[1][5]==16&&!b.used[1]);
    assert(sqe_undo(&w,&b,1,1)==1&&b.used[1]==4);
    assert(sqe_duplicate(&w,&b,0,2)==1);
    n=mp_encode(&b,0,before,sizeof before);same(2,before,n);
    assert(sqe_transform(&w,&b,2,sel(0,0,0,0,SQE_TRACK),SQE_DELETE,0)==1&&!b.used[2]);
    assert(sqe_undo(&w,&b,2,0)==1);same(2,before,n);
    /* Bounded undo ring and branch after undo. */
    sqe_forget(&w);
    for(unsigned i=0;i<8;i++){assert(!sqe_begin(&w,&b,0));assert(sq_put(&b,0,0,2,40,10+i,1)==1);sqe_commit(&w);}
    assert(w.count==SQE_HISTORY&&w.pos==SQE_HISTORY);
    for(unsigned i=0;i<SQE_HISTORY;i++)assert(sqe_undo(&w,&b,0,0)==1);
    assert(sq_get(&b,0,0,2,40)->velocity==12&&!sqe_undo(&w,&b,0,0));
    for(unsigned i=0;i<SQE_HISTORY;i++)assert(sqe_undo(&w,&b,0,1)==1);
    assert(sq_get(&b,0,0,2,40)->velocity==17&&!sqe_undo(&w,&b,0,1));
    /* Full shared pool: failed copy/undo never alters any notes or lengths. */
    sq_init(&b);sqe_init(&w);
    for(unsigned p=0;p<3;p++)for(unsigned i=0;i<SQ_EVENTS;i++)assert(sq_put(&b,p,0,i/128,i%128,100,1)==1);
    assert(sqe_copy(&w,&b,0,sel(0,0,0,0,SQE_TRACK))==1);
    assert(sqe_paste(&w,&b,3,0,0)==-2&&!b.used[3]&&b.count==SQ_POOL_EVENTS);
    assert(sqe_duplicate(&w,&b,0,3)==-2&&!b.used[3]);
    assert(sqe_transform(&w,&b,0,sel(0,0,0,0,SQE_TRACK),SQE_TRANSPOSE,1)==-3&&b.count==SQ_POOL_EVENTS);
    assert(sqe_transform(&w,&b,0,sel(0,0,0,0,SQE_STEP),SQE_DELETE,0)==1&&b.count==SQ_POOL_EVENTS-128);
    for(unsigned i=0;i<128;i++)assert(sq_put(&b,3,0,0,i,90,1)==1);
    n=mp_encode(&b,0,before,sizeof before);assert(sqe_undo(&w,&b,0,0)==-2);same(0,before,n);
    assert(b.used[3]==128&&b.count==SQ_POOL_EVENTS);
    printf("SEQ editing: copy/paste, full-track hidden notes, duplicate, atomic transpose/velocity/delete, 5-step undo/redo, full-pool rejection PASS (workspace %zu bytes)\n",sizeof w);
}
