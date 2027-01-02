/* SPDX-License-Identifier: GPL-3.0-only */
#include "song.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static sg_song s,decoded;
static sq_bank bank;
static sq_transport q;
static uint8_t wire[SG_WIRE_MAX],motion_wire[SG_MOTION_MAX];
static sg_motion motion;
static unsigned at,on[128],off[128],prep[128];
static void emit(void *ctx,unsigned kind,unsigned track,unsigned note,unsigned velocity){
    (void)ctx;(void)track;(void)velocity;
    if(kind==SQ_ON)on[note]++;else if(kind==SQ_OFF)off[note]++;else if(kind==SQ_PREPARE)prep[note]++;
}
static void tick(unsigned from,unsigned until){for(at=from;at<until;at++)sq_tick(&q,at&127u,emit,0);}
int main(void){
    sg_init(&s);assert(s.quant==2&&s.channel==15&&s.base==53);
    for(unsigned i=0;i<SG_PHYSICAL;i++){unsigned b,k;assert(!sg_key(i,&b,&k)&&sg_physical(b,k)==i);}
    assert(sg_physical(1,SG_BANKS)==SG_PHYSICAL&&sg_physical(0,SG_KEYS)==SG_PHYSICAL);
    for(unsigned i=0;i<SG_ROWS;i++)assert(!sg_add(&s,"LIVE","PAT00001.MPT",1+i%99));
    assert(sg_add(&s,"LIVE","PAT00001.MPT",1)<0);
    for(unsigned b=0;b<SG_BANKS;b++)for(unsigned k=0;k<SG_KEYS;k++)assert(!sg_assign(&s,b,k,b*SG_KEYS+k));
    int n=sg_encode(&s,wire,sizeof wire);assert(n==(int)(SG_WIRE_BASE+SG_ROWS*19u)&&!sg_decode(&decoded,wire,(unsigned)n));
    assert(decoded.count==SG_ROWS&&decoded.key[10][15]==176&&decoded.row[4].repeat==5);
    wire[20]^=1;assert(sg_decode(&decoded,wire,(unsigned)n)<0&&decoded.count==SG_ROWS);wire[20]^=1;
    assert(!sg_move(&decoded,0,255)&&decoded.key[0][0]==256&&decoded.key[0][1]==1);
    assert(!sg_remove(&decoded,0)&&!decoded.key[0][1]&&decoded.key[0][0]==255);
    assert(!sg_assign(&decoded,10,15,decoded.count)&&!decoded.key[10][15]);
    sq_init(&bank);assert(!sq_length(&bank,0,0,16)&&!sq_length(&bank,1,0,17));
    assert(sq_put(&bank,0,0,0,60,100,64)==1&&sq_put(&bank,1,0,0,61,100,1)==1);
    assert(sg_ticks(&bank,0,2)==32&&sg_ticks(&bank,1,1)==32);
    sq_bind(&q,&bank);sq_request(&q,0,16,32,0);
    tick(0,1);assert(q.running&&q.remaining==31&&q.launch_serial==1);
    sq_request(&q,1,16,32,1);tick(1,32);
    assert(q.running&&q.remaining==0&&q.prepared&&on[60]==2&&prep[61]);
    tick(32,33);assert(q.pattern==1&&q.launch_serial==2&&on[61]==1&&off[60]>=1);
    tick(33,65);assert(!q.running&&!q.armed&&on[61]==2);
    /* No next pattern prepared: stop at the exact endpoint, no accidental repeats. */
    sq_bind(&q,&bank);sq_request(&q,0,16,16,0);tick(0,17);assert(!q.running);
    /* A late chain request is not allowed to switch without lookahead. */
    sq_bind(&q,&bank);sq_request(&q,0,16,16,0);tick(0,16);
    sq_request(&q,1,16,16,1);tick(16,17);assert(!q.running&&!q.armed&&q.dropped==1);
    /* Live launch: beat, bank-independent selection, immediate and once. */
    sq_bind(&q,&bank);sq_request(&q,0,4,0,0);tick(1,5);assert(q.pattern==0&&q.running);
    sq_request(&q,1,4,0,0);tick(5,9);assert(q.pattern==1&&q.running);
    sq_request(&q,0,0,16,0);tick(9,10);assert(q.pattern==0&&q.remaining==15);
    tick(10,26);assert(!q.running);
    assert(sg_division(0)==0&&sg_division(1)==4&&sg_division(2)==16&&sg_division(3)==32&&sg_division(4)==64);
    assert(sg_division_meter(1,7,8)==2&&sg_division_meter(2,7,8)==14&&sg_division_meter(4,5,4)==80);
    sq_length(&bank,0,0,27);sq_length(&bank,1,0,29);
    assert(sg_ticks_meter(&bank,0,2,14)==56&&sg_ticks_meter(&bank,1,1,14)==42);
    sq_bind(&q,&bank);sq_request(&q,0,14,28,0);
    tick(1,14);assert(!q.running&&q.prepared);tick(14,15);assert(q.running&&q.remaining==27);
    sq_request(&q,1,14,42,1);tick(15,42);assert(q.running&&q.pattern==0&&q.prepared);
    tick(42,43);assert(q.pattern==1&&q.remaining==41);
    /* Song motion is not pattern motion; it shares allocator capacity but
       survives a pattern transition and uses absolute song steps. */
    assert(sg_motion_put(&motion,&bank,0,50000,64,1)==1);
    assert(sg_motion_put(&motion,&bank,0,50002,SG_AUTO_RELEASE,0)==1);
    assert(sg_motion_put(&motion,&bank,SG_AUTO_KEYS-1,SG_AUTO_MAX_STEP,200,0)==1);
    assert(sg_motion_put(&motion,&bank,SG_AUTO_KEYS,0,1,0)<0);
    assert(sg_motion_put(&motion,&bank,0,0,SG_AUTO_RELEASE,1)<0);
    assert(bank.count==5&&motion.count==3&&bank.used[0]==1&&bank.used[1]==1);
    uint16_t cursor=motion.head[0];assert(sg_motion_put_cursor(&motion,&bank,0,50001,54,0,&cursor)==1);
    assert(sg_motion_step(&bank.event[cursor-1])==50001);
    n=sg_motion_encode(&s,&motion,&bank,motion_wire,sizeof motion_wire);assert(n>0&&!memcmp(motion_wire,"MSG2",4));
    assert(sg_motion_clear(&motion,&bank,0,SG_AUTO_KEYS,UINT32_MAX)==4&&bank.count==2);
    assert(!sg_motion_decode(&decoded,&motion,&bank,motion_wire,n)&&motion.count==4&&decoded.count==SG_ROWS);
    assert(sg_motion_get(&motion,&bank,0,50002)->velocity==SG_AUTO_RELEASE&&bank.count==6);
    motion_wire[n-5]^=1;assert(sg_motion_decode(&decoded,&motion,&bank,motion_wire,n)<0&&motion.count==4&&bank.count==6);motion_wire[n-5]^=1;
    assert(sg_motion_clear(&motion,&bank,0,1,50001)==1&&motion.count==3&&bank.count==5);
    n=sg_encode(&s,wire,sizeof wire);assert(!sg_motion_decode(&decoded,&motion,&bank,wire,n)&&!motion.count&&bank.count==2);
    /* Custom song rows are saved with motion and survive repeat/reorder.
       Legacy MSG1/MSG2 decode still sets steps=0. */
    sg_init(&s);assert(!sg_add(&s,"LIVE","PAT00001.MPT",2));s.row[0].steps=5;
    assert(!sg_repeat_last(&s)&&s.row[1].steps==5&&s.row[1].repeat==2);
    assert(!sg_replace(&s,1,"OTHER","PAT00002.MPT",21)&&s.row[1].repeat==2);
    assert(sg_motion_put(&motion,&bank,1,4,30,0)==1);
    n=sg_motion_encode(&s,&motion,&bank,motion_wire,sizeof motion_wire);assert(n>0&&!memcmp(motion_wire,"MSG3",4));
    assert(!sg_motion_decode(&decoded,&motion,&bank,motion_wire,n)&&decoded.row[0].steps==5&&decoded.row[1].steps==21&&motion.count==1);
    n=sg_encode(&s,wire,sizeof wire);assert(n==(int)(SG_WIRE_BASE+40u)&&!sg_decode(&decoded,wire,n)&&decoded.row[1].steps==21);
    assert(!sg_move(&decoded,1,0)&&decoded.row[0].steps==21);
    /* A 2-step cut repeats at steps 0 and 2, not the natural loop point.
       A 21-step row plays 4 natural steps and rests for 17. */
    sq_init(&bank);for(unsigned t=0;t<SQ_TRACKS;t++)assert(!sq_length(&bank,0,t,4));
    assert(sq_put(&bank,0,0,0,60,100,64)==1&&sq_put(&bank,0,0,3,61,100,1)==1);
    memset(on,0,sizeof on);memset(off,0,sizeof off);
    sq_bind(&q,&bank);sq_request_cycle(&q,0,1,2,2,0);tick(0,2);assert(on[60]==1&&!on[61]);
    tick(2,4);assert(on[60]==2&&!on[61]&&off[60]==1);tick(4,5);assert(!q.running&&off[60]==2);
    memset(on,0,sizeof on);memset(off,0,sizeof off);
    sq_bind(&q,&bank);sq_request_cycle(&q,0,1,21,2,0);tick(0,4);assert(on[60]==1&&on[61]==1);
    tick(4,21);assert(on[60]==1&&on[61]==1&&off[60]==1);
    tick(21,22);assert(on[60]==2);sq_request_cycle(&q,0,1,2,1,1);
    tick(22,42);assert(q.prepared&&q.remaining==0&&on[61]==2);tick(42,43);assert(q.launch_serial==2&&on[60]==3);
    tick(43,45);assert(!q.running&&bank.length[0][0]==4);
    puts("MSG3 exact-length row cycles, clipped notes, rests, repeat/reorder, chain and motion PASS");
    puts("MSG2 song motion, shared pool, absolute steps, release, CRC and legacy PASS");
    puts("odd-meter arrangement rounding, beat/bar divisions and exact chain PASS");
    puts("song: 256 rows, 176 latched key assignments, CRC, reorder/delete, repeat lengths, exact chaining and live launch PASS");
}
