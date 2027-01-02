/* SPDX-License-Identifier: GPL-3.0-only */
#include "project.h"
#include "patterns.h"
#include "song.h"
#include "song_store.h"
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
static sp_work w;
static st_track tracks[PV_TRACKS],loaded[PV_TRACKS];
static unsigned writes,fail_at;
typedef struct {unsigned phase,percent,events,intermediate,complete;} progress_log;
static void progress(void *ctx,unsigned phase,unsigned percent){
    progress_log *p=ctx;
    assert(phase<=SP_COMPLETE&&percent<=100);
    if(!p->events){assert(phase==SP_SCANNING&&percent==0);}
    else{assert(phase>=p->phase&&percent>=p->percent);}
    if(phase==SP_COPYING){assert(percent<100);if(percent>0&&percent<99)p->intermediate++;}
    if(phase==SP_FINALIZING)assert(percent==99);
    if(phase==SP_COMPLETE){assert(p->phase==SP_FINALIZING&&percent==100);p->complete++;}
    p->phase=phase;p->percent=percent;p->events++;
}
static uint32_t seed;
static uint32_t r32(const uint8_t *p){return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static void le(uint8_t *p,uint32_t x,unsigned n){while(n--){*p++=(uint8_t)x;x>>=8;}}
static int rd(void *ctx,uint32_t lba,uint8_t *b){(void)ctx;if(lba>=BLOCKS)return -1;memcpy(b,image[lba],512);return 0;}
static int wr(void *ctx,uint32_t lba,uint8_t *b){(void)ctx;if(lba>=BLOCKS)return -1;if(++writes==fail_at)return -1;memcpy(image[lba],b,512);return 0;}
static int sync_cb(void *ctx){(void)ctx;return 0;}
static int bytes_read(void *ctx,uint32_t off,uint8_t *b,uint32_t n){memcpy(b,(uint8_t *)ctx+off,n);return 0;}
static uint32_t checksum(const uint8_t *p,uint32_t n){uint32_t c=~0u;while(n--){c^=*p++;for(unsigned j=0;j<8;j++)c=(c>>1)^(0xedb88320u&(0u-(c&1u)));}return ~c;}
static int pattern(void *ctx,uint32_t off,uint8_t *b,uint32_t n){(void)ctx;for(unsigned i=0;i<n;i++)b[i]=(uint8_t)((off+i)*3u+seed);return 0;}
static void setup(void){
    image=calloc(BLOCKS,512);assert(image);
    uint8_t *b=image[0];le(b+11,512,2);b[13]=1;le(b+14,FAT,2);b[16]=2;
    le(b+32,BLOCKS,4);le(b+36,FATSZ,4);le(b+44,2,4);le(b+48,1,2);le(b+50,6,2);b[510]=0x55;b[511]=0xaa;
    memcpy(image[6],b,512);b=image[1];le(b,0x41615252,4);le(b+484,0x61417272,4);le(b+488,65999,4);le(b+492,3,4);le(b+508,0xaa550000,4);memcpy(image[7],b,512);
    b=image[FAT];le(b,0x0ffffff8,4);le(b+4,0x0fffffff,4);le(b+8,0x0fffffff,4);memcpy(image[FAT+FATSZ],b,512);
    assert(!mf_mount(&v,rd,0,0,BLOCKS));
}
static void identical_fats(void){assert(!memcmp(image[FAT],image[FAT+FATSZ],FATSZ*512));assert(r32(image[FAT]+4)&0x08000000u);}
static void make_file(uint32_t p,const char *name,uint32_t size,unsigned s,mf_entry *e){seed=s;assert(!mf_put(&v,p,name,size,pattern,0,0,e));}
int main(void){
    setup();mf_entry root,ins,sam,piano,drums,a,b,c,e;
    assert(!mf_write_begin(&v,wr,sync_cb));
    assert(!mf_mkdir(&v,v.root,"STREAMER",&root));
    assert(!mf_mkdir(&v,root.cluster,"INSTRUMENTS",&ins));
    assert(!mf_mkdir(&v,root.cluster,"SAMPLES",&sam));
    assert(!mf_mkdir(&v,ins.cluster,"Old Grand Piano",&piano));
    assert(!mf_mkdir(&v,sam.cluster,"POSTY1",&drums));
    make_file(piano.cluster,"piano036.wav",130000,11,&a);
    make_file(piano.cluster,"piano037.wav",3001,12,&b);
    make_file(drums.cluster,"my kick long.wav",1701,23,&c);
    for(unsigned i=0;i<24;i++){char n[13];snprintf(n,sizeof n,"S%07u.WAV",i);make_file(drums.cluster,n,60,i,&e);}
    assert(!mf_write_end(&v));identical_fats();assert(r32(image[1]+488)==UINT32_MAX&&r32(image[7]+492)==UINT32_MAX);
    st_catalog cat;assert(st_mount(&v,&cat)==1);
    static st_track empty[PV_TRACKS];st_catalog blank=cat;progress_log log={0};
    assert(!sp_save(&v,&blank,"EMPTY",0,&w,empty,wr,sync_cb,progress,&log)&&log.complete==1&&!log.intermediate);
    memset(&log,0,sizeof log);
    tracks[0].enabled=1;tracks[0].channel=4;tracks[0].note=36;
    tracks[0].attenuation=35;tracks[0].pan=-100;tracks[0].delay_ms=250;tracks[0].transpose=12;
    tracks[0].fx=(fx_params){.drive=84,.chorus=7,.delay=15,.reverb=25,.cutoff=23,.type=2,.resonance=90,.filter_dry=20,.crush=15,.crush_dry=5,.down=63,.down_dry=10,.delay_time=98,.delay_sync=5,.delay_feedback=90,.chorus_rate=80,.reverb_decay=99};
    fx_eq saved_eq={-15,7,15,1},loaded_eq={0};
    cc_bank bank,loaded_bank;cc_defaults(&bank);bank.bpm=173;bank.count=64;bank.row[0]=(cc_row){74,9,0,CT_CUTOFF,CC_ON,0,127};bank.row[1]=(cc_row){7,0,CC_GLOBAL,CT_BPM,CC_ON|CC_REVERSE,12,111};
    for(unsigned i=2;i<64;i++)bank.row[i]=(cc_row){i,15,5,CT_DELAY,CC_ON|CC_TOGGLE,0,127};
    tracks[0].notes[36]=(pv_note_params){35,250,-100,12,17};
    tracks[0].quantize=3;tracks[0].sync=5;tracks[1].quantize=8;tracks[2].sync=7;
    tracks[1].pan=100;tracks[1].transpose=-12;
    for(unsigned i=0;i<128;i++)tracks[0].map[i]=st_reference(2,drums.cluster,&c);
    tracks[0].classic=st_reference(1,piano.cluster,&b);
    tracks[1].mode=ST_CLASSIC;tracks[1].root=60;tracks[1].classic=st_reference(1,piano.cluster,&a);
    tracks[2].mode=ST_MULTI;tracks[2].instrument=piano.cluster;tracks[2].enabled=1;
    assert(!sp_save_full(&v,&cat,"PUNKY01",0,&w,tracks,wr,sync_cb,progress,&log,&saved_eq,&bank));assert(log.complete==1&&log.intermediate>=3);identical_fats();
    mf_entry project,folder,sample,prjcat;
    assert(mf_find_dir(&v,cat.category[3],"PUNKY01",&project)==1);
    assert(mf_find_file(&v,project.cluster,"PUNKY01.MSP",&e)==1);assert(image[DATA+e.cluster-2][8]==0);
    assert(mf_find_dir(&v,project.cluster,"SAMPLES",&prjcat)==1);
    assert(mf_find_dir(&v,prjcat.cluster,"POSTY1",&folder)==1);
    assert(mf_find_file(&v,folder.cluster,"my kick long.wav",&sample)==1);
    assert(sample.cluster!=c.cluster&&sample.size==c.size);
    mf_dir d;assert(!mf_open_dir(&v,folder.cluster,&d));assert(mf_next_wav(&d,&e)==1&&mf_next_wav(&d,&e)==0);
    assert(tracks[0].map[127].cluster==sample.cluster&&st_category(tracks[0].map[0])==5);
    assert(tracks[2].instrument!=piano.cluster);
    /* Reopen with fresh FAT caches, no dependency on original library. */
    assert(!mf_mount(&v,rd,0,0,BLOCKS));st_catalog fresh,active;
    assert(st_mount(&v,&fresh)==1);fresh.category[1]=fresh.category[2]=0;assert(!sp_load_full(&v,&fresh,"PUNKY01",&w,loaded,&active,&loaded_eq,&loaded_bank));
    assert(!memcmp(&saved_eq,&loaded_eq,sizeof saved_eq));assert(!memcmp(&bank,&loaded_bank,sizeof bank));
    assert(!memcmp(loaded,tracks,sizeof tracks));
    assert(mf_find_dir(&v,active.category[4],"Old Grand Piano",&folder)==1);
    assert(mf_find_file(&v,folder.cluster,"piano037.wav",&e)==1&&e.size==b.size);
    /* Convert the new byte manifest to v6, then to earlier formats. */
    assert(mf_find_file(&v,project.cluster,"PUNKY01.MSP",&e)==1);
    mf_file f;assert(!mf_open(&v,&f,&e));assert(!mf_read_at(&f,0,w.bytes,e.size));
    uint32_t oldsize=e.size-SP_HEADER+SP_V6_HEADER;
    memmove(w.bytes+SP_V6_HEADER,w.bytes+SP_HEADER,e.size-SP_HEADER);
    memcpy(w.bytes,"MSP6",4);le(w.bytes+4,oldsize,4);le(w.bytes+oldsize-4,checksum(w.bytes,oldsize-4),4);
    assert(!mf_write_begin(&v,wr,sync_cb));assert(!mf_put(&v,project.cluster,"PUNKY01.MSP",oldsize,bytes_read,w.bytes,1,&e));assert(!mf_write_end(&v));
    assert(!sp_load_full(&v,&fresh,"PUNKY01",&w,loaded,&active,&loaded_eq,&loaded_bank));
    assert(loaded[0].notes[36].flags==17&&!loaded[0].quantize&&!loaded[0].sync&&!loaded[1].quantize&&!loaded[2].sync);
    assert(!mf_open(&v,&f,&e));assert(!mf_read_at(&f,0,w.bytes,e.size));
    oldsize=e.size-SP_V6_HEADER+SP_V5_HEADER;
    memmove(w.bytes+SP_V5_HEADER,w.bytes+SP_V6_HEADER,e.size-SP_V6_HEADER);
    memcpy(w.bytes,"MSP5",4);le(w.bytes+4,oldsize,4);
    le(w.bytes+oldsize-4,checksum(w.bytes,oldsize-4),4);
    assert(!mf_write_begin(&v,wr,sync_cb));assert(!mf_put(&v,project.cluster,"PUNKY01.MSP",oldsize,bytes_read,w.bytes,1,&e));assert(!mf_write_end(&v));
    assert(!sp_load_full(&v,&fresh,"PUNKY01",&w,loaded,&active,&loaded_eq,&loaded_bank));
    assert(!loaded[0].notes[36].flags&&!loaded[0].notes[36].attenuation&&!loaded[0].quantize&&!loaded[0].sync);
    assert(!memcmp(&bank,&loaded_bank,sizeof bank));
    assert(!mf_open(&v,&f,&e));assert(!mf_read_at(&f,0,w.bytes,e.size));
    oldsize=e.size-SP_V5_HEADER+446u;memmove(w.bytes+446,w.bytes+SP_V5_HEADER,e.size-SP_V5_HEADER);
    memcpy(w.bytes,"MSP4",4);le(w.bytes+4,oldsize,4);w.bytes[221]=32;
    le(w.bytes+oldsize-4,checksum(w.bytes,oldsize-4),4);
    assert(!mf_write_begin(&v,wr,sync_cb));assert(!mf_put(&v,project.cluster,"PUNKY01.MSP",oldsize,bytes_read,w.bytes,1,&e));assert(!mf_write_end(&v));
    assert(!sp_load_full(&v,&fresh,"PUNKY01",&w,loaded,&active,&loaded_eq,&loaded_bank));
    assert(!loaded[0].notes[36].flags&&!loaded[0].notes[36].attenuation&&!loaded[0].quantize&&!loaded[0].sync);
    assert(loaded_bank.count==32&&loaded_bank.bpm==bank.bpm&&!memcmp(loaded_bank.row,bank.row,32*sizeof(cc_row)));
    for(unsigned i=32;i<64;i++)assert(!loaded_bank.row[i].flags);
    /* Invalid timing cannot be published, even with valid source refs. */
    tracks[0].quantize=PV_TIMING_MAX+1u;
    assert(sp_save(&v,&cat,"BADTIME",0,&w,tracks,wr,sync_cb,0,0)<0);
    assert(!mf_find_dir(&v,cat.category[ST_PROJECTS],"BADTIME",&e));
    tracks[0].quantize=3;
    /* SAVE keeps original data and updates state; SAVE AS copies project assets. */
    tracks[0].channel=9;memset(&log,0,sizeof log);assert(!sp_save(&v,&cat,"PUNKY01",1,&w,tracks,wr,sync_cb,progress,&log)&&log.complete==1);
    assert(tracks[0].map[0].cluster==sample.cluster);
    assert(!sp_save(&v,&cat,"PUNKY02",0,&w,tracks,wr,sync_cb,0,0));
    assert(tracks[0].map[0].cluster!=sample.cluster);
    assert(!sp_load(&v,&fresh,"PUNKY01",&w,loaded,&active)&&loaded[0].channel==9);
    /* Adding a note to a locked instrument cannot change a previous snapshot. */
    assert(!mf_write_begin(&v,wr,sync_cb));make_file(piano.cluster,"piano038.wav",1000,13,&e);assert(!mf_write_end(&v));
    uint32_t saved_bank=tracks[2].instrument;tracks[2].instrument=piano.cluster;
    assert(sp_save(&v,&cat,"PUNKY02",1,&w,tracks,wr,sync_cb,0,0)==-2);
    assert(mf_find_file(&v,saved_bank,"piano038.wav",&e)==0);
    tracks[2].instrument=saved_bank;
    /* Source path collision must not overwrite existing project WAV or MSP. */
    tracks[0].map[0]=st_reference(2,drums.cluster,&c);
    image[DATA+c.cluster-2][0]^=1;
    assert(sp_save(&v,&cat,"PUNKY02",1,&w,tracks,wr,sync_cb,0,0)==-2);
    assert(!sp_load(&v,&fresh,"PUNKY02",&w,loaded,&active)&&loaded[0].map[0].cluster!=c.cluster);
    identical_fats();
    /* A corrupted MSP never replaces live settings. */
    assert(mf_find_dir(&v,fresh.category[3],"PUNKY02",&project)==1);
    assert(mf_find_file(&v,project.cluster,"PUNKY02.MSP",&e)==1);
    image[DATA+e.cluster-2][0]^=1;
    assert(sp_load(&v,&fresh,"PUNKY02",&w,loaded,&active)<0&&loaded[0].channel==9);
    image[DATA+e.cluster-2][0]^=1;
    /* MSP8 uses the same verified transaction, with staged sequence validation.
       Empty old projects initialize an empty sequence; bad CRC cannot publish. */
    st_catalog seqcat=cat;static sq_bank seq,seq_loaded;sq_init(&seq);sq_init(&seq_loaded);
    assert(sq_put_timed(&seq,7,5,63,127,82,64,13)==1&&!sq_length(&seq,7,5,64));
    assert(sq_put_timed(&seq,7,5,0,SQ_AUTO_FIRST+CT_PAN,200,2,0)==1);
    assert(sq_put_timed(&seq,7,5,63,SQ_AUTO_FIRST+CT_PAN,0,1,0)==1);
    bank.meter_beats=7;bank.meter_unit=8;bank.quant_strength=62;bank.swing=6;seq.swing=6;
    assert(!sp_save_sequence(&v,&seqcat,"SEQTEST",0,&w,empty,wr,sync_cb,0,0,&saved_eq,&bank,&seq));
    assert(!sp_load_sequence(&v,&seqcat,"SEQTEST",&w,loaded,&active,&loaded_eq,&loaded_bank,&seq_loaded));
    assert(loaded_bank.meter_beats==7&&loaded_bank.meter_unit==8&&loaded_bank.quant_strength==62&&loaded_bank.swing==6&&seq_loaded.swing==6);
    static uint8_t midi[16384];uint8_t channels[SQ_TRACKS]={0,1,2,3,4,5};char midname[13];
    unsigned writes_before=writes;
    assert(sp_export_midi(&v,&seqcat,"SEQTEST",&seq,7,173,channels,midi,8,wr,sync_cb,midname)<0&&writes==writes_before);
    assert(sp_export_midi(&v,&seqcat,"MISSING",&seq,7,173,channels,midi,sizeof midi,wr,sync_cb,midname)<0&&writes==writes_before);
    assert(!sp_export_midi_meter(&v,&seqcat,"SEQTEST",&seq,7,173,7,8,channels,midi,sizeof midi,wr,sync_cb,midname)&&!strcmp(midname,"P08_0001.MID"));
    assert(!sp_export_midi_meter(&v,&seqcat,"SEQTEST",&seq,7,173,7,8,channels,midi,sizeof midi,wr,sync_cb,midname)&&!strcmp(midname,"P08_0002.MID"));
    assert(seq_loaded.count==3&&seq_loaded.length[7][5]==64&&sq_get(&seq_loaded,7,5,63,127)->velocity==82&&sq_get(&seq_loaded,7,5,63,127)->phase==13);
    assert(mf_find_dir(&v,seqcat.category[3],"SEQTEST",&project)==1);
    assert(mf_find_file(&v,project.cluster,"P08_0001.MID",&e)==1);
    assert(!mf_open(&v,&f,&e)&&!mf_read_at(&f,0,w.bytes,e.size)&&!memcmp(w.bytes,midi,e.size));
    assert(mf_find_file(&v,project.cluster,"SEQTEST.MSP",&e)==1);
    assert(!mf_open(&v,&f,&e)&&!mf_read_at(&f,0,w.bytes,e.size));
    assert(sq_get(&seq_loaded,7,5,0,SQ_AUTO_FIRST+CT_PAN)->phase==0&&sq_get(&seq_loaded,7,5,63,SQ_AUTO_FIRST+CT_PAN)->velocity==0);
    assert(w.bytes[8]==7&&w.bytes[9]==8);w.bytes[9]=3;
    le(w.bytes+e.size-4,checksum(w.bytes,e.size-4),4);
    assert(!mf_write_begin(&v,wr,sync_cb));assert(!mf_put(&v,project.cluster,"SEQTEST.MSP",e.size,bytes_read,w.bytes,1,&e));assert(!mf_write_end(&v));
    assert(sp_load_sequence(&v,&seqcat,"SEQTEST",&w,loaded,&active,&loaded_eq,&loaded_bank,&seq_loaded)<0&&loaded_bank.meter_unit==8);
    assert(!mf_open(&v,&f,&e)&&!mf_read_at(&f,0,w.bytes,e.size));w.bytes[9]=8;
    le(w.bytes+e.size-4,checksum(w.bytes,e.size-4),4);
    assert(!mf_write_begin(&v,wr,sync_cb));assert(!mf_put(&v,project.cluster,"SEQTEST.MSP",e.size,bytes_read,w.bytes,1,&e));assert(!mf_write_end(&v));
    image[DATA+e.cluster-2][0]^=1;
    assert(sp_load_sequence(&v,&seqcat,"SEQTEST",&w,loaded,&active,&loaded_eq,&loaded_bank,&seq_loaded)<0&&seq_loaded.count==3);
    image[DATA+e.cluster-2][0]^=1;
    assert(!sp_load_sequence(&v,&fresh,"EMPTY",&w,loaded,&active,&loaded_eq,&loaded_bank,&seq_loaded)&&!seq_loaded.count);
    /* Independent pattern banks exceed cache slots, preserve highest default
       numbering across gaps and names, and copy with project SAVE AS. */
    mf_entry pattern_root,bank_a,bank_b,entry;
    static uint8_t pattern_data[MP_WIRE_MAX];
    assert(!mf_write_begin(&v,wr,sync_cb));
    assert(!mf_mkdir(&v,project.cluster,"PATTERNS",&pattern_root));
    assert(!mf_mkdir(&v,pattern_root.cluster,"LIVE",&bank_a));
    assert(!mf_mkdir(&v,pattern_root.cluster,"STUDIO",&bank_b));
    char generic[9];mp_list list;
    for(unsigned i=0;i<23;i++){
        assert(!mp_list_scan(&v,&list,bank_a.cluster,0,0)&&list.total==i);
        assert(!mp_generic(list.highest,generic));
        assert(!mp_save(&v,bank_a.cluster,generic,&seq,7,pattern_data,0,&entry));
    }
    assert(!mp_save(&v,bank_a.cluster,"VERSE",&seq,7,pattern_data,0,&entry));
    assert(mp_save(&v,bank_a.cluster,"VERSE",&seq,7,pattern_data,0,&entry)<0);
    assert(!mp_save(&v,bank_b.cluster,"PAT00001",&seq,7,pattern_data,0,&entry));
    assert(mf_find_file(&v,bank_a.cluster,"PAT00002.MPT",&entry)==1);
    assert(!mf_mut_remove(&v,bank_a.cluster,&entry,0));
    assert(mf_find_file(&v,bank_a.cluster,"VERSE.MPT",&entry)==1);
    mf_entry renamed;
    assert(!mf_mut_rename(&v,bank_a.cluster,&entry,0,"CHORUS.MPT",&renamed));
    assert(!mf_write_end(&v));
    assert(!mp_list_scan(&v,&list,bank_a.cluster,0,16)&&list.total==23&&list.count==7&&list.highest==23);
    assert(!mp_generic(list.highest,generic)&&!strcmp(generic,"PAT00024"));
    assert(!mp_list_focus(&v,&list,renamed.cluster)&&list.row[list.selected].cluster==renamed.cluster);
    assert(!mf_open(&v,&f,&renamed)&&!mf_read_at(&f,0,pattern_data,renamed.size));
    assert(mp_validate(pattern_data,renamed.size)==3);
    assert(!memcmp(pattern_data,"MPT3",4));
    assert(!mp_decode(&seq_loaded,3,pattern_data,renamed.size)&&sq_get(&seq_loaded,3,5,63,127)->velocity==82);
    pattern_data[12]^=1;
    assert(mp_decode(&seq_loaded,3,pattern_data,renamed.size)<0&&sq_get(&seq_loaded,3,5,63,127)->velocity==82);
    /* Song files use names, not the old project's FAT clusters. */
    static sg_song song,song_loaded;static sg_index refs;static uint8_t songwire[SG_WIRE_MAX];
    sg_init(&song);assert(!sg_add(&song,"LIVE","CHORUS.MPT",2)&&!sg_add(&song,"STUDIO","PAT00001.MPT",1));
    assert(!sg_assign(&song,10,15,1));assert(!sg_resolve(&v,pattern_root.cluster,&song,&refs));
    mf_entry songroot,songfile;
    assert(!mf_write_begin(&v,wr,sync_cb));assert(!mf_mkdir(&v,project.cluster,"SONGS",&songroot));
    assert(!sg_save(&v,songroot.cluster,"SON00001",&song,songwire,0,&songfile));
    assert(!mf_write_end(&v));assert(!mp_list_scan(&v,&list,songroot.cluster,2,0)&&list.highest==1&&list.total==1);
    assert(!sp_save_sequence_from(&v,&seqcat,"SEQCLONE",0,&w,empty,wr,sync_cb,0,0,&saved_eq,&bank,&seq,"SEQTEST",1u<<7));
    assert(mf_find_dir(&v,seqcat.category[3],"SEQCLONE",&project)==1);
    assert(mf_find_dir(&v,project.cluster,"PATTERNS",&pattern_root)==1);
    assert(mf_find_dir(&v,pattern_root.cluster,"LIVE",&bank_a)==1);
    assert(!mp_list_scan(&v,&list,bank_a.cluster,0,0)&&list.total==23&&list.highest==23);
    assert(mf_find_dir(&v,pattern_root.cluster,"STUDIO",&bank_b)==1);
    assert(!mp_list_scan(&v,&list,bank_b.cluster,0,0)&&list.total==1);
    assert(mf_find_dir(&v,project.cluster,"SONGS",&songroot)==1);
    assert(mf_find_file(&v,songroot.cluster,"SON00001.MSG",&songfile)==1);
    assert(!mf_open(&v,&f,&songfile)&&!mf_read_at(&f,0,songwire,songfile.size)&&!sg_decode(&song_loaded,songwire,songfile.size));
    uint32_t prior=refs.cluster[0];
    assert(!sg_resolve(&v,pattern_root.cluster,&song_loaded,&refs)&&refs.cluster[0]!=prior&&song_loaded.key[10][15]==2);

    /* Clone the active song, including independent MSG2 automation. A
       repeated reference copies once, distinct source banks with the same
       filename still become distinct files in the new bank. */
    static sg_dup_work dup;
    static sq_bank motion_bank;static sg_motion motion,decoded_motion;
    static uint8_t motion_bytes[SG_MOTION_MAX];
    song=song_loaded;song.row[0].steps=23;
    assert(!sg_add(&song,"LIVE","PAT00001.MPT",3)&&!sg_add(&song,"STUDIO","PAT00001.MPT",4));
    sq_init(&motion_bank);assert(sg_motion_put(&motion,&motion_bank,0,32,17,1)==1);
    assert(sg_motion_put(&motion,&motion_bank,0,64,SG_AUTO_RELEASE,0)==1);
    assert(!sg_resolve(&v,pattern_root.cluster,&song,&refs));
    static sg_index cloned_refs;
    mf_entry orig,shallow,deep,deep_bank,unused;
    assert(!mf_write_begin(&v,wr,sync_cb));
    assert(!sg_motion_save(&v,songroot.cluster,"ORIGINAL",&song,&motion,&motion_bank,motion_bytes,0,&orig));
    assert(!sg_duplicate(&v,songroot.cluster,pattern_root.cluster,"SHARED",&song,&motion,&motion_bank,0,&dup,pattern_data,&shallow,0,0));
    assert(!memcmp(&song,&dup.song,sizeof song));
    assert(!sg_duplicate(&v,songroot.cluster,pattern_root.cluster,"PRIVATE",&song,&motion,&motion_bank,&refs,&dup,pattern_data,&deep,0,0));
    assert(!strcmp(dup.song.row[0].bank,"PRIVATE")&&!strcmp(dup.song.row[1].name,dup.song.row[3].name));
    assert(strcmp(dup.song.row[1].name,dup.song.row[2].name)&&dup.song.row[3].repeat==4&&dup.song.key[10][15]==2);
    assert(sg_duplicate(&v,songroot.cluster,pattern_root.cluster,"PRIVATE",&song,&motion,&motion_bank,&refs,&dup,pattern_data,&unused,0,0)==SG_DUP_EXISTS);
    assert(sg_duplicate(&v,songroot.cluster,pattern_root.cluster,"LIVE",&song,&motion,&motion_bank,&refs,&dup,pattern_data,&unused,0,0)==SG_DUP_EXISTS);
    assert(!mf_write_end(&v));
    assert(mf_find_dir(&v,pattern_root.cluster,"SHARED",&unused)==0);
    assert(mf_find_dir(&v,pattern_root.cluster,"PRIVATE",&deep_bank)==1&&!mp_list_scan(&v,&list,deep_bank.cluster,0,0)&&list.total==3);
    assert(!mf_open(&v,&f,&deep)&&!mf_read_at(&f,0,motion_bytes,deep.size)&&!sg_motion_decode(&song_loaded,&decoded_motion,&motion_bank,motion_bytes,deep.size));
    assert(!sg_resolve(&v,pattern_root.cluster,&song_loaded,&cloned_refs));
    for(unsigned i=0;i<song.count;i++){
        assert(cloned_refs.parent[i]==deep_bank.cluster&&cloned_refs.cluster[i]!=refs.cluster[i]&&cloned_refs.size[i]==refs.size[i]);
        mf_entry src={.cluster=refs.cluster[i],.size=refs.size[i]},dst={.cluster=cloned_refs.cluster[i],.size=cloned_refs.size[i]};
        assert(!mf_open(&v,&f,&src)&&!mf_read_at(&f,0,pattern_data,src.size));
        assert(!mf_open(&v,&f,&dst)&&!mf_read_at(&f,0,motion_bytes,dst.size));
        assert(!memcmp(pattern_data,motion_bytes,dst.size)&&mp_validate(motion_bytes,dst.size)==3);
    }
    assert(cloned_refs.cluster[1]==cloned_refs.cluster[3]&&cloned_refs.cluster[1]!=cloned_refs.cluster[2]);
    assert(sg_motion_get(&decoded_motion,&motion_bank,0,32)->velocity==17);
    assert(sg_motion_put(&decoded_motion,&motion_bank,0,32,90,0)==1);
    assert(!mf_write_begin(&v,wr,sync_cb));
    assert(!sg_motion_save(&v,songroot.cluster,"PRIVATE",&song_loaded,&decoded_motion,&motion_bank,motion_bytes,1,&deep));
    assert(sq_put_timed(&motion_bank,0,0,0,60,100,1,0)==1);
    assert(!mp_save(&v,deep_bank.cluster,song_loaded.row[0].name,&motion_bank,0,pattern_data,1,&unused));
    assert(!mf_write_end(&v));
    mf_entry original_pattern={.cluster=refs.cluster[0],.size=refs.size[0]};
    assert(!mf_open(&v,&f,&original_pattern)&&!mf_read_at(&f,0,pattern_data,original_pattern.size)&&mp_validate(pattern_data,original_pattern.size)==3);
    assert(!mf_open(&v,&f,&orig)&&!mf_read_at(&f,0,motion_bytes,orig.size)&&!sg_motion_decode(&song_loaded,&decoded_motion,&motion_bank,motion_bytes,orig.size));
    assert(sg_motion_get(&decoded_motion,&motion_bank,0,32)->velocity==17&&!memcmp(&song,&song_loaded,sizeof song));
    assert(!mf_open(&v,&f,&shallow)&&!mf_read_at(&f,0,motion_bytes,shallow.size)&&!sg_motion_decode(&song_loaded,&decoded_motion,&motion_bank,motion_bytes,shallow.size));
    assert(!sg_resolve(&v,pattern_root.cluster,&song_loaded,&cloned_refs)&&cloned_refs.cluster[0]==refs.cluster[0]);
    /* Missing or corrupt dependencies cannot publish a clone or create its bank. */
    assert(!mf_write_begin(&v,wr,sync_cb));make_file(bank_a.cluster,"BROKEN.MPT",32,11,&unused);
    assert(!sg_add(&song,"LIVE","BROKEN.MPT",1)&&!sg_resolve(&v,pattern_root.cluster,&song,&refs));
    assert(sg_duplicate(&v,songroot.cluster,pattern_root.cluster,"BAD",&song,&motion,&motion_bank,&refs,&dup,pattern_data,&unused,0,0)==SG_DUP_SOURCE);
    assert(!mf_write_end(&v)&&!mf_find_dir(&v,pattern_root.cluster,"BAD",&unused)&&!mf_find_file(&v,songroot.cluster,"BAD.MSG",&unused));
    puts("song duplicate shared/private, repeated and colliding references, independent motion, CRC and no-overwrite PASS");

    /* The unified MSG4 transaction copies source patterns and LIVE mappings
       together, including deduplication and source-bank name collisions. */
    static uint8_t store_data[4096],stage_data[4096],docwire[32768],matrix_index[128];
    sm_db store,staged;sm_db_init(&store,store_data,sizeof store_data);sm_db_init(&staged,stage_data,sizeof stage_data);
    sm_row matrix_row;sm_row_init(&matrix_row,23);sm_ref rr;
    const char *banks[]={"LIVE","STUDIO"},*names[]={"PAT00001","PAT00001"};
    for(unsigned t=0;t<2;t++){
        mf_entry dir,pat;char file[13];assert(!mp_name(names[t],file));
        assert(mf_find_dir(&v,pattern_root.cluster,banks[t],&dir)==1&&mf_find_file(&v,dir.cluster,file,&pat)==1);
        assert(!mf_open(&v,&f,&pat)&&!mf_read_at(&f,0,pattern_data,pat.size));
        assert(!sm_ref_from_pattern(&rr,banks[t],names[t],pattern_data,pat.size));
        /* Current fixture has several active lanes; each full pattern is a row. */
        sm_row_init(&matrix_row,23);assert(!sm_assign(&matrix_row,t+1,&rr,0)&&!sm_db_add(&store,&matrix_row));
    }
    assert(!sm_db_add(&store,&matrix_row)&&store.refs==2);
    sm_binding mapping={1,0,SM_TOGGLE,SM_CC,15,24,32};assert(!sm_db_learn(&store,&mapping,0));
    assert(!sm_db_resolve(&v,pattern_root.cluster,&store,matrix_index,sizeof matrix_index));
    sg_ref src_ref;unsigned id,source_lane;
    for(unsigned t=0;t<6;t++)if(sm_db_cell_id(&store,0,t,&id,&source_lane)==1){
        sm_ref classified;assert(!sm_db_ref(&store,id,&classified));
        assert(id==0&&(classified.mask&(1u<<source_lane))&&sm_db_index_ref(&store,matrix_index,sizeof matrix_index,id,&src_ref)==1);
    }
    mf_entry unified,unified_copy;
    assert(!mf_write_begin(&v,wr,sync_cb));
    assert(!sm_doc_save(&v,songroot.cluster,"UNIFIED",&store,&motion,&motion_bank,docwire,sizeof docwire,0,&unified));
    sm_db_init(&staged,docwire+SM_DOC_HEADER,sizeof stage_data); /* same in-place staging as firmware */
    assert(!sm_doc_duplicate(&v,songroot.cluster,pattern_root.cluster,"UMATRIX",&store,&motion,&motion_bank,1,&staged,docwire,sizeof docwire,pattern_data,&unified_copy,0,0));
    assert(sm_doc_duplicate(&v,songroot.cluster,pattern_root.cluster,"UMATRIX",&store,&motion,&motion_bank,1,&staged,docwire,sizeof docwire,pattern_data,&unused,0,0)==SG_DUP_EXISTS);
    assert(!mf_write_end(&v));
    sm_db_init(&staged,stage_data,sizeof stage_data);
    assert(!mf_open(&v,&f,&unified_copy)&&!mf_read_at(&f,0,docwire,unified_copy.size)&&
           !sm_doc_decode(&staged,&decoded_motion,&motion_bank,docwire,unified_copy.size));
    sm_ref first_ref,second_ref;assert(!sm_db_ref(&staged,0,&first_ref)&&!sm_db_ref(&staged,1,&second_ref));
    assert(!strcmp(first_ref.bank,"UMATRIX")&&!strcmp(second_ref.bank,"UMATRIX")&&strcmp(first_ref.name,second_ref.name));
    sm_binding learned;assert(sm_db_lookup(&staged,SM_CC,15,24,32,&learned)==1&&learned.row==1&&learned.action==SM_TOGGLE);
    assert(staged.rows==3&&staged.refs==2&&sg_motion_get(&decoded_motion,&motion_bank,0,32)->velocity==17);
    assert(!sm_db_resolve(&v,pattern_root.cluster,&staged,matrix_index,sizeof matrix_index));
    puts("unified MSG4 guarded FAT save, private pattern duplication and LIVE mappings PASS");

    identical_fats();
    puts("pattern banks: 24+ independent files, naming, paging, rename/delete, checked decode and SAVE AS copy PASS");
    /* A new write failure leaves the previous project readable and blocks writes. */
    fail_at=writes+8;memset(&log,0,sizeof log);
    assert(sp_save(&v,&cat,"PUNKY03",0,&w,tracks,wr,sync_cb,progress,&log)<0&&v.write_failed&&!log.complete);
    assert(!sp_load(&v,&fresh,"PUNKY01",&w,loaded,&active));
    assert(mf_write_begin(&v,wr,sync_cb)<0);
    free(image);puts("project SAVE/LOAD/SAVE AS, LFN, deduplication, mirrored FAT, conflict, CRC, progress and failure PASS");
    return 0;
}
