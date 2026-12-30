/* SPDX-License-Identifier: GPL-3.0-only */
#include <stdint.h>
#include <string.h>
#include "fm1_time.h"
#include "fm1_sys.h"
#include "fm1_irq.h"
#include "fm1_guard.h"
#include "fm1_audio.h"
#include "fm1_timer.h"
#include "fm1_usb.h"
#include "fm1_lcd_hw.h"
#include "lcd.c"
#include "text.h"
#include "keys.h"
#include "encoder.h"
#include "fm1_adc.h"
#include "master.h"
#include "pitch.h"
#include "browser.h"
#include "project.h"
#include "midi.h"
#include "fm1_uart.h"

#define HALF_FRAMES 128u
#define HALF_WORDS (HALF_FRAMES*2u)
#define OUTPUT_RATE 44100u /* nominal; physical DAC ~44117.65 Hz (24 MHz / 544) */
#define TICKS_MS (FM1_TICKS_PER_US*1000u)
#define PLAY KEY_PLAY
#define PREV KEY_PREV
#define NEXT KEY_NEXT
#define BOTH (PREV|NEXT)
#define WHITE 0xffffu
#define BLUE 0x5e9fu
#define GREEN 0x07e0u
#define RED 0xf800u
#define BG 0x2124u
enum {HOME,SEL,ENV,SAVE,GLO};
static mf_volume vol;
static st_catalog catalog;
static st_track tracks[PV_TRACKS];
_Static_assert(sizeof(st_track)*PV_TRACKS<=3u*PV_PAGE,"assignment budget");
_Static_assert(sizeof(pv_memory)==15u*PV_PAGE,"audio arena budget");
static st_list folders,files;
static pv_player player;
static union {pv_memory audio;sp_work project;} arena __attribute__((aligned(4)));
#define memory arena.audio
_Static_assert(sizeof(sp_work)<=sizeof(pv_memory),"project workspace must reuse idle audio RAM");
static int32_t abuf[2u*HALF_WORDS] __attribute__((aligned(4)));
static pv_output output_state;
static volatile unsigned mix_gain=PV_LIMIT_OFF,audio_mono,speaker_eq;
/* 0 stopped, 1 performance, 2 audition. */
static volatile uint32_t render_gate,gain,audio_late,audio_max_ticks,audio_clipped;
#define MIDI_RING 128u
#define MIDI_QUEUE 64u
static volatile uint8_t uart_ring[MIDI_RING] __attribute__((aligned(16)));
static uint32_t uart_rd;
static stream_midi midi_parser;
static uint16_t midi_events[MIDI_QUEUE];
static volatile uint32_t midi_wr,midi_rd,midi_drops;
static uint32_t midi_seen_drops;
static volatile unsigned gate_mask;
static uint32_t last_half=2;
static unsigned mounted,active_slot,playing,buffering,screen,env_page,category,preview;
static volatile unsigned panel_raw,panel_page_led=LED_BIT(LED_HOME);
static stream_encoder knob_encoder[6];
static unsigned home_page,glo_page,hold_setting=1,knob_speed=1,led_setting=1;
static unsigned calibration,cal_index,about;
static uint32_t hold_at;
static unsigned hold_armed;
static int8_t knob_direction[6]={1,1,1,1,1,1},cal_direction[6];
static uint32_t knob_last[6];
static stream_master master;
static uint32_t master_at;
static volatile int32_t knob_steps[6];
static unsigned knobs_were_scanned;
static unsigned dirty=1,pending_stop,play_events,button_events;
static unsigned raw_prev,stable;
static uint32_t scan_at,stop_at,screen_at,media_at;
static unsigned save_op,save_char,save_confirm,save_done;
static char project_name[9],new_name[9]="PROJECT1";
static const char *status="CONNECT FAT32 USB";
static volatile uint32_t boot_pending __attribute__((section(".noinit")));
#define BOOT_PENDING 0x5354524du
static void master_refresh(unsigned immediate){
    uint32_t now=fm1_ticks();
    if(!immediate&&now-master_at<20u*TICKS_MS)return;
    master_at=now;
    /* Foreground only, after USB refill. First valid read starts muted-safe. */
    gain=stream_master_sample(&master,fm1_adc_read(FM1_ADC_MASTER),immediate);
}
static void close_gate(void){
    render_gate=0;
    __asm__ volatile("" ::: "memory");
    pv_stop(&player);
}
static void midi_poll(void){
    uint32_t n=fm1_uart1_rx_take();
    if(n>MIDI_RING){
        uart_rd=(uart_rd+n)&(MIDI_RING-1u);
        memset(&midi_parser,0,sizeof midi_parser);
        midi_drops+=n;return;
    }
    while(n--){
        unsigned e=midi_pitched_byte(&midi_parser,uart_ring[uart_rd]);
        uart_rd=(uart_rd+1u)&(MIDI_RING-1u);
        if(e&&render_gate==1u){
            uint32_t w=midi_wr;
            if(w-midi_rd>=MIDI_QUEUE)midi_drops++;
            else{
                midi_events[w&(MIDI_QUEUE-1u)]=(uint16_t)e;
                __asm__ volatile("" ::: "memory");midi_wr=w+1u;
            }
        }
    }
}
static void midi_dispatch(unsigned gated){
    uint32_t w=midi_wr,r=midi_rd;
    if(midi_seen_drops!=midi_drops){
        midi_seen_drops=midi_drops;midi_rd=w;
        if(gated)pv_stop(&player);
        return;
    }
    __asm__ volatile("" ::: "memory");
    while(r!=w){
        unsigned e=midi_events[r&(MIDI_QUEUE-1u)];
        if(gated)pv_event_mask(&player,e,gate_mask);
        r++;
    }
    __asm__ volatile("" ::: "memory");midi_rd=r;
}
static unsigned active_count(void){
    return pv_active(&player);
}
extern void isr_alnk0(void);
void fm1_alnk0_irq(void){
    uint8_t p=fm1_audio_pending();
    fm1_audio_ack_aux(p);
    if(!(p&FM1_AUDIO_HALF))return;
    uint32_t t=fm1_ticks(),half=fm1_audio_free_half();
    fm1_audio_ack_half();
    if(half==last_half)audio_late++;
    last_half=half;
    uint32_t gated=render_gate;
    __asm__ volatile("" ::: "memory");
    midi_dispatch(gated==1u);
    /* Wide accumulation preserves fixed per-voice levels in SUM mode.
       Master gain precedes the final signed 24-bit clamp. */
    audio_clipped+=pv_render_stereo(gated?&player:0,abuf+half*HALF_WORDS,HALF_FRAMES,
                                  &output_state,mix_gain,audio_mono,speaker_eq,gain);
    uint32_t elapsed=fm1_ticks()-t;
    if(elapsed>audio_max_ticks)audio_max_ticks=elapsed;
    if(fm1_audio_free_half()!=half)audio_late++;
}
/* TIMER5 alone owns the panel shift register after startup. Its priority
 * is below ALNK0; MIDI UART polling only publishes events. No USB/LCD. */
