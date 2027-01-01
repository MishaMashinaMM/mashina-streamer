/* SPDX-License-Identifier: GPL-3.0-only */
#include "sample_process.h"
#include "sel_tree.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define FAT 32u
#define FATSZ 520u
#define DATA (FAT+2*FATSZ)
#define BLOCKS (DATA+66000u)
static uint8_t (*image)[512];
static mf_volume v;
static se_work work;
static unsigned writes,corrupt_at,fail_lba=UINT32_MAX;
static unsigned last_phase,last_percent,phase_mask,inject_corruption,inject_slice_corruption;
static void le(uint8_t *p,uint32_t n,unsigned len){while(len--){*p++=(uint8_t)n;n>>=8;}}
static uint32_t u32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static int rd(void *ctx,uint32_t lba,uint8_t *b){(void)ctx;if(lba>=BLOCKS||lba==fail_lba)return -1;memcpy(b,image[lba],512);return 0;}
static int wr(void *ctx,uint32_t lba,uint8_t *b){(void)ctx;if(lba>=BLOCKS)return -1;memcpy(image[lba],b,512);if(++writes==corrupt_at)image[lba][50]^=1;return 0;}
static int sync_cb(void *ctx){(void)ctx;return 0;}
static void setup(void){
    image=calloc(BLOCKS,512);assert(image);
    uint8_t *b=image[0];le(b+11,512,2);b[13]=1;le(b+14,FAT,2);b[16]=2;
    le(b+32,BLOCKS,4);le(b+36,FATSZ,4);le(b+44,2,4);le(b+48,1,2);le(b+50,6,2);b[510]=0x55;b[511]=0xaa;
    memcpy(image[6],b,512);b=image[1];le(b,0x41615252,4);le(b+484,0x61417272,4);le(b+488,65999,4);le(b+492,3,4);le(b+508,0xaa550000,4);memcpy(image[7],b,512);
    b=image[FAT];le(b,0x0ffffff8,4);le(b+4,0x0fffffff,4);le(b+8,0x0fffffff,4);memcpy(image[FAT+FATSZ],b,512);
    assert(!mf_mount(&v,rd,0,0,BLOCKS));
}
static void clean(void){assert(!v.writing&&!v.write_failed&&!memcmp(image[FAT],image[FAT+FATSZ],FATSZ*512));assert(u32(image[FAT]+4)&0x08000000u);}
typedef struct {uint32_t len,rate;unsigned silence,extreme,pulses;} generator;
static int32_t value(const generator *g,uint32_t i){
    if(g->silence)return 0;
    if(g->pulses)return i%1024u>=256u&&i%1024u<768u?10000:0;
    if(g->extreme)return i&1?32767:-32768;
    return (int32_t)(i%20001u)-10000;
}
static int generated(void *ctx,uint32_t off,uint8_t *dst,uint32_t n){
    generator *g=ctx;uint8_t h[44]={0};memcpy(h,"RIFF",4);le(h+4,36+2*g->len,4);
    memcpy(h+8,"WAVEfmt ",8);le(h+16,16,4);le(h+20,1,2);le(h+22,1,2);le(h+24,g->rate,4);le(h+28,2*g->rate,4);le(h+32,2,2);le(h+34,16,2);memcpy(h+36,"data",4);le(h+40,2*g->len,4);
    for(unsigned i=0;i<n;i++,off++){
        if(off<44)dst[i]=h[off];
        else{uint16_t s=(uint16_t)value(g,(off-44)/2u);dst[i]=(uint8_t)(s>>((off&1u)*8u));}
    }
    return 0;
}
static void progress(void *ctx,unsigned phase,unsigned percent){
    (void)ctx;assert(phase<4&&percent<=100);
    if(phase==last_phase)assert(percent>=last_percent);
    else if(last_phase!=UINT32_MAX)assert(phase>last_phase);
    last_phase=phase;last_percent=percent;phase_mask|=1u<<phase;
    if(inject_corruption&&phase==SE_WRITE&&percent){corrupt_at=writes+1;inject_corruption=0;}
    if(inject_slice_corruption&&phase==SE_WRITE&&percent>25){corrupt_at=writes+1;inject_slice_corruption=0;}
}
static void begin_progress(void){last_phase=UINT32_MAX;last_percent=phase_mask=0;}
static mw_wav parse(const mf_entry *e,mf_file *f){mw_wav w;assert(!mf_open(&v,f,e)&&!mw_parse(mf_read_at,f,e->size,&w));return w;}
static void verify(const mf_entry *e,const generator *g,uint32_t first,uint32_t count,const se_process *p){
    mf_file f;mw_wav w=parse(e,&f);assert(w.sample_rate==g->rate&&w.data_bytes==2u*count&&e->size==w.data_offset+2u*count);
    uint32_t peak=0;for(uint32_t i=0;i<count;i++){int32_t x=value(g,first+i);unsigned a=x<0?(unsigned)-x:(unsigned)x;if(a>peak)peak=a;}
    uint32_t a=g->rate*p->fade_in_ms/1000u,b=g->rate*p->fade_out_ms/1000u;if(a>count)a=count;if(b>count)b=count;
    uint8_t buf[512];for(uint32_t at=0;at<count;){
        uint32_t n=count-at;if(n>256)n=256;assert(!mf_read_at(&f,w.data_offset+2*at,buf,2*n));
        for(unsigned i=0;i<n;i++){
            uint32_t pos=at+i,rev=count-1u-pos;
            int32_t x=value(g,first+(p->reverse?rev:pos));
            if(p->gain_step==SE_GAIN_NORMALIZE){if(peak)x=x*32767/(int32_t)peak;}
            else x=x*(int32_t)(5*p->gain_step)/100;
            if(pos<a)x=x*(int32_t)(a>1?pos*32768u/(a-1u):0)/32768;
            if(rev<b)x=x*(int32_t)(b>1?rev*32768u/(b-1u):0)/32768;
            if(x>32767)x=32767;
            if(x< -32768)x=-32768;
            assert((uint16_t)x==(uint16_t)(buf[2*i]|buf[2*i+1]<<8));
        }
        at+=n;
    }
}
int main(void){
    setup();mf_entry root,samples,srcdir,original,saved,edited,e;generator g={.len=70001,.rate=44100};
    assert(!mf_write_begin(&v,wr,sync_cb));assert(!mf_mkdir(&v,v.root,"STREAMER",&root));
    assert(!mf_mkdir(&v,root.cluster,"SAMPLES",&samples));assert(!mf_mkdir(&v,samples.cluster,"INPUT",&srcdir));
    assert(!mf_put(&v,srcdir.cluster,"SOURCE.WAV",44u+2*g.len,generated,&g,0,&original));
    assert(!mf_write_end(&v));clean();
    mf_file f;mw_wav w=parse(&original,&f);se_edit edit;assert(!se_init(&edit,&w));edit.start=7;edit.end=g.len-3;
    se_process p;se_defaults(&p);uint32_t sc=samples.cluster;
    begin_progress();assert(!se_save_wav(&v,root.cluster,&sc,&original,&edit,&p,&work,wr,sync_cb,progress,0,&saved));
    assert(!strcmp(saved.name,"EDIT001.WAV")||!strcmp(saved.name,"edit001.wav"));assert(sc==samples.cluster&&phase_mask==14u&&last_percent==100);
    verify(&saved,&g,edit.start,edit.end-edit.start,&p);clean();
    /* Existing file and directory both count toward the fresh-name sequence. */
    assert(mf_find_dir(&v,sc,"EDITED",&edited)==1);
    assert(!mf_write_begin(&v,wr,sync_cb));assert(!mf_mkdir(&v,edited.cluster,"edit009.wav",&e));assert(!mf_write_end(&v));
    p=(se_process){.gain_step=SE_GAIN_NORMALIZE,.reverse=1,.fade_in_ms=20,.fade_out_ms=40};
    begin_progress();assert(!se_save_wav(&v,root.cluster,&sc,&original,&edit,&p,&work,wr,sync_cb,progress,0,&saved));
    assert(!strcmp(saved.name,"EDIT010.WAV")||!strcmp(saved.name,"edit010.wav"));assert(phase_mask==15u);
    verify(&saved,&g,edit.start,edit.end-edit.start,&p);clean();
    /* Verify every original frame, independently of the saved results. */
    se_defaults(&p);verify(&original,&g,0,g.len,&p);
    /* Slice export is source-exact, checked and sequentially named. A
       pre-existing CHOPS filename/dir must not be reused. */
    uint32_t edges[257];sc_chop chop;sc_bind(&chop,edges,257);sc_reset(&chop,edit.start,edit.end);assert(!sc_equal(&chop,4));
    uint32_t chop_folder=0;unsigned completed=0;
    begin_progress();assert(!se_save_slices(&v,root.cluster,&sc,&original,&edit,&chop,&work,wr,sync_cb,progress,0,&chop_folder,work.slices,&completed));
    assert(completed==4&&phase_mask==14u&&last_percent==100);
    for(unsigned i=0;i<completed;i++)verify(&work.slices[i],&g,chop.edge[i],chop.edge[i+1]-chop.edge[i],&p);
    assert(mf_find_file(&v,chop_folder,"chop001.wav",&e)==1&&e.cluster==work.slices[0].cluster);mf_entry first_chop=e;
    clean();assert(!mf_write_begin(&v,wr,sync_cb)&&!mf_mkdir(&v,chop_folder,"chop009.wav",&e)&&!mf_write_end(&v));
    begin_progress();assert(!se_save_slices(&v,root.cluster,&sc,&original,&edit,&chop,&work,wr,sync_cb,progress,0,&chop_folder,work.slices,&completed));
    assert(completed==4&&mf_find_file(&v,chop_folder,"chop010.wav",&e)==1&&e.cluster==work.slices[0].cluster);
    assert(mf_find_file(&v,chop_folder,"chop001.wav",&e)==1&&e.cluster==first_chop.cluster);
    verify(&e,&g,chop.edge[0],chop.edge[1]-chop.edge[0],&p);
    verify(&original,&g,0,g.len,&p);clean();
    /* Ordinary chops can exceed the entire MIDI range; batch MAP cannot. */
    assert(!sc_equal(&chop,160));
    begin_progress();assert(!se_save_slices(&v,root.cluster,&sc,&original,&edit,&chop,&work,wr,sync_cb,progress,0,&chop_folder,0,&completed));
    assert(completed==160&&mf_find_file(&v,chop_folder,"chop173.wav",&e)==1);
    verify(&e,&g,chop.edge[159],chop.edge[160]-chop.edge[159],&p);
    unsigned pre=writes;assert(se_save_slices(&v,root.cluster,&sc,&original,&edit,&chop,&work,wr,sync_cb,0,0,&chop_folder,work.slices,&completed)<0&&writes==pre);
    clean();
    assert(!mf_write_begin(&v,wr,sync_cb)&&!mf_mkdir(&v,chop_folder,"chop9999.wav",&e)&&!mf_write_end(&v));
    assert(!sc_equal(&chop,2));
    begin_progress();assert(!se_save_slices(&v,root.cluster,&sc,&original,&edit,&chop,&work,wr,sync_cb,progress,0,&chop_folder,0,&completed));
    assert(completed==2&&mf_find_file(&v,chop_folder,"chop10000.wav",&e)==1);
    clean();
    generator notes={.len=4096,.rate=11025,.pulses=1};mf_entry take;
    assert(!mf_write_begin(&v,wr,sync_cb)&&!mf_put(&v,srcdir.cluster,"NOTES.WAV",44+2*notes.len,generated,&notes,0,&take)&&!mf_write_end(&v));
    se_edit ne;w=parse(&take,&f);assert(!se_init(&ne,&w));
    uint32_t ne_edges[5];sc_chop nc;sc_bind(&nc,ne_edges,5);sc_reset(&nc,0,notes.len);assert(!sc_equal(&nc,4));
    uint32_t inst=0,first_inst=0,folder=0;
    begin_progress();assert(!se_save_multisamples(&v,root.cluster,&inst,&take,&ne,&nc,&work,wr,sync_cb,progress,0,&folder,work.slices,&completed,36,1000));
    assert(completed==4&&folder&&mf_find_file(&v,folder,"note036.wav",&e)==1);
    first_inst=folder;
    for(unsigned i=0;i<4;i++)verify(&work.slices[i],&notes,1024*i+201,622,&p);
    begin_progress();assert(!se_save_multisamples(&v,root.cluster,&inst,&take,&ne,&nc,&work,wr,sync_cb,progress,0,&folder,work.slices,&completed,36,1000));
    assert(folder!=first_inst&&mf_find_file(&v,first_inst,"note036.wav",&e)==1);clean();
    /* SEL tree: visible root contents, one branch, closed project packages,
       no directory-count limit, cursor retained on refresh. */
    mf_entry projects,prj,private_dir,src_again;
    assert(!mf_write_begin(&v,wr,sync_cb));
    assert(!mf_mkdir(&v,root.cluster,"PROJECTS",&projects));
    assert(!mf_mkdir(&v,projects.cluster,"ACTIVE",&prj));
    assert(!mf_mkdir(&v,prj.cluster,"PRIVATE",&private_dir));
    assert(!mf_write_end(&v));
    st_catalog cat;assert(st_mount(&v,&cat)==1);
    sb_tree tree;assert(!sb_open(&v,&cat,&tree));assert(tree.count>=3);
    assert(sb_selected(&tree)->parent==root.cluster);
    while(sb_selected(&tree)->entry.cluster!=sc){assert(tree.index<tree.top+tree.count-1);assert(!sb_move(&v,&cat,&tree,1));}
    assert(sb_selected(&tree)->flags&SB_PROTECTED);
    assert(!sb_expand(&v,&cat,&tree,1)&&sb_selected(&tree)->flags&SB_OPEN);
    assert(mf_find_dir(&v,sc,"CHOPS",&src_again)==1); /* find through visible branch */
    while(sb_selected(&tree)->entry.cluster!=src_again.cluster){assert(tree.more||tree.index<tree.top+tree.count-1);assert(!sb_move(&v,&cat,&tree,1));}
    assert(sb_selected(&tree)->flags&SB_PROTECTED);
    assert(!sb_expand(&v,&cat,&tree,1)&&sb_selected(&tree)->flags&SB_OPEN);
    assert(!sb_move(&v,&cat,&tree,20));assert(sb_selected(&tree)->depth==2);
    sb_row remembered=*sb_selected(&tree);assert(!sb_refresh(&v,&cat,&tree));
    assert(sb_selected(&tree)->entry.cluster==remembered.entry.cluster);
    assert(!sb_move(&v,&cat,&tree,-10000)&&tree.index==0);
    while(sb_selected(&tree)->entry.cluster!=projects.cluster){assert(tree.more||tree.index<tree.top+tree.count-1);assert(!sb_move(&v,&cat,&tree,1));}
    assert(!sb_expand(&v,&cat,&tree,1)&&tree.expanded[0]==projects.cluster&&!tree.expanded[1]);
    assert(!sb_move(&v,&cat,&tree,1)&&sb_selected(&tree)->flags&SB_PROJECT);
    assert(!sb_expand(&v,&cat,&tree,1)&&!(sb_selected(&tree)->flags&SB_OPEN));
    clean();
    /* Read failure in peak pass must not open a write transaction. */
    p.gain_step=SE_GAIN_NORMALIZE;fail_lba=DATA+original.cluster-2+1;v.data_cached=UINT32_MAX;
    unsigned before=writes;begin_progress();assert(se_save_wav(&v,root.cluster,&sc,&original,&edit,&p,&work,wr,sync_cb,progress,0,&saved)<0);
    assert(writes==before);clean();
    /* Source failure during export reclaims unpublished chain. */
    p.gain_step=20;begin_progress();assert(se_save_wav(&v,root.cluster,&sc,&original,&edit,&p,&work,wr,sync_cb,progress,0,&saved)<0);
    fail_lba=UINT32_MAX;v.data_cached=UINT32_MAX;assert(!mf_find_file(&v,edited.cluster,"edit011.wav",&e));clean();
    /* Saturation, silence normalization, short/overlapping fades and rates. */
    for(unsigned k=0;k<3;k++){
        generator shortg={.len=k?7:100,.rate=k==0?11025:k==1?22050:44100,.extreme=k!=1,.silence=k==1};
        const char *name=k==0?"LOUD.WAV":k==1?"SILENT.WAV":"SHORT.WAV";
        assert(!mf_write_begin(&v,wr,sync_cb));assert(!mf_put(&v,srcdir.cluster,name,44+2*shortg.len,generated,&shortg,0,&e));assert(!mf_write_end(&v));
        w=parse(&e,&f);assert(!se_init(&edit,&w));p=(se_process){.gain_step=k==1?SE_GAIN_NORMALIZE:40,.fade_in_ms=k==2?2000:0,.fade_out_ms=k==2?2000:0,.reverse=k==2};
        begin_progress();assert(!se_save_wav(&v,root.cluster,&sc,&e,&edit,&p,&work,wr,sync_cb,progress,0,&saved));verify(&saved,&shortg,0,shortg.len,&p);clean();
    }
    /* Guard wrong root and dirty-media readback failure. */
    before=writes;assert(se_save_wav(&v,srcdir.cluster,&sc,&e,&edit,&p,&work,wr,sync_cb,0,0,&saved)<0&&writes==before);
    begin_progress();inject_corruption=1;
    assert(se_save_wav(&v,root.cluster,&sc,&e,&edit,&p,&work,wr,sync_cb,progress,0,&saved)<0&&v.write_failed);
    assert(!inject_corruption&&!(phase_mask&(1u<<SE_COMPLETE))&&!v.writing);
    assert(!mf_find_file(&v,edited.cluster,"edit014.wav",&saved));
    free(image);corrupt_at=writes=0;setup();
    generator slice_g={.len=4096,.rate=11025};
    assert(!mf_write_begin(&v,wr,sync_cb)&&!mf_mkdir(&v,v.root,"STREAMER",&root)&&!mf_mkdir(&v,root.cluster,"SAMPLES",&samples));
    assert(!mf_mkdir(&v,samples.cluster,"INPUT",&srcdir)&&!mf_put(&v,srcdir.cluster,"SOURCE.WAV",44+2*slice_g.len,generated,&slice_g,0,&original)&&!mf_write_end(&v));
    w=parse(&original,&f);assert(!se_init(&edit,&w));sc=samples.cluster;sc_reset(&chop,0,slice_g.len);assert(!sc_equal(&chop,4));
    inject_slice_corruption=1;begin_progress();
    assert(se_save_slices(&v,root.cluster,&sc,&original,&edit,&chop,&work,wr,sync_cb,progress,0,&chop_folder,work.slices,&completed)<0);
    assert(completed==1&&v.write_failed&&!v.writing&&!(phase_mask&(1u<<SE_COMPLETE)));
    assert(mf_find_file(&v,chop_folder,"chop001.wav",&e)==1&&!mf_find_file(&v,chop_folder,"chop002.wav",&saved));
    se_defaults(&p);verify(&e,&slice_g,0,1024,&p);verify(&original,&slice_g,0,slice_g.len,&p);
    free(image);corrupt_at=writes=0;setup();
    generator loopg={.len=8192,.rate=22050};
    assert(!mf_write_begin(&v,wr,sync_cb)&&!mf_mkdir(&v,v.root,"STREAMER",&root)&&!mf_mkdir(&v,root.cluster,"SAMPLES",&samples));
    assert(!mf_mkdir(&v,samples.cluster,"INPUT",&srcdir)&&!mf_put(&v,srcdir.cluster,"SOURCE.WAV",44+2*loopg.len,generated,&loopg,0,&original)&&!mf_write_end(&v));
    w=parse(&original,&f);assert(!se_init(&edit,&w)&&!edit.loop_enabled);
    edit.start=100;edit.end=8000;edit.loop=(mw_loop){800,7100,220,0};edit.loop_enabled=1;sc=samples.cluster;
    se_defaults(&p);begin_progress();assert(!se_save_wav(&v,root.cluster,&sc,&original,&edit,&p,&work,wr,sync_cb,progress,0,&saved));
    w=parse(&saved,&f);assert(w.data_offset==132&&w.loop.start==700&&w.loop.end==7000&&w.loop.fade==220&&!w.loop.tail);
    verify(&saved,&loopg,100,7900,&p);verify(&original,&loopg,0,8192,&p);clean();
    static pv_memory pm;static pv_player player;
    assert(!pv_prepare(&player,0,&v,&saved,&pm,60,0)&&player.sample[0].loop.end==7000);
    pv_arm(&player,&pm);pv_event(&player,PV_EVENT(PV_ON,0,60),1);assert(player.voice[0].loop_mode);
    pv_event(&player,PV_EVENT(PV_OFF,0,60),0);assert(!pv_active(&player)); /* gate changed while held */
    memset(&player,0,sizeof player);
    assert(!pv_prepare_loop_file(&player,&v,&saved,&pm)&&player.sample[0].loop.start==0&&player.sample[0].loop.end==6300&&player.sample[0].samples==6300);
    memset(&player,0,sizeof player);
    pv_map_ref refs[128]={0};refs[36]=(pv_map_ref){.cluster=saved.cluster,.size=saved.size};
    static pv_note_params params[128];params[36].flags=PV_NOTE_GATE;
    assert(!pv_prepare_map(&player,0,&v,refs,&pm,0)&&!pv_cache_multi(&player));player.track[0].notes=params;
    pv_arm(&player,&pm);pv_event(&player,PV_EVENT(PV_LOCAL_ON,0,36),0);assert(player.voice[0].loop_mode);
    pv_event(&player,PV_EVENT(PV_LOCAL_OFF,0,36),0);assert(!pv_active(&player));
    assert(!mf_write_begin(&v,wr,sync_cb));mf_entry bank,inst_dir,copy;assert(!mf_mkdir(&v,root.cluster,"INSTRUMENTS",&inst_dir));
    assert(mf_find_dir(&v,sc,"EDITED",&edited)==1);
    assert(!mf_mkdir(&v,inst_dir.cluster,"BANK",&bank)&&!mf_mut_copy(&v,edited.cluster,&saved,bank.cluster,"BANK036.WAV",0,&copy,0,0));
    assert(!mf_write_end(&v));
    memset(&player,0,sizeof player);assert(!pv_prepare_multi(&player,0,&v,bank.cluster,&pm,0)&&!pv_cache_multi(&player));
    pv_arm(&player,&pm);pv_event(&player,PV_EVENT(PV_ON,0,36),1);assert(player.voice[0].loop_mode);
    pv_event(&player,PV_EVENT(PV_OFF,0,36),1);assert(!pv_active(&player));
    edit.loop.tail=1;p.reverse=1;begin_progress();assert(!se_save_wav(&v,root.cluster,&sc,&original,&edit,&p,&work,wr,sync_cb,progress,0,&saved));
    w=parse(&saved,&f);assert(w.loop.start==900&&w.loop.end==7200&&w.loop.fade==220&&w.loop.tail==1);
    verify(&saved,&loopg,100,7900,&p);assert(!se_init(&edit,&w)&&edit.loop_enabled&&edit.loop.tail==1);
    /* The persisted ON flag follows the file into both mapping modes. */
    refs[37]=(pv_map_ref){.cluster=saved.cluster,.size=saved.size};params[37].flags=PV_NOTE_GATE;
    assert(!mf_write_begin(&v,wr,sync_cb)&&!mf_mut_copy(&v,edited.cluster,&saved,bank.cluster,"BANK037.WAV",0,&copy,0,0)&&!mf_write_end(&v));
    for(unsigned multi=0;multi<2;multi++){
        memset(&player,0,sizeof player);
        if(multi)assert(!pv_prepare_multi(&player,0,&v,bank.cluster,&pm,0));
        else{assert(!pv_prepare_map(&player,0,&v,refs,&pm,0));player.track[0].notes=params;}
        assert(!pv_cache_multi(&player));pv_arm(&player,&pm);
        pv_set_timing(&player,0,1,3);
        pv_event(&player,PV_EVENT(PV_LOCAL_ON,0,37),1);
        assert(player.voice[0].source->loop.tail==1&&player.voice[0].sync_units==4u&&pv_pending(&player)==1);
        int16_t out[128];int32_t mix[64];
        for(unsigned i=0;i<16;i++){int rc;while((rc=pv_service(&player))>0){}assert(!rc);pv_render(&player,out,mix,64);}
        pv_event(&player,PV_EVENT(PV_LOCAL_OFF,0,37),1);assert(player.voice[0].loop_release);
        for(unsigned i=0;i<600&&pv_active(&player);i++){
            int rc;while((rc=pv_service(&player))>0){}assert(!rc);pv_render(&player,out,mix,64);
        }
        assert(!pv_active(&player)&&!player.track[0].underruns);
        assert(!pv_service(&player)&&player.free_count==player.sector_count);
    }
    clean();free(image);
    puts("loop WAV: smpl/msxf, trim/reverse translation, unchanged PCM, CLASSIC/MAP/MULTI GATE PASS");
    puts("EDIT slice export: sequential exact PCM, no overwrite, partial verified prefix and dirty guard PASS");
    puts("EDIT save new WAV: multi-window reverse, trim, exact normalization, fades, saturation, silence, names, source preservation and write safety PASS");
}
