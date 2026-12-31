/* SPDX-License-Identifier: GPL-3.0-only */
#include "pitch.h"
#include "browser.h"
#include "midi.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { BLOCKS=70000,FAT=1,DATA=601,IMAGE=16000,OUT_RATE=44100 };
static uint8_t image[IMAGE][512];
static uint32_t next_cluster=2,reads,ticks_now;
static pv_memory memory;
static pv_player player;
static int rendering;
static uint64_t time_frac;
static uint32_t rendered_frames;
static void le(uint8_t *p,uint32_t n,unsigned size){while(size--){*p++=(uint8_t)n;n>>=8;}}
static uint8_t *cluster_data(uint32_t c){assert(c>=2&&DATA+c-2<IMAGE);return image[DATA+c-2];}
static void fat(uint32_t c,uint32_t n){le(image[FAT+c/128]+(c%128)*4,n,4);}
static uint32_t alloc(void){uint32_t c=next_cluster++;fat(c,0x0fffffff);return c;}
typedef struct{uint32_t first,c;unsigned i;} directory;
static directory new_dir(void){uint32_t c=alloc();return (directory){c,c,0};}
static uint8_t *slot(directory *d){
    if(d->i==16){uint32_t n=alloc();fat(d->c,n);d->c=n;d->i=0;}
    return cluster_data(d->c)+32*d->i++;
}
static void short_entry(directory *d,const char *alias,unsigned attr,uint32_t c,uint32_t bytes){
    uint8_t *e=slot(d);memcpy(e,alias,11);e[11]=(uint8_t)attr;le(e+20,c>>16,2);le(e+26,c,2);le(e+28,bytes,4);
}
static uint8_t checksum(const char *alias){
    uint8_t c=0;for(unsigned i=0;i<11;i++)c=(uint8_t)((c>>1)|(c<<7))+(uint8_t)alias[i];return c;
}
static void long_entry(directory *d,const char *name,const char *alias,unsigned attr,uint32_t c,uint32_t bytes,int corrupt){
    const unsigned pos[]={1,3,5,7,9,14,16,18,20,22,24,28,30};
    unsigned len=(unsigned)strlen(name),count=(len+12u)/13u;
    for(unsigned ord=count;ord;ord--){
        uint8_t *e=slot(d);memset(e,0xff,32);e[0]=(uint8_t)(ord|(ord==count?0x40:0));e[11]=0x0f;
        e[12]=0;e[13]=(uint8_t)(checksum(alias)+corrupt);le(e+26,0,2);
        for(unsigned k=0;k<13;k++){unsigned i=(ord-1)*13+k;le(e+pos[k],i<len?(uint8_t)name[i]:i==len?0:0xffff,2);}
    }
    short_entry(d,alias,attr,c,bytes);
}
static int16_t value(unsigned lane,unsigned note,uint32_t frame){
    return (int16_t)(-10000+(int)lane*500+(int)note*100+(int)(frame%101u)*50);
}
static uint32_t create_wav(unsigned lane,unsigned note,unsigned rate,uint32_t frames){
    uint32_t size=44+2u*frames,first=alloc(),c=first;
    uint8_t head[44]={0};memcpy(head,"RIFF",4);le(head+4,size-8,4);memcpy(head+8,"WAVEfmt ",8);
    le(head+16,16,4);le(head+20,1,2);le(head+22,1,2);le(head+24,rate,4);le(head+28,rate*2,4);le(head+32,2,2);le(head+34,16,2);
    memcpy(head+36,"data",4);le(head+40,2u*frames,4);
    for(uint32_t i=0;i<size;i++){
        if(i&&!(i%512)){uint32_t n=alloc();fat(c,n);c=n;}
        uint8_t b;if(i<44)b=head[i];else{uint32_t j=i-44;uint16_t x=(uint16_t)value(lane,note,j/2u);b=(uint8_t)(x>>(8u*(j&1u)));}
        cluster_data(c)[i%512]=b;
    }
    return first;
}
static void advance(uint32_t us){
    if(!rendering)return;
    time_frac+=(uint64_t)us*OUT_RATE;
    unsigned frames=(unsigned)(time_frac/1000000u);time_frac%=1000000u;
    while(frames){unsigned n=frames>128?128:frames;int16_t out[256];int32_t mix[128];uint32_t before=reads;
        pv_render(&player,out,mix,n);assert(before==reads);
        for(unsigned i=0;i<n;i++)assert(out[2*i]==out[2*i+1]);
        rendered_frames+=n;frames-=n;
    }
}
static int read_sector(void *ctx,uint32_t lba,uint8_t *out){
    (void)ctx;if(lba>=IMAGE)return -1;
    reads++;ticks_now+=920;advance(920);memcpy(out,image[lba],512);return 0;
}
static uint32_t ticks(void *ctx){(void)ctx;return ticks_now;}
static const unsigned rates[]={11025,22050,44100,11025,22050,44100};
static void build(void){
    uint8_t *b=image[0];le(b+11,512,2);b[13]=1;le(b+14,1,2);b[16]=1;
    le(b+32,BLOCKS,4);le(b+36,600,4);le(b+44,2,4);b[510]=0x55;b[511]=0xaa;
    directory root=new_dir(),streamer=new_dir(),instruments=new_dir();
    short_entry(&root,"STREAMER   ",16,streamer.first,0);
    long_entry(&streamer,"INSTRUMENTS","INSTRU~1   ",16,instruments.first,0,0);
    uint32_t single=create_wav(0,60,44100,4410);
    short_entry(&streamer,"SINGLE  WAV",32,single,44+8820);
    directory samples=new_dir(),drums=new_dir(),vocals=new_dir(),projects=new_dir();
    short_entry(&streamer,"SAMPLES    ",16,samples.first,0);
    short_entry(&streamer,"PROJECTS   ",16,projects.first,0);
    short_entry(&samples,"VOCALS     ",16,vocals.first,0);
    short_entry(&samples,"DRUMS      ",16,drums.first,0);
    unsigned order[]={9,4,2,8,1,0,7,5,3,6,10,11};
    for(unsigned i=0;i<12;i++){
        char name[12];snprintf(name,sizeof name,"HIT%02u   WAV",order[i]);
        uint32_t c=create_wav(0,60,44100,4410);
        short_entry(&drums,name,32,c,44+8820);
    }
    short_entry(&vocals,"OOH     WAV",32,single,44+8820);
    for(unsigned lane=0;lane<PV_TRACKS;lane++){
        directory instrument=new_dir();
        char alias[12]="BANK0      ";alias[4]=(char)('0'+lane);
        if(lane==0)short_entry(&instruments,"PIANO      ",16,instrument.first,0);
        else if(lane==1)long_entry(&instruments,"DOO WOP ENSEMBLE","DOOWOP~1   ",16,instrument.first,0,0);
        else short_entry(&instruments,alias,16,instrument.first,0);
        char wav[12];uint32_t frames=rates[lane]/5;
        /* Reverse directory order to prove note map does not rely on sorting. */
        for(unsigned i=60;i>0;i--){
            unsigned note=35+i;uint32_t c=create_wav(lane,note,rates[lane],frames);
            if(lane==0&&note==36)long_entry(&instrument,"quiet piano036.wav","QUIETP~1WAV",32,c,44+2*frames,0);
            else {snprintf(wav,sizeof wav,"NOTE%03u WAV",note);short_entry(&instrument,wav,32,c,44+2*frames);}
        }
    }
    /* Full 128-note banks with short samples exercise the maximum map size
       independently of the longer six 60-note banks. */
    for(unsigned lane=0;lane<6;lane++){
        directory instrument=new_dir();char alias[12]="FULL0      ";alias[4]=(char)('0'+lane);
        short_entry(&instruments,alias,16,instrument.first,0);
        for(unsigned note=0;note<128;note++){
            char wav[12];snprintf(wav,sizeof wav,"N%03u    WAV",note);
            uint32_t c=create_wav(lane,note,rates[lane],4);
            short_entry(&instrument,wav,32,c,52);
        }
    }
    directory duplicate=new_dir(),empty=new_dir(),invalid=new_dir();
    short_entry(&instruments,"DUP        ",16,duplicate.first,0);
    short_entry(&instruments,"EMPTY      ",16,empty.first,0);
    long_entry(&instruments,"PHONY","ALIAS      ",16,invalid.first,0,1);
    uint32_t c=create_wav(0,36,11025,2205);
    short_entry(&duplicate,"A036    WAV",32,c,4454);
    short_entry(&duplicate,"B036    WAV",32,c,4454);
    short_entry(&empty,"PREVIEW WAV",32,c,4454);
}
static void pool_check(void){
    uint8_t seen[PV_MAX_SECTORS]={0};unsigned n=0;
    for(unsigned i=0;i<player.free_count;i++){unsigned id=player.free_ids[i];assert(id<player.sector_count&&!seen[id]);seen[id]=1;n++;}
    for(unsigned i=0;i<player.capacity;i++)for(unsigned j=0;j<PV_BLOCKS;j++){
        unsigned id=player.voice[i].blocks[j];if(id==PV_NO_BLOCK)continue;
        assert(id<player.sector_count&&!seen[id]);seen[id]=1;n++;
    }
    assert(n==player.sector_count);
}
static void reset(void){rendering=0;memset(&player,0,sizeof player);time_frac=0;rendered_frames=0;}
static void until(uint32_t frames){
    rendering=1;while(rendered_frames<frames){int rc=pv_service(&player);assert(rc>=0);if(!rc)advance(500);}
    rendering=0;
}
int main(void){
    build();mf_volume v;assert(!mf_mount(&v,read_sector,ticks,0,BLOCKS));
    mf_entry e,bank[6],full[6],single;assert(mf_find_dir(&v,v.root,"streamer",&e)==1);uint32_t streamer=e.cluster;
    assert(mf_find_dir(&v,streamer,"INSTRUMENTS",&e)==1);uint32_t instruments=e.cluster;
    mf_dir d;assert(!mf_open_dir(&v,instruments,&d));
    for(unsigned i=0;i<6;i++)assert(mf_next_dir(&d,&bank[i])==1);
    for(unsigned i=0;i<6;i++)assert(mf_next_dir(&d,&full[i])==1);
    assert(!strcmp(bank[0].name,"PIANO")&&!strcmp(bank[1].name,"DOO WOP ENSEMBLE"));
    assert(mf_find_dir(&v,instruments,"PHONY",&e)==0&&mf_find_dir(&v,instruments,"ALIAS",&e)==1);
    assert(!mf_open_dir(&v,streamer,&d)&&mf_next_wav(&d,&single)==1);
    assert(pv_note_number("piano036.wav")==36&&pv_note_number("127.WAV")==127);
    assert(pv_note_number("x128.wav")==-1&&pv_note_number("piano.wav")==-1);
    assert(mf_find_dir(&v,instruments,"DUP",&e)==1);reset();
    assert(pv_prepare_multi(&player,0,&v,e.cluster,&memory,0)==-3);
    assert(mf_find_dir(&v,instruments,"EMPTY",&e)==1);reset();
    assert(pv_prepare_multi(&player,0,&v,e.cluster,&memory,0)==-4);
    reset();
    assert(!pv_prepare_multi(&player,0,&v,bank[0].cluster,&memory,0));
    assert(!pv_prepare_multi(&player,1,&v,bank[0].cluster,&memory,1)); /* shared bank */
    assert(player.multi_samples==60&&player.track[0].record==player.track[1].record);
    assert(!pv_cache_multi(&player));pv_arm(&player,&memory);pool_check();
    unsigned before=reads;pv_event(&player,PV_EVENT(PV_ON,0,36),1);
    assert(reads==before&&pv_active(&player)==1&&player.waits==0);
    assert(player.voice[0].source->note==36&&player.voice[0].step==16384);
    int16_t out[32];int32_t mix[16];pv_render(&player,out,mix,16);
    for(unsigned i=0;i<16;i++){
        int16_t want=(int16_t)(value(0,36,i/4u)+50*(i%4u)/4u);
        assert(out[2*i]==want&&out[2*i+1]==want);
    }
    pv_event(&player,PV_EVENT(PV_ON,0,35),1);assert(player.rejected==1);
    pv_event(&player,PV_EVENT(PV_ON,0,36),1);assert(pv_active(&player)==1&&player.voice[0].pos==0);
    until(OUT_RATE/10);assert(!player.track[0].underruns&&pv_active(&player)==1);
    pv_event(&player,PV_EVENT(PV_OFF,0,36),1);assert(!pv_active(&player));
    assert(!pv_service(&player));pool_check();
    /* Dense six-bank configuration: all 360 notes indexed, no per-bank
       artificial truncation. Expanded cache avoids prefill for these banks. */
    reset();
    for(unsigned i=0;i<6;i++)assert(!pv_prepare_multi(&player,i,&v,bank[i].cluster,&memory,0));
    assert(player.multi_samples==360);assert(!pv_cache_multi(&player));pv_arm(&player,&memory);
    assert(player.capacity==17&&player.sector_count>=256);pool_check();
    assert(player.arena_used>65536&&memory.records[player.track[5].record+59].attack_offset>65535);
    before=reads;pv_event(&player,PV_EVENT(PV_ON,0,95),1);assert(reads==before&&pv_active(&player)==6);
    assert(player.waits==0);
    pv_render(&player,out,mix,16); /* exact cached first frames without USB */
    assert(reads==before);
    for(unsigned i=0;i<16;i++){
        int32_t sum=0;
        for(unsigned lane=0;lane<6;lane++){
            uint32_t phase=i*(rates[lane]*65536u/OUT_RATE),at=phase>>16,frac=phase&65535u;
            /* Use the same signed interpolation convention as the renderer. */
            int32_t x=value(lane,95,at);
            x+=(value(lane,95,at+1u)-x)*(int32_t)(frac>>1)/32768;
            sum+=x;
        }
        assert(out[2*i]==sum/6&&out[2*i+1]==sum/6);
    }
    /* Even with no cached prefix, foreground prefill still preserves attacks. */
    pv_stop(&player);assert(!pv_service(&player));pool_check();
    for(unsigned i=0;i<6;i++)memory.records[player.track[i].record+59].cached=0;
    pv_event(&player,PV_EVENT(PV_ON,0,95),1);assert(player.waits==6);
    pv_render(&player,out,mix,16);
    for(unsigned i=0;i<32;i++)assert(!out[i]);
    for(unsigned i=0;i<6;i++)assert(!player.voice[i].pos);
    until(OUT_RATE/10);
    for(unsigned i=0;i<6;i++){
        assert(!player.track[i].underruns&&player.track[i].triggers==2);
        assert(player.voice[i].active==1&&player.voice[i].pos>0);
    }
    pv_event(&player,PV_EVENT(PV_PANIC,0,0),1);assert(!pv_active(&player));assert(!pv_service(&player));pool_check();
    printf("360-note six-bank cache: %u bytes used, %u streaming sectors, %u prefill starts\n",player.arena_used,player.sector_count,player.waits);
    reset();
    for(unsigned i=0;i<6;i++)assert(!pv_prepare_multi(&player,i,&v,full[i].cluster,&memory,0));
    assert(player.multi_samples==768);assert(!pv_cache_multi(&player));pv_arm(&player,&memory);
    pv_event(&player,PV_EVENT(PV_ON,0,0),0);pv_event(&player,PV_EVENT(PV_ON,0,127),0);
    assert(pv_active(&player)==12&&!player.rejected);
    until(OUT_RATE/100);assert(!pv_active(&player));
    for(unsigned i=0;i<6;i++)assert(!player.track[i].underruns);
    assert(!pv_service(&player));pool_check();
    reset();
    assert(!pv_prepare(&player,0,&v,&single,&memory,60,0));
    assert(!pv_prepare_multi(&player,1,&v,bank[2].cluster,&memory,0));
    assert(!pv_cache_multi(&player));pv_arm(&player,&memory);
    pv_event(&player,PV_EVENT(PV_ON,0,60),0);assert(pv_active(&player)==2);
    assert(player.voice[1].step==65536&&player.voice[1].source->note==60);
    until(OUT_RATE/20);assert(!player.track[0].underruns&&!player.track[1].underruns);
    pv_stop(&player);assert(!pv_service(&player));pool_check();
    /* Production browser: strict catalog, alphabetical windows and wrap,
       recall via exact folder/file identity, independent assignments. */
    st_catalog catalog;assert(st_mount(&v,&catalog)==1);
    assert(catalog.root==streamer&&catalog.category[ST_INSTRUMENTS]==instruments);
    st_list dirs,files;
    assert(!st_list_open(&v,&dirs,catalog.category[ST_SAMPLES],1));
    assert(!strcmp(st_selected(&dirs)->name,"DRUMS"));
    uint32_t drums=st_selected(&dirs)->cluster;
    assert(!st_list_move(&v,&dirs,-1)&&!strcmp(st_selected(&dirs)->name,"VOCALS"));
    assert(!st_list_move(&v,&dirs,1)&&st_selected(&dirs)->cluster==drums);
    assert(!st_list_open(&v,&files,drums,0));
    for(unsigned i=0;i<12;i++){
        char name[16];snprintf(name,sizeof name,"HIT%02u.WAV",i);
        assert(!strcmp(st_selected(&files)->name,name));
        assert(!st_list_move(&v,&files,1));
    }
    assert(!strcmp(st_selected(&files)->name,"HIT00.WAV"));
    assert(!st_list_move(&v,&files,-1)&&!strcmp(st_selected(&files)->name,"HIT11.WAV"));
    pv_map_ref mapped=st_reference(ST_SAMPLES,drums,st_selected(&files));
    assert(st_category(mapped)==ST_SAMPLES&&st_folder(mapped)==drums);
    assert(!st_list_move(&v,&files,-4)&&!strcmp(st_selected(&files)->name,"HIT07.WAV"));
    assert(st_list_find(&v,&files,mapped.cluster,mapped.size)==1&&!strcmp(st_selected(&files)->name,"HIT11.WAV"));
    static st_track t[PV_TRACKS];memset(t,0,sizeof t);
    t[0].mode=ST_MAP;t[0].enabled=1;t[0].map[36]=mapped;
    st_list bank_files;assert(!st_list_open(&v,&bank_files,bank[0].cluster,0));
    t[0].map[42]=st_reference(ST_INSTRUMENTS,bank[0].cluster,st_selected(&bank_files));
    /* Selecting adjacent MAP notes preserves the retained browser window and
       both existing and unassigned notes. Explicit assignment is separate. */
    t[0].note=36;before=reads;
    assert(st_map_status(&t[0],mapped)==ST_MAP_SELECTED);
    unsigned pick=files.selected;
    st_map_note(&t[0],1);assert(t[0].note==37&&st_map_status(&t[0],mapped)==ST_MAP_UNASSIGNED);
    st_map_note(&t[0],5);assert(t[0].note==42&&st_map_status(&t[0],mapped)==ST_MAP_OTHER);
    assert(st_ref_equal(t[0].map[36],mapped)&&t[0].map[37].cluster==0);
    assert(st_ref_equal(t[0].map[42],st_reference(ST_INSTRUMENTS,bank[0].cluster,st_selected(&bank_files))));
    st_map_note(&t[0],-999);assert(t[0].note==0);
    st_map_note(&t[0],999);assert(t[0].note==127);
    st_map_note(&t[0],-91);assert(t[0].note==36&&st_map_status(&t[0],mapped)==ST_MAP_SELECTED);
    assert(reads==before&&files.selected==pick&&!strcmp(st_selected(&files)->name,"HIT11.WAV"));
    t[1].mode=ST_CLASSIC;t[1].enabled=1;t[1].root=60;t[1].classic=st_reference(ST_SAMPLES,drums,st_selected(&files));
    t[2].mode=ST_MULTI;t[2].enabled=1;t[2].instrument=bank[0].cluster;
    reset();unsigned failed=0;
    assert(!st_prepare(&player,&v,&memory,t,&failed));pv_arm(&player,&memory);
    before=reads;pv_event_mask(&player,PV_EVENT(PV_ON,0,36),6u);assert(reads==before&&pv_active(&player)==3);
    assert(player.track[0].count==2&&player.track[2].count==60);
    for(unsigned i=0;i<player.capacity;i++)if(player.voice[i].active){
        pv_voice *a=&player.voice[i];
        if(a->track==0)assert(a->source->cluster==mapped.cluster&&a->step==65536);
        if(a->track==1)assert(a->step==16384);
        if(a->track==2)assert(a->source->note==36&&a->step==16384);
    }
    until(OUT_RATE/20);for(unsigned i=0;i<3;i++)assert(!player.track[i].underruns);
    pv_event_mask(&player,PV_EVENT(PV_OFF,0,36),6u);assert(pv_active(&player)==1&&pv_track_active(&player,0)==1);
    pv_event_mask(&player,PV_EVENT(PV_ON,0,42),6u);assert(pv_track_active(&player,0)==2);
    pv_stop(&player);assert(!pv_service(&player));pool_check();
    /* Local keyboard targets the selected lane, not its shared MIDI channel.
       Original-note release obeys per-mode gate; same pitched TRS voices
       remain independent even when both sources overlap. */
    before=reads;
    pv_event_mask(&player,PV_EVENT(PV_LOCAL_ON,0,36),6u);
    assert(reads==before&&pv_track_active(&player,0)==1&&!pv_track_active(&player,1)&&!pv_track_active(&player,2));
    pv_event_mask(&player,PV_EVENT(PV_LOCAL_OFF,0,36),6u);assert(pv_active(&player)==1); /* MAP one-shot */
    pv_event_mask(&player,PV_EVENT(PV_LOCAL_ON,1,60),6u);
    pv_event_mask(&player,PV_EVENT(PV_LOCAL_ON,2,36),6u);
    assert(pv_active(&player)==3&&pv_track_active(&player,1)==1&&pv_track_active(&player,2)==1);
    pv_event_mask(&player,PV_EVENT(PV_ON,0,36),6u);assert(pv_active(&player)==6);
    pv_event_mask(&player,PV_EVENT(PV_LOCAL_OFF,2,36),6u);
    assert(pv_track_active(&player,2)==1&&pv_active(&player)==5);
    pv_event_mask(&player,PV_EVENT(PV_OFF,0,36),6u);assert(pv_active(&player)==3);
    pv_event_mask(&player,PV_EVENT(PV_LOCAL_OFF,1,60),6u);assert(pv_active(&player)==2);
    pv_event_mask(&player,PV_EVENT(PV_PANIC,0,0),6u);assert(pv_active(&player)==1); /* external only */
    pv_stop(&player);assert(!pv_service(&player));pool_check();
    puts("Selected-track keyboard: MAP/CLASSIC/MULTI, one-shot/gate, simultaneous TRS isolation PASS");
    /* Pad controller bytes -> running-status MIDI parser -> independent
       track channel routing -> prepared source -> actual stereo bus. */
    t[0].channel=9;t[1].channel=0;t[2].channel=9;
    t[2].enabled=0;reset();assert(!st_prepare(&player,&v,&memory,t,&failed));pv_arm(&player,&memory);
    stream_midi parser={0};unsigned event;
    const uint8_t pad[]={0x99,36,0xf8,100,42,100};
    for(unsigned i=0;i<sizeof pad;i++)if((event=midi_pitched_byte(&parser,pad[i])))pv_event_mask(&player,event,6u);
    assert(pv_track_active(&player,0)==2&&!pv_track_active(&player,1)&&!pv_track_active(&player,2));
    for(unsigned i=0;i<20;i++)assert(pv_service(&player)>=0);
    int32_t stereo[128];pv_output output={0};
    assert(!pv_render_stereo(&player,stereo,64,&output,PV_LIMIT_OFF,0,0,128));
    unsigned nonzero=0;for(unsigned i=0;i<128;i++)nonzero+=stereo[i]!=0;assert(nonzero);
    pv_stop_track(&player,0);assert(!pv_active(&player));assert(!pv_service(&player));
    player.track[0].channel=2;
    /* Old channel ignored, new channel accepted without touching cache. */
    assert(!midi_pitched_byte(&parser,0x99)&&!midi_pitched_byte(&parser,36));
    pv_event_mask(&player,midi_pitched_byte(&parser,127),6u);assert(!pv_active(&player));
    assert(!midi_pitched_byte(&parser,0x92)&&!midi_pitched_byte(&parser,36));
    pv_event_mask(&player,midi_pitched_byte(&parser,127),6u);assert(pv_track_active(&player,0)==1);
    player.mask&=~1u;pv_stop_track(&player,0);assert(!pv_active(&player));
    pv_event_mask(&player,PV_EVENT(PV_ON,2,36),6u);assert(!pv_active(&player));
    player.mask|=1u;pv_event_mask(&player,PV_EVENT(PV_ON,2,36),6u);assert(pv_track_active(&player,0)==1);
    pv_stop(&player);assert(!pv_service(&player));pool_check();
    /* MAP parameters are live without touching FAT or re-preparing attacks. */
    player.mask=1u;
    t[0].notes[36]=(pv_note_params){50,10,-100,12,3}; /* group 1, gate */
    t[0].notes[42]=(pv_note_params){0,0,100,0,2}; /* group 1, shot */
    before=reads;
    pv_event_mask(&player,PV_EVENT(PV_LOCAL_ON,0,36),0);
    assert(pv_active(&player)==1&&reads==before);
    for(unsigned i=0;i<player.capacity;i++)if(player.voice[i].active){
        assert(player.voice[i].step==131072u&&player.voice[i].delay==441u);
    }
    pv_event_mask(&player,PV_EVENT(PV_LOCAL_ON,0,37),0);assert(pv_active(&player)==1);
    pv_event_mask(&player,PV_EVENT(PV_ON,2,42),0);assert(pv_active(&player)==1);
    pv_event_mask(&player,PV_EVENT(PV_OFF,2,42),0);assert(pv_active(&player)==1);
    pv_event_mask(&player,PV_EVENT(PV_LOCAL_ON,0,36),0);assert(pv_active(&player)==1);
    /* Gate is latched even if the setting changes before release. */
    t[0].notes[36].flags=0;
    pv_event_mask(&player,PV_EVENT(PV_LOCAL_OFF,0,36),0);assert(!pv_active(&player));
    t[0].notes[36]=(pv_note_params){50,0,-100,0,0};
    t[0].notes[42].flags=4; /* independent group */
    pv_event_mask(&player,PV_EVENT(PV_LOCAL_ON,0,36),0);
    pv_event_mask(&player,PV_EVENT(PV_ON,2,42),0);assert(pv_active(&player)==2);
    pv_stop_track(&player,0);assert(!pv_service(&player));
    pv_event_mask(&player,PV_EVENT(PV_LOCAL_ON,0,36),0);
    assert(!pv_render_stereo(&player,stereo,4,&output,PV_LIMIT_OFF,0,0,128));
    assert(stereo[0]==(value(0,60,0)/2)*128&&stereo[1]==0);
    t[0].notes[36].attenuation=100;
    assert(!pv_render_stereo(&player,stereo,4,&output,PV_LIMIT_OFF,0,0,128));
    for(unsigned i=0;i<8;i++)assert(!stereo[i]);
    t[0].notes[36].attenuation=0;
    fx_state fx={0};fx_eq eq={0};player.track[0].fx.drive=60;
    /* Insert FX preserves per-note stereo placement. */
    assert(!pv_render_fx(&player,stereo,4,&output,&fx,&eq,PV_LIMIT_OFF,0,0,128));
    assert(stereo[0]!=0&&stereo[1]==0);
    pv_stop(&player);assert(!pv_service(&player));pool_check();
    puts("MAP live level/pan, pitch, delay, gate, cross-input choke groups and FX PASS");
    puts("STREAMER TRS MIDI byte parser, channel 10 MAP routing, stereo output and live channel/enable PASS");
    puts("STREAMER alphabetical browser/wrap/recall, MAP+CLASSIC+MULTI and per-track gate PASS");
    puts("STREAM nested FAT, LFN, exact multisample mapping, mixed modes, dense caches PASS");
}