extern void isr_timer5(void);
void fm1_panel_irq(void){
    fm1_timer5_ack();midi_poll();
    unsigned enc,k[5],scan_knobs=!render_gate;
    panel_raw=keys_scan(&enc,k,scan_knobs,panel_page_led|(render_gate?LED_BIT(LED_PLAY):0));
    if(scan_knobs){
        for(unsigned i=0;i<6;i++){
            int32_t n=knob_steps[i]+stream_encoder_sample(&knob_encoder[i],i==5?enc:k[i]);
            knob_steps[i]=n>127?127:n< -127?-127:n;
        }
    }else if(knobs_were_scanned){
        for(unsigned i=0;i<6;i++){knob_encoder[i].ready=0;knob_steps[i]=0;}
    }
    knobs_were_scanned=scan_knobs;

}
static void key_service(void){
    uint32_t now=fm1_ticks();if(now-scan_at<5u*TICKS_MS)return;scan_at=now;
    unsigned raw=panel_raw;
    if(raw==raw_prev&&raw!=stable){
        unsigned press=raw&~stable;stable=raw;
        if(press&PLAY){
            if(screen==HOME&&calibration){if(calibration==1){hold_at=now;hold_armed=1;}}
            else if((playing||buffering)&&!pending_stop){pending_stop=1;stop_at=now;close_gate();}
            else if(!playing&&!buffering)play_events=1;
        }
        if(!playing&&!buffering)button_events|=press&~PLAY;
    }
    if(hold_armed){
        if(!(raw&PLAY)||screen!=HOME||calibration!=1)hold_armed=0;
        else if(now-hold_at>=(300u+100u*hold_setting)*TICKS_MS){
            calibration=2;cal_index=0;hold_armed=0;dirty=1;
            uint32_t ie=fm1_icfg();fm1_irq_off();for(unsigned i=0;i<6;i++)knob_steps[i]=0;fm1_icfg_set(ie);fm1_irq_on();
        }
    }
    raw_prev=raw;
}
static int usb_cancel_requested(void){
    if(playing||buffering)key_service();
    return pending_stop&&fm1_ticks()-stop_at>=100u*TICKS_MS;
}
static void probe_status(const char *s){textline(226,s,WHITE,1);}
#include "usb.h"
static uint32_t ticks_cb(void *ctx){(void)ctx;return fm1_ticks();}
static int read_sector(void *ctx,uint32_t lba,uint8_t *dst){
    (void)ctx;
    if(us_read(lba)||sie_fault)return -1;
    memcpy(dst,us_sec,512);
    return 0;
}
static int write_sector(void *ctx,uint32_t lba,uint8_t *src){(void)ctx;return us_write(lba,src)||sie_fault?-1:0;}
static int sync_usb(void *ctx){(void)ctx;return us_sync()||sie_fault?-1:0;}
static void reset_tracks(void){
    memset(tracks,0,sizeof tracks);
    for(unsigned i=0;i<PV_TRACKS;i++){tracks[i].root=60;tracks[i].note=36;tracks[i].enabled=1;tracks[i].gate=1;}
}
static void disconnect(const char *why){
    close_gate();playing=buffering=pending_stop=mounted=preview=0;player.mask=0;
    memset(&catalog,0,sizeof catalog);memset(&folders,0,sizeof folders);memset(&files,0,sizeof files);
    reset_tracks();project_name[0]=0;save_confirm=0;if(save_done){save_done=0;ui_clear(186,54);}fm1_usb_host_off();status=why;dirty=1;
}
static void mount_usb(void){
    disconnect("MOUNTING USB");sie_fault=0;probe_status(status);
    if(us_mount()||sie_fault){disconnect(us_err?us_err:"USB ERROR");return;}
    if(mf_mount(&vol,read_sector,ticks_cb,0,us_blocks)){disconnect("FAT32 REQUIRED");return;}
    int rc=st_mount(&vol,&catalog);
    if(rc!=1){disconnect(rc<0?"DIRECTORY ERROR":"STREAMER FOLDER REQUIRED");return;}
    mounted=1;status="READY";dirty=1;
}
static unsigned clamped(unsigned value,int delta,unsigned max){
    int n=(int)value+delta;return n<0?0u:(unsigned)n>max?max:(unsigned)n;
}
static const char *cat_name(unsigned c){return c==1?"INSTRUMENTS":c==2?"SAMPLES":c==3?"PROJECTS":c==4?"PRJ INSTRUMENTS":c==5?"PRJ SAMPLES":"OFF";}
static const char *mode_name(unsigned m){return m==ST_MAP?"MAP":m==ST_CLASSIC?"CLASSIC":"MULTI";}
static int open_files(void){
    const mf_entry *f=st_selected(&folders);
    return st_list_open(&vol,&files,f?f->cluster:0,0);
}
static int open_category(unsigned c){
    category=c;
    return st_list_open(&vol,&folders,catalog.category[c],1)||open_files()?-1:0;
}
static pv_map_ref *current_ref(void){
    st_track *t=&tracks[active_slot];
    return t->mode==ST_MAP?&t->map[t->note]:&t->classic;
}
static int recall_env(void){
    st_track *t=&tracks[active_slot];
    if(t->mode==ST_MULTI){
        if(open_category(ST_INSTRUMENTS))return -1;
        if(t->instrument){
            int rc=st_list_find(&vol,&folders,t->instrument,0);if(rc<0)return -1;
            if(!rc&&catalog.category[ST_PROJECT_INST]){
                if(open_category(ST_PROJECT_INST))return -1;
                rc=st_list_find(&vol,&folders,t->instrument,0);if(rc<0)return -1;
            }
            if(!rc){t->instrument=0;status="INSTRUMENT MISSING";}
            if(open_files())return -1;
        }else{
            const mf_entry *f=st_selected(&folders);t->instrument=f?f->cluster:0;
        }
        return 0;
    }
    pv_map_ref *r=current_ref();
    if(!r->cluster)return open_category(ST_OFF);
    unsigned c=st_category(*r);
    if((c!=1&&c!=2&&c!=4&&c!=5)||open_category(c))return -1;
    int rc=st_list_find(&vol,&folders,st_folder(*r),0);
    if(rc<0)return -1;
    if(!rc){*r=(pv_map_ref){0};status="ASSIGNMENT MISSING";return open_category(ST_OFF);}
    if(open_files())return -1;
    rc=st_list_find(&vol,&files,r->cluster,r->size);
    if(rc<0)return -1;
    if(!rc){*r=(pv_map_ref){0};status="ASSIGNMENT MISSING";return open_category(ST_OFF);}
    return 0;
}
static void save_assignment(void){
    st_track *t=&tracks[active_slot];const mf_entry *folder=st_selected(&folders),*file=st_selected(&files);
    if(t->mode==ST_MULTI)t->instrument=folder?folder->cluster:0;
    else *current_ref()=st_reference(category,folder?folder->cluster:0,file);
}
static void dismiss_save_result(void){
    if(save_done){save_done=0;ui_clear(186,54);dirty=1;}
}
static int enter_screen(unsigned s){
    dismiss_save_result();screen=s;calibration=about=hold_armed=0;
    panel_page_led=LED_BIT(s==HOME?LED_HOME:s==SEL?LED_SEL:s==ENV?LED_ENV:s==GLO?LED_GLO:LED_SAVE);dirty=1;
    if(s==HOME||s==GLO)return 0;
    if(!mounted)mount_usb();
    if(!mounted)return 0;
    if(screen==SEL){unsigned c=1;while(c<3&&!catalog.category[c])c++;return open_category(c);}
    if(screen==ENV){env_page=0;return recall_env();}
    if(screen==SAVE){
        save_op=project_name[0]?1:0;save_char=save_confirm=0;
        return st_list_open(&vol,&folders,catalog.category[ST_PROJECTS],1);
    }
    return 0;
}
static unsigned cycle_category(unsigned c,int delta,unsigned is_sel,unsigned multi){
    unsigned allowed[6],n=0,at=0;
    for(unsigned i=0;i<6;i++){
        if(multi&&(i!=1&&i!=4))continue;
        if(!multi&&((is_sel&&!i)||(!is_sel&&i==3)))continue;
        if(i>=4&&!catalog.category[i])continue;
        if(i==c)at=n;
        allowed[n++]=i;
    }
    return n?allowed[clamped(at,delta,n-1)]:c;
}
static int save_knobs(const int32_t k[5]){
    if(k[0]){
        unsigned next=clamped(save_op,k[0],2);
        if(next!=save_op){dismiss_save_result();save_op=next;save_confirm=0;dirty=1;}
    }
    if(save_op==0&&k[3]){if(st_list_move(&vol,&folders,k[3]))return -1;save_confirm=0;dirty=1;}
    if(save_op==2){
        static const char chars[]="ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_- ";
        if(k[1]){save_char=clamped(save_char,k[1],7);save_confirm=0;dirty=1;}
        if(k[2]){
            char padded[9];unsigned j=0;while(j<8&&new_name[j]){padded[j]=new_name[j];j++;}
            while(j<8)padded[j++]=' ';
            padded[8]=0;
            unsigned at=0;while(at<38&&chars[at]!=padded[save_char])at++;
            if(at>=38)at=38;
            int next=(int)at+k[2];while(next<0)next+=39;next%=39;
            padded[save_char]=chars[next];unsigned end=8;while(end&&padded[end-1]==' ')end--;padded[end]=0;
            memcpy(new_name,padded,9);save_confirm=0;dirty=1;
        }
    }
    return 0;
}
static void home_knobs(const int32_t k[6]){
    if(about){if(k[3]<0||k[5]){about=0;dirty=1;}return;}
    if(calibration==1){
        if(k[3]<0||k[5]){calibration=hold_armed=0;dirty=1;}return;
    }
    if(k[5]){home_page^=1u;dirty=1;}
    if(!home_page){
        if(k[0]){hold_setting=clamped(hold_setting,k[0],3);dirty=1;}
        if(k[1]){knob_speed=k[1]>0;dirty=1;}
        if(k[2]){led_setting=clamped(led_setting,k[2],2);led_dim_us=led_setting*3u;dirty=1;}
        if(k[3]>0){calibration=1;dirty=1;}
    }else{
        if(k[0]){audio_mono=k[0]>0;dirty=1;}
        if(k[1]){speaker_eq=clamped(speaker_eq,k[1],2);dirty=1;}
        if(k[2]){mix_gain=clamped(mix_gain,k[2],2);dirty=1;}
        if(k[3]>0){about=1;dirty=1;}
    }
}
static void glo_knobs(const int32_t k[6]){
    if(k[5]){glo_page^=1u;dirty=1;}
    if(k[4]){active_slot=clamped(active_slot,k[4],PV_TRACKS-1);dirty=1;}
    if(!glo_page)return;
    st_track *t=&tracks[active_slot];
    if(k[0]){t->attenuation=(uint8_t)clamped(t->attenuation,-k[0],100);dirty=1;}
    if(k[1]){t->pan=(int8_t)((int)clamped((unsigned)(t->pan+100),k[1],200)-100);dirty=1;}
    if(k[2]){t->transpose=(int8_t)((int)clamped((unsigned)(t->transpose+PV_TRANSPOSE_MAX),k[2],2*PV_TRANSPOSE_MAX)-PV_TRANSPOSE_MAX);dirty=1;}
    if(k[3]){t->delay_ms=(uint8_t)clamped(t->delay_ms,k[3],PV_OFFSET_MAX);dirty=1;}
}
static int knob_service(void){
    if(playing||buffering)return 0;
    int32_t k[6];uint32_t ie=fm1_icfg();fm1_irq_off();
    for(unsigned i=0;i<6;i++){k[i]=knob_steps[i];knob_steps[i]=0;}
    fm1_icfg_set(ie);fm1_irq_on();
    if(calibration==2){
        if(k[cal_index]){
            cal_direction[cal_index]=k[cal_index]>0?1:-1;
            if(++cal_index==6){memcpy(knob_direction,cal_direction,6);calibration=0;status="ENCODERS CALIBRATED";}
            dirty=1;
        }
        return 0;
    }
    uint32_t now=fm1_ticks();
    for(unsigned i=0;i<6;i++)if(k[i]){
        k[i]*=knob_direction[i];
        /* Accelerate continuous values only, never page/action selectors. */
        unsigned continuous=(screen==GLO&&glo_page&&(i==0||i==1||i==3))||
            (screen==ENV&&env_page&&i==0&&tracks[active_slot].mode!=ST_MULTI);
        if(knob_speed&&continuous&&knob_last[i]&&now-knob_last[i]<70u*TICKS_MS)k[i]*=4;
        knob_last[i]=now;
    }
    if(screen==HOME){home_knobs(k);return 0;}
    if(screen==GLO){glo_knobs(k);return 0;}
    if(!mounted)return 0;
    if(screen==SAVE)return save_knobs(k);
    if(k[4]&&screen!=SEL){active_slot=clamped(active_slot,k[4],PV_TRACKS-1);dirty=1;if(screen==ENV&&recall_env())return -1;}
    st_track *t=&tracks[active_slot];
    if(screen==ENV&&!env_page){
        if(k[0]){unsigned m=clamped(t->mode,k[0],2);if(m!=t->mode){t->mode=(uint8_t)m;if(recall_env())return -1;}dirty=1;}
        if(k[1]){t->channel=(uint8_t)clamped(t->channel,k[1],15);dirty=1;}
        if(k[2]){t->enabled=k[2]>0;dirty=1;}
        if(k[3]&&t->mode!=ST_MAP){t->gate=k[3]>0;dirty=1;}
        return 0;
    }
    if(screen==ENV&&k[0]&&t->mode!=ST_MULTI){
        if(t->mode==ST_MAP){t->note=(uint8_t)clamped(t->note,k[0],127);if(recall_env())return -1;}
        else t->root=(uint8_t)clamped(t->root,k[0],127);
        dirty=1;
    }
    if(k[1]){
        unsigned c=cycle_category(category,k[1],screen==SEL,screen==ENV&&t->mode==ST_MULTI);
        if(c!=category){if(open_category(c))return -1;if(screen==ENV)save_assignment();
        dirty=1;}
    }
    if(k[2]&&category){
        if(st_list_move(&vol,&folders,k[2])||open_files())return -1;
        if(screen==ENV)save_assignment();
        dirty=1;
    }
    if(k[3]&&category){
        if(st_list_move(&vol,&files,k[3]))return -1;
        if(screen==ENV&&t->mode!=ST_MULTI)save_assignment();
        dirty=1;
    }
    return 0;
}
static void prepare_failed(unsigned lane,int rc){
    buffering=0;
    if(vol.errors||sie_fault){disconnect(pending_stop?"STOPPED - REMOUNT USB":"USB READ ERROR");return;}
    if(screen==HOME||screen==GLO)active_slot=lane;
    status=pending_stop?"STOPPED":rc==-2?"INSTRUMENT RAM LIMIT":rc==-3?"DUPLICATE MIDI NOTE":rc==-4?"NO ASSIGNED WAVS":"INVALID WAV OR FOLDER";
    pending_stop=0;dirty=1;
}
/* Draw just the bottom region; leave the project name and menu untouched.
   Percent text is centered above a fixed, visibly bordered 224px bar. */
static void project_progress(void *ctx,unsigned phase,unsigned percent){
    static unsigned last_phase=UINT32_MAX,last_percent=UINT32_MAX;
    if(ctx){last_phase=last_percent=UINT32_MAX;}
    if(phase==SP_SCANNING||last_phase==UINT32_MAX){
        ui_clear(186,54);
        lcd_fill(8,214,224,1,WHITE);lcd_fill(8,231,224,1,WHITE);
        lcd_fill(8,214,1,18,WHITE);lcd_fill(231,214,1,18,WHITE);lcd_sync();
        last_percent=UINT32_MAX;
    }
    if(last_phase!=phase||phase==SP_SCANNING){
        textline(189,phase==SP_SCANNING?"          SCANNING SAMPLES":phase==SP_COPYING?"          SAVING SAMPLES":phase==SP_FINALIZING?"          FINALIZING PROJECT":"          PROJECT SAVED",WHITE,1);
        last_phase=phase;
    }
    if(last_percent!=percent){
        char s[40]={0};unsigned n=0;char digits[3];
        unsigned x=percent;do{digits[n++]=(char)('0'+x%10u);x/=10u;}while(x&&n<3);
        unsigned at=(40u-n-1u)/2u;for(unsigned i=0;i<at;i++)s[i]=' ';
        while(n)s[at++]=digits[--n];
        s[at++]='%';s[at]=0;
        textline(202,s,WHITE,1);
        unsigned fill=222u*percent/100u;
        if(last_percent==UINT32_MAX)lcd_fill(9,215,222,16,BG);
        unsigned before=last_percent==UINT32_MAX?0:222u*last_percent/100u;
        if(fill>before)lcd_fill(9+before,215,fill-before,16,GREEN);
        lcd_sync();last_percent=percent;
    }
    fm1_wdt_feed();
}
static void project_action(void){
    dismiss_save_result();
    if(!mounted){mount_usb();if(mounted)enter_screen(SAVE);return;}
    char name[9];memset(name,0,sizeof name);
    if(save_op==0){
        const mf_entry *e=st_selected(&folders);
        if(!e||!sp_name_ok(e->name)){status="SELECT A PROJECT";dirty=1;return;}
        memcpy(name,e->name,9);
    }else if(save_op==1){
        if(!project_name[0]){status="USE SAVE AS FIRST";dirty=1;return;}memcpy(name,project_name,9);
    }else{
        if(!sp_name_ok(new_name)){status="INVALID NAME";dirty=1;return;}memcpy(name,new_name,9);
    }
    if(!save_confirm){save_confirm=1;status=save_op==0?"PLAY AGAIN TO LOAD":"PLAY AGAIN TO SAVE";dirty=1;return;}
    save_confirm=0;close_gate();memset(&player,0,sizeof player);
    status=save_op==0?"LOADING PROJECT":"SAVING PROJECT";probe_status(status);
    vol.errors=0;
    int rc=save_op==0?sp_load(&vol,&catalog,name,&arena.project,tracks,&catalog):
        sp_save(&vol,&catalog,name,save_op==1,&arena.project,tracks,write_sector,sync_usb,project_progress,0);
    if(save_op!=0){ui_clear(186,54);}
    if(!rc){
        memcpy(project_name,name,9);
        status=save_op==0?"PROJECT LOADED":"PROJECT SAVED";
        save_done=save_op!=0;save_op=1;
    }else status=vol.write_failed?"USB WRITE ERROR - REPAIR ON PC":rc==-2?"NAME/FILE CONFLICT - SAVE AS":"PROJECT FAILED";
    /* No retries after failed media writes; retain in-RAM state. */
    if(vol.write_failed||sie_fault){save_done=0;status="USB ERROR - CHECK STICK ON PC";}
    if(!vol.write_failed&&!sie_fault&&st_list_open(&vol,&folders,catalog.category[ST_PROJECTS],1)){save_done=0;status="PROJECT LIST ERROR";}
    play_events=button_events=0;
    uint32_t ie=fm1_icfg();fm1_irq_off();for(unsigned i=0;i<6;i++)knob_steps[i]=0;fm1_icfg_set(ie);fm1_irq_on();
    dirty=1;
}
static void begin_play(void){
    if(!mounted){mount_usb();if(mounted&&screen!=HOME&&screen!=GLO&&enter_screen(screen))disconnect("DIRECTORY ERROR");return;}
    if(screen==SAVE){project_action();return;}
    unsigned audition=screen==SEL||screen==ENV;const mf_entry *e=st_selected(&files);
    if(audition&&(!e||(screen==ENV&&!env_page))){status="SELECT A WAV FIRST";dirty=1;return;}
    close_gate();buffering=1;status=audition?"PREPARING PREVIEW":"CACHING ATTACKS";probe_status(status);
    memset(&player,0,sizeof player);vol.max_read_ticks=vol.reads=vol.errors=0;
    unsigned failed=active_slot;int rc;
    if(audition)rc=pv_prepare(&player,0,&vol,e,&memory,60,0);
    else rc=st_prepare(&player,&vol,&memory,tracks,&failed);
    if(rc||pending_stop){prepare_failed(failed,rc);return;}
    pv_arm(&player,&memory);gate_mask=0;
    for(unsigned i=0;i<PV_TRACKS;i++)if(tracks[i].mode!=ST_MAP&&tracks[i].gate)gate_mask|=1u<<i;
    master_refresh(1);
    buffering=0;preview=audition;
    uint32_t ie=fm1_icfg();fm1_irq_off();
    output_state=(pv_output){0};audio_late=audio_max_ticks=audio_clipped=midi_drops=midi_seen_drops=0;midi_rd=midi_wr;
    if(audition)pv_event(&player,PV_EVENT(PV_ON,0,60),0);
    __asm__ volatile("" ::: "memory");render_gate=audition?2u:1u;
    fm1_icfg_set(ie);fm1_irq_on();
    playing=1;pending_stop=0;status=audition?"PREVIEW PLAYING":"MIDI ARMED";dirty=1;
}
static void stop_play(const char *why){
    close_gate();playing=buffering=pending_stop=preview=0;status=why;dirty=1;
}
static void str_add(char *s,unsigned *i,const char *v){while(*v&&*i<39u)s[(*i)++]=*v++;s[*i]=0;}
static void name_add(char *s,unsigned *i,const char *v,unsigned max){while(*v&&*i<39u&&max--){char c=*v++;s[(*i)++]=c>='a'&&c<='z'?c-'a'+'A':c;}s[*i]=0;}
static void num_add(char *s,unsigned *i,uint32_t n){char tmp[10];unsigned j=0;do{tmp[j++]=(char)('0'+n%10u);n/=10u;}while(n);while(j&&*i<39u)s[(*i)++]=tmp[--j];s[*i]=0;}
static void border(unsigned x,unsigned y,unsigned w,unsigned h){
    ui_border(x,y,w,h,BLUE);
}
static void ui_status(void){
    char s[40]={0};unsigned n=0;str_add(s,&n,status);
    if(playing){
        unsigned u=0;for(unsigned i=0;i<PV_TRACKS;i++)u+=player.track[i].underruns;
        if(!preview){str_add(s,&n," V:");num_add(s,&n,pv_active(&player));}
        str_add(s,&n," U:");num_add(s,&n,u);str_add(s,&n," DMA:");num_add(s,&n,audio_late);
    }
    textline(226,s,playing?GREEN:WHITE,1);
}
static void ui_browser(void){
    st_track *t=&tracks[active_slot];char s[40]={0};unsigned n=0;
    if(screen==SEL)str_add(s,&n,"SEL  STREAMER");
    else{str_add(s,&n,"ENV 2/2   T");num_add(s,&n,active_slot+1);str_add(s,&n," ");str_add(s,&n,mode_name(t->mode));}
    textline(27,s,BLUE,1);
    /* Equal six-pixel inset from the cell's left and top edges.
       Independent retained regions allow the note to be twice the size
       without touching the adjacent folder cell when it changes. */
    border(0,38,73,48);border(74,38,166,24);border(74,62,166,24);
    border(0,86,240,117);
    ui_k_option(0,38,73,screen==SEL?"USB":t->mode==ST_CLASSIC?"K1 ROOT":t->mode==ST_MULTI?"NOTE":"K1 NOTE",WHITE);
    s[0]=0;n=0;
    str_add(s,&n,screen==ENV&&t->mode==ST_MULTI&&!catalog.category[ST_PROJECT_INST]?"FIXED ":"K2 ");
    str_add(s,&n,cat_name(category));ui_k_option(74,38,166,s,WHITE);
    s[0]=0;n=0;str_add(s,&n,"K3 ");const mf_entry *f=st_selected(&folders);name_add(s,&n,f?f->name:"---",22);
    ui_k_option(74,62,166,s,WHITE);
    s[0]=0;n=0;
    if(screen!=SEL){
        const mf_entry *e=st_selected(&files);int note=t->mode==ST_MAP?t->note:t->mode==ST_CLASSIC?t->root:e?pv_note_number(e->name):-1;
        if(note>=0)num_add(s,&n,(unsigned)note);else str_add(s,&n,"---");
        text_region(1,61,71,s,WHITE,0,2,1);
    }else text_region(1,61,71,"STREAMER",WHITE,0,1,1);
    ui_k_option(0,86,240,"K4 WAV FILE",BLUE);
    for(unsigned j=0;j<ST_ROWS;j++){
        s[0]=0;n=0;
        if(j<files.count){str_add(s,&n,j==files.selected?"+ ":"  ");name_add(s,&n,files.row[j].name,22);}
        else if(!j)str_add(s,&n,category?"  NO WAV FILES":"  OFF");
        text_region(6,103+j*13,228,s,j==files.selected&&j<files.count?WHITE:BLUE,j==files.selected&&j<files.count?BG:0,1,0);
    }
    textline(207,screen==SEL?"PLAY PREVIEW     HOME / ENV":"PLAY PREVIEW  OCT- SETTINGS",WHITE,1);
}
static void ui_save(void){
    char s[40]={0};unsigned n=0;
    str_add(s,&n,"SAVE  CURRENT: ");name_add(s,&n,project_name[0]?project_name:"UNSAVED",8);textline(31,s,BLUE,1);
    s[0]=0;n=0;str_add(s,&n,"K1: ");str_add(s,&n,save_op==0?"LOAD":save_op==1?"SAVE":"SAVE AS");border(0,47,240,24);ui_k_option(0,47,240,s,WHITE);
    if(save_op==0){
        ui_k_option(0,75,240,"K4: SELECT PROJECT",BLUE);
        for(unsigned j=0;j<ST_ROWS;j++){
            s[0]=0;n=0;if(j<folders.count){str_add(s,&n,j==folders.selected?"+ ":"  ");name_add(s,&n,folders.row[j].name,22);}
            else if(!j)str_add(s,&n,"NO PROJECTS");
            text_region(6,90+j*13,228,s,WHITE,j==folders.selected&&j<folders.count?BG:0,1,0);
        }
    }else if(save_op==2){
        ui_k_option(0,75,240,"K2: POSITION | K3: CHARACTER",WHITE);
        s[0]=0;n=0;name_add(s,&n,new_name,8);text_region(6,113,228,s,GREEN,0,2,0);
        s[0]=0;n=0;while(n<save_char)s[n++]=' ';s[n++]='^';s[n]=0;text_region(6,132,228,s,BLUE,0,2,0);
        text_region(6,155,228,"A-Z 0-9 _ - SPACE",BLUE,0,1,0);
    }else{
        text_region(6,90,228,project_name[0]?"UPDATE CURRENT PROJECT":"NO CURRENT PROJECT",WHITE,0,1,0);
        text_region(6,106,228,"UNCHANGED WAVS REUSED",BLUE,0,1,0);
    }
    if(!save_done)textline(207,save_confirm?"PLAY CONFIRM  HOME CANCEL":"PLAY SELECT   HOME EXIT",WHITE,1);
}
static void signed_add(char *s,unsigned *n,int v){
    if(v<0){str_add(s,n,"-");v=-v;}else if(v>0)str_add(s,n,"+");
    num_add(s,n,(unsigned)v);
}
static void home_cell(unsigned k,const char *label,const char *value){
    unsigned x=(k&1u)*120u,y=45u+(k/2u)*75u;
    border(x,y,120,75);ui_k_option(x,y,120,label,WHITE);
    text_region(x+6,y+30,108,value,GREEN,0,2,1);
}
static void ui_home(void){
    if(calibration==2){
        static const char *const names[]={"K1","K2","K3","K4","PRESETS","SELECT"};
        textline(31,"HOME | CALIBRATION",BLUE,1);
        textline(65,"TURN CLOCKWISE:",WHITE,1);
        text_region(0,95,240,names[cal_index],GREEN,0,2,1);
        textline(145,"HOME CANCELS",WHITE,1);return;
    }
    if(about){
        textline(31,"HOME | ABOUT",BLUE,1);textline(62,"MASHINA STREAMER",WHITE,2);
        textline(96,"USB STREAMING SAMPLER",WHITE,1);
        textline(115,"6 TRACKS / PCM16 MONO WAV",WHITE,1);
        textline(145,"K4 LEFT OR SELECT: BACK",BLUE,1);return;
    }
    textline(31,home_page?"HOME | AUDIO 2/2":"HOME | CONTROLS 1/2",BLUE,1);
    if(!home_page){
        static const char *const holds[]={"0.3 S","0.4 S","0.5 S","0.6 S"};
        static const char *const leds[]={"OFF","DIM","HIGH"};
        home_cell(0,"K1 HOLD TIME",holds[hold_setting]);
        home_cell(1,"K2 KNOB SPEEDUP",knob_speed?"ON":"OFF");
        home_cell(2,"K3 LED GLOW",leds[led_setting]);
        home_cell(3,"K4 CALIBRATION",calibration?"HOLD PLAY":"OPEN");
    }else{
        static const char *const eq[]={"FLAT","LOWCUT","BASS+"};
        static const char *const lim[]={"OFF","LITE","FULL"};
        home_cell(0,"K1 AUDIO OUT",audio_mono?"MONO":"STEREO");
        home_cell(1,"K2 SPEAKER EQ",eq[speaker_eq]);
        home_cell(2,"K3 MIX GAIN",lim[mix_gain]);
        home_cell(3,"K4 ABOUT","OPEN");
    }
}
static void ui_glo(void){
    textline(31,glo_page?"GLO 2/2 | MIXER / TUNING":"GLO 1/2 | TRACKS",BLUE,1);
    for(unsigned i=0;i<PV_TRACKS;i++){
        const st_track *t=&tracks[i];char s[40]={0};unsigned n=0;
        str_add(s,&n,i==active_slot?"+ ":"  ");num_add(s,&n,i+1);str_add(s,&n," ");str_add(s,&n,mode_name(t->mode));
        if(!glo_page){
            str_add(s,&n," CH:");num_add(s,&n,t->channel+1);str_add(s,&n,t->enabled?" ON":" OFF");
            if(t->mode==ST_MAP){unsigned count=0;for(unsigned j=0;j<128;j++)count+=!!t->map[j].cluster;str_add(s,&n," N:");num_add(s,&n,count);}
            else str_add(s,&n,t->mode==ST_CLASSIC?(t->classic.cluster?" WAV":" EMPTY"):(t->instrument?" BANK":" EMPTY"));
        }else str_add(s,&n,t->enabled?" ON":" OFF");
        text_region(0,51+23*i,glo_page?104:240,s,i==active_slot?WHITE:BLUE,i==active_slot?BG:0,1,0);
    }
    if(glo_page){
        const st_track *t=&tracks[active_slot];
        for(unsigned k=0;k<4;k++){
            char s[40]={0};unsigned n=0,y=45+39*k;
            border(106,y,134,39);
            ui_k_option(106,y,134,k==0?"K1 VOLUME":k==1?"K2 PAN":k==2?"K3 TRANSPOSE":"K4 OFFSET",WHITE);
            if(k==0){num_add(s,&n,100-t->attenuation);str_add(s,&n,"%");}
            else if(k==1){if(!t->pan)str_add(s,&n,"CENTER");else{str_add(s,&n,t->pan<0?"L ":"R ");num_add(s,&n,(unsigned)(t->pan<0?-t->pan:t->pan));}}
            else if(k==2){signed_add(s,&n,t->transpose);str_add(s,&n," ST");}
            else{num_add(s,&n,t->delay_ms);str_add(s,&n," MS");}
            text_region(112,y+19,122,s,GREEN,0,2,1);
        }
    }
}
static void ui_draw(void){
    static unsigned last_view=UINT32_MAX,last_save_op=UINT32_MAX;
    unsigned view=screen*4u+(screen==ENV?env_page:screen==GLO?glo_page:screen==HOME?(calibration==2?2:about?3:home_page):0u);
    if(view!=last_view){
        ui_cache_reset();ui_clear(0,240);last_view=view;last_save_op=UINT32_MAX;
        textline(5,"MASHINA STREAMER",BLUE,2);
    }
    /* K1 changes only the operation body, never the page/header/frame. */
    if(screen==SAVE&&save_op!=last_save_op){
        if(last_save_op!=UINT32_MAX)ui_clear(75,131);
        last_save_op=save_op;
    }
    if(screen==SAVE)ui_save();
    else if(screen==SEL||(screen==ENV&&env_page))ui_browser();
    else if(screen==ENV){
        const st_track *t=&tracks[active_slot];char s[40]={0};unsigned n=0;
        str_add(s,&n,"ENV 1/2   TRACK ");num_add(s,&n,active_slot+1);textline(31,s,BLUE,1);
        for(unsigned k=0;k<4;k++){
            s[0]=0;n=0;str_add(s,&n,k==0?"K1 MODE: ":k==1?"K2 MIDI CH: ":k==2?"K3 TRACK: ":"K4 TRIGGER: ");
            if(k==0)str_add(s,&n,mode_name(t->mode));else if(k==1)num_add(s,&n,t->channel+1);else if(k==2)str_add(s,&n,t->enabled?"ON":"OFF");else str_add(s,&n,t->mode==ST_MAP?"ONE SHOT":t->gate?"GATE":"ONE SHOT");
            border(0,50+30*k,240,24);ui_k_option(0,50+30*k,240,s,WHITE);
        }
        textline(184,"PRESETS: TRACK  OCT+: ASSIGN",WHITE,1);
        textline(204,"SEL: BROWSER  GLO: MIXER",WHITE,1);
    }else if(screen==HOME)ui_home();
    else if(screen==GLO)ui_glo();
    if(screen==SAVE&&save_done){
        /* The completed bar is invalidated by the explicit bottom clear
           after save, not by ordinary knob updates. */
        if(save_done==1){project_progress(&save_done,SP_COMPLETE,100);save_done=2;}
    }else ui_status();
}
static void fm1_fault(const fm1_crash_t *c){
    (void)c;fm1_audio_stop();fm1_usb_host_off();fm1_enter_uboot();
}
extern uint32_t _bss_start[],_bss_end[],_data_load[],_data_start[],_data_end[];
void fm1_cstart(void){
    fm1_core1_stop();
    for(uint32_t *d=_bss_start;d<_bss_end;d++)*d=0;
    for(uint32_t *s=_data_load,*d=_data_start;d<_data_end;d++,s++)*d=*s;
    fm1_time_init();fm1_wdt_arm(0x0D);
    if(boot_pending==BOOT_PENDING){boot_pending=0;fm1_enter_uboot();}
    boot_pending=BOOT_PENDING;
    fm1_irq_init();fm1_mailbox_clear();
    fm1_guard_enable(FM1_GUARD_STACK|FM1_GUARD_WRITE|FM1_GUARD_BUS|FM1_GUARD_PC);
    fm1_usb_host_off();lcd_init();key_init();
    unsigned enc,k[5];panel_raw=keys_scan(&enc,k,1,panel_page_led);
    if((panel_raw&BOTH)==BOTH){boot_pending=0;fm1_enter_uboot();}
    fm1_adc_init();
    (void)fm1_adc_read(FM1_ADC_MASTER);
    master_refresh(1);
    for(unsigned i=0;i<6;i++)(void)stream_encoder_sample(&knob_encoder[i],i==5?enc:k[i]);
    reset_tracks();
    fm1_audio_init(abuf,HALF_WORDS,isr_alnk0,3);
    fm1_uart1_midi_init(uart_ring,MIDI_RING);fm1_timer5_start(isr_timer5,1);
    fm1_guard_lock_top();fm1_irq_enable_all();ui_draw();dirty=0;boot_pending=0;
    for(;;){
        fm1_wdt_feed();key_service();
        if(pending_stop&&(playing||buffering))stop_play("STOPPED");
        if(knob_service())disconnect("DIRECTORY ERROR");
        if(button_events){
            unsigned b=button_events;button_events=0;
            if(b&KEY_HOME){if(enter_screen(HOME))disconnect("DIRECTORY ERROR");}
            else if(b&KEY_SEL){if(enter_screen(SEL))disconnect("DIRECTORY ERROR");}
            else if(b&KEY_ENV){if(enter_screen(ENV))disconnect("DIRECTORY ERROR");}
            else if(b&KEY_SAVE){if(enter_screen(SAVE))disconnect("DIRECTORY ERROR");}
            else if(b&KEY_GLO){if(enter_screen(GLO))disconnect("DIRECTORY ERROR");}
            else if(screen==ENV&&(b&BOTH)){
                env_page=(b&NEXT)?1u:0u;
                if(env_page&&mounted&&recall_env())disconnect("DIRECTORY ERROR");
                dirty=1;
            }
        }
        if(play_events){play_events=0;if(!playing&&!buffering)begin_play();}
        if(playing){
            if(pv_service(&player)<0)disconnect(pending_stop?"STOPPED - REMOUNT USB":"USB READ ERROR");
            else if(pending_stop)stop_play("STOPPED");
            else if(preview&&!pv_active(&player))stop_play("PREVIEW DONE");
        }
        master_refresh(0);
        uint32_t now=fm1_ticks();
        if(mounted&&!buffering&&!pv_active(&player)&&now-media_at>=100u*TICKS_MS){
            media_at=now;if(!(sie_rd(US_DEVCTL)&0x40u)||sie_fault)disconnect("USB REMOVED");
        }
        if(playing){
            if(pv_headroom(&player)&&now-screen_at>=250u*TICKS_MS){screen_at=now;ui_status();}
        }else if(dirty){dirty=0;ui_draw();}
        if(!playing&&!buffering)fm1_delay_ms(1);
    }
}
