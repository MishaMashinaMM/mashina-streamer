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
#include "ui_view.h"
static void ui_stream_yield(void);
#define UI_TRANSFER_YIELD() ui_stream_yield()
#include "text.h"
#include "splash_ui.h"
#include "record_ui.h"
#include "mixer_ui.h"
#include "edit_ui.h"
#include "seq_ui.h"
#include "patterns.h"
#include "seq_edit.h"
#define SEQ_TOOLS_PAGE 11u
#define TAKE_ARR_PAGE 12u
#define TAKE_FILE_PAGE 13u
#define AUTO_PAGE 14u
#include "song.h"
#include "scene.h"
#include "performance.h"
#include "live_take.h"
#include "keys.h"
#include "encoder.h"
#include "fm1_adc.h"
#include "master.h"
#include "pitch.h"
#include "browser.h"
#include "sel_tree.h"
#include "library.h"
#include "sel_idle.h"
#include "project.h"
#include "record.h"
#include "sample_process.h"
#include "record_link.h"
#include "usb_perf.h"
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
#define KEY_DELETE_STEP (1u<<15)
#define WHITE 0xffffu
#define BLUE 0x5e9fu
#define GREEN 0x07e0u
#define RED 0xf800u
#define BG 0x2124u
static mf_volume vol;
static st_catalog catalog;
static st_track tracks[PV_TRACKS] __attribute__((section(".pool"),aligned(4)));
_Static_assert(sizeof(pv_memory)==256u*1024u,"audio arena budget");
static st_list folders,files;
static sb_tree sel_tree;
static lb_job sel_job;
static sb_row sel_clip;
static unsigned sel_modal,sel_cursor,sel_clip_op,sel_refresh_pending,sel_warning,sel_percent;
static char sel_name[23];
static const char *sel_status;
enum {SEL_NAME=1,SEL_CONFIRM,SEL_COLLISION,SEL_SHIFT};
static pv_player player;
/* The target map leaves ordinary RAM for sequencer state. Keep the
 * physically bounded POOL available for audio, track tables and CHOP. */
static sq_bank sequence_bank;
static uint8_t pattern_wire[MP_WIRE_MAX];
_Static_assert(SL_WIRE_SIZE<=MP_WIRE_MAX,"shared file scratch");
static mp_list pattern_banks,pattern_files;
typedef struct {mf_entry file;uint32_t parent,age;} pattern_slot;
static pattern_slot pattern_cache[SQ_PATTERNS];
static volatile unsigned pattern_dirty;
static uint32_t pattern_age,pattern_root;
static unsigned pattern_op,pattern_confirm,pattern_char,pattern_loading,pattern_initialized;
static char pattern_name[9],pattern_label[13];
static mf_file pattern_reader;
static uint32_t pattern_offset,pattern_target_parent;
static unsigned pattern_target;
enum {MP_LOAD,MP_NEW,MP_SAVE,MP_SAVE_AS,MP_RENAME,MP_DELETE,MP_BANK_NEW,MP_REFRESH,MP_SAVE_LANE,MP_CLEAR_RAM,MP_OPS};
static const char *const pattern_ops[]={"LOAD","NEW","SAVE","SAVE AS","RENAME","DELETE","NEW BANK","REFRESH","SAVE LANE","CLEAR RAM"};
static void pattern_reset(void);
static void pattern_refresh(void);
/* Songs store portable names and a compact resolved RAM index. No
 * filesystem access on either interrupt. The wire scratch is idle-only. */
static sg_song song;
static sg_motion song_motion,song_motion_undo;
static uint16_t song_motion_cursor[SG_AUTO_KEYS];
static uint32_t song_motion_lanes[SQ_TRACKS];
static uint32_t song_motion_origin,song_motion_last;
static unsigned song_motion_started,song_auto_mode;
static void song_motion_reset(void);
static void motion_tick(void *,uint32_t);
static sg_index song_refs;
static mp_list song_files;
static unsigned song_row,song_bank,song_key,song_browser_row,song_file_op,song_confirm,song_char,song_assign,song_dirty,song_indexed,song_files_ready;
static unsigned song_run,song_current=SG_ROWS,song_pending=SG_ROWS,song_queued,song_prefetch;
static unsigned pattern_load_kind;
static uint32_t song_seen_launch;
static char song_name[9],song_active_name[9];
static const char *song_status="ADD A SAVED PATTERN";
static volatile unsigned song_local_route,song_midi_route,song_midi_channel=15,song_midi_base=53,song_cancel_requested;
static volatile uint32_t song_trigger_wr,song_trigger_rd,song_trigger_drops,song_led_bright,song_led_pending;
static uint8_t song_trigger_queue[16];
static void song_reset(void);
static void song_interrupt(void);
static void song_routes(void);
static void song_loaded(unsigned slot,unsigned kind);
static void song_load_failed(void);
static void song_prepare(void);
static void song_file_refresh(void);
static sl_scene scene;
static sg_ref scene_refs[SQ_TRACKS][SL_KEYS];
static mp_list scene_files;
static unsigned scene_track,scene_key,scene_src_lane,scene_combo,scene_combo_track,scene_file_op,scene_confirm,scene_char,scene_assign,scene_dirty,scene_indexed,scene_files_ready;
static unsigned scene_mode,scene_bank_mode,scene_preset_bank,scene_want_mask,scene_ready_mask,scene_queued,scene_load_track;
static uint8_t scene_wanted[6],scene_stage[6],scene_resident[2][6];
static char scene_name[9],scene_active_name[9];
static const char *scene_status="ASSIGN SAVED PATTERNS";
static volatile unsigned scene_trigger_route;
static void scene_reset(void);
static void scene_interrupt(void);
static void scene_stop(void);
static void scene_prepare(void);
static void scene_file_refresh(void);
static void scene_loaded(void);
static void scene_load_failed(void);
static void scene_handle_key(unsigned);
static void scene_service(void);
static void scene_led_update(void);
static sq_transport sequence_transport;
static sq_capture sequence_capture;
static uint8_t sequence_capture_owner[2][128];
static volatile unsigned sequence_record,sequence_step_keys,sequence_step_route;
static volatile uint32_t sequence_revision;
static unsigned sequence_pattern;
static volatile unsigned auto_mode;
static unsigned auto_target,auto_step_pick,auto_value,auto_linear;
static unsigned auto_page,auto_scope,auto_confirm,auto_manage_song,auto_clear_pattern=SQ_PATTERNS;
static uint32_t auto_clear_revision;
static void take_auto_knobs(const int32_t *);
static void take_auto_buttons(unsigned);
static void ui_take_auto(void);
static void take_auto_focus(void);
static void take_clear_action(unsigned);
static uint8_t pattern_motion_values[SG_AUTO_KEYS];
static uint32_t pattern_motion_mask[PV_TRACKS];
static void motion_apply(unsigned,unsigned);
static const char *auto_status="OCT+: SET // OCT-: DELETE";
static void automation_pick(void);
static void automation_knobs(const int32_t *);
static void automation_buttons(unsigned);
static void ui_automation(void);
static void automation_emit(void *,unsigned,unsigned,unsigned,unsigned);
static volatile unsigned sequence_step,sequence_note=60,sequence_velocity=100,sequence_duration=1;
static const char *sequence_status="OCT+: ADD // OCT-: DELETE";
static unsigned sequence_export_confirm,sequence_drag,sequence_drag_start,sequence_delete_pending;
static uint32_t sequence_delete_at;
static char sequence_filename[13];

/* Persistent markers survive audition; detection scratch reuses the idle arena.
 * The linker calculates the capacity from the unallocated portion of POOL. */
extern uint32_t _chop_start[],_chop_end[];
/* EDIT owns the entire marker region; history/clipboard are session-only
 * and relinquished before entering EDIT. No additional static audio RAM. */
/* The performance workspace and edit history share CHOP RAM. */
static lt_work *take_work;
static volatile unsigned take_recording,take_pending_valid,take_fault,take_dirty,take_finalize;
static volatile uint32_t take_origin,take_end;
static volatile unsigned take_playing,take_clock_started;
static unsigned take_queued,take_final,take_ready_mask,take_load_track,take_play_row;
static uint32_t take_play_origin,take_seen_launch;
static unsigned take_type;
static unsigned take_source,take_row,take_action,take_track,take_file_op,take_confirm,take_char;
static char take_name[9],take_active_name[9];
static const char *take_status="ARM A LIVE TAKE";
#define TAKE_LOAD_SONG 4u
#define TAKE_LOAD_SCENE 5u
static void take_capture_irq(uint32_t launch_before);
static void take_motion_tick(uint32_t);
static void take_motion_reset(void);
static int take_motion_capture(unsigned,unsigned,unsigned);
static void take_drain_live(void);
static void take_finish(const char *);
static void take_cancel(const char *);
static void take_release(void);
static void take_service(void);
static void take_loaded(unsigned,unsigned);
static void take_lane_loaded(void);
static void take_load_failed(void);
static int take_song_pending(unsigned);
static int take_scene_pending(void);
static void take_knobs(const int32_t *);
static void take_buttons(unsigned);
static void take_play_action(void);
static void take_file_refresh(void);
static void take_arr_focus(void);
static void ui_take(void);
static unsigned take_active(void){return take_recording||take_playing||take_finalize;}
static unsigned take_arranging(void){return take_recording;}
static unsigned take_page(void);
static sqe_work *sequence_tools;
static unsigned step_history_session,tool_scope,tool_action,tool_last;
static uint32_t step_history_revision,record_history_revision;
static unsigned record_history_pending;
static int tool_transpose=12,tool_velocity=100,tool_random=12;
static unsigned tool_quant=100,tool_swing;
enum {TOOL_UNDO,TOOL_REDO,TOOL_COPY,TOOL_PASTE,TOOL_DUPLICATE,TOOL_TRANSPOSE,TOOL_VELOCITY,TOOL_RANDOM,TOOL_DELETE,TOOL_MUTE,TOOL_SOLO,TOOL_UNMUTE,TOOL_QUANT,TOOL_SWING,TOOL_COUNT};
static const char *const tool_actions[]={"UNDO","REDO","COPY","PASTE","DUPLICATE","TRANSPOSE","VELOCITY","RAND VEL","DELETE","MUTE","SOLO","ALL ON","QUANT","SWING"};
static const char *const tool_scopes[]={"NOTE","STEP","RANGE","TRACK"};
static sqe_work *tools_lease(void){
    if(take_work){if(take_dirty||take_active())return 0;take_release();}
    if(!sequence_tools&&((uintptr_t)_chop_end-(uintptr_t)_chop_start)>=sizeof(sqe_work)){
        sequence_tools=(sqe_work *)(void *)_chop_start;sqe_init(sequence_tools);
    }
    return sequence_tools;
}
static void tools_flush_step(void){
    if(step_history_session==1u&&sequence_tools&&step_history_revision!=sequence_revision){
        sqe_commit(sequence_tools);step_history_session=2;
    }
    if(record_history_pending&&sequence_tools&&record_history_revision!=sequence_revision){
        sqe_commit(sequence_tools);record_history_pending=0;
    }
}
static void tools_forget(void){if(sequence_tools)sqe_forget(sequence_tools);step_history_session=record_history_pending=0;}
static void tools_release(void){sequence_tools=0;step_history_session=record_history_pending=0;}
static unsigned tools_begin(void){
    uint32_t ie=fm1_icfg();fm1_irq_off();sequence_step_route=0;fm1_icfg_set(ie);fm1_irq_on();
    tools_flush_step();
    return tools_lease()&&!sqe_begin(sequence_tools,&sequence_bank,sequence_pattern);
}
static void tools_record_begin(void){if(tools_begin()){record_history_revision=sequence_revision;record_history_pending=1;}}

static union {pv_memory audio;sp_work project;us_record_link recording;se_work edit_work;lb_work library;uint32_t chop_scratch[sizeof(pv_memory)/sizeof(uint32_t)];} arena __attribute__((section(".pool"),aligned(4)));
#define memory arena.audio
_Static_assert(sizeof(sp_work)<=sizeof(pv_memory),"project workspace must reuse idle audio RAM");
_Static_assert(sizeof(us_record_link)<=sizeof(pv_memory),"recording workspace must reuse idle audio RAM");
_Static_assert(sizeof(se_work)<=sizeof(pv_memory),"editor workspace must reuse idle audio RAM");
static int32_t abuf[2u*HALF_WORDS] __attribute__((aligned(4)));
static pv_output output_state;
static fx_state effects;
static fx_eq project_eq;
static up_result perf_seq,perf_multi,perf_live_result;
static up_stats perf_live_stats;
static unsigned perf_live,perf_ready,perf_write_ready,perf_write_confirm;
static up_write_result perf_write_result;
static const char *perf_write_status="READY";
static uint32_t perf_live_at;
static cc_bank macros;
static volatile unsigned metronome_volume=0,metronome_always=0,metronome_countin=0;
static unsigned meter_rejected;
static unsigned musical_bar(void){return sq_bar_ticks(macros.meter_beats,macros.meter_unit); }
static cc_runtime cc_rt;
static uint32_t cc_events[16];
static volatile uint32_t cc_wr,cc_rd;
static unsigned rec_pick,rec_wait,rec_delete,rec_cc,rec_ch;
static uint32_t rec_settle;
static volatile unsigned mix_gain=PV_LIMIT_OFF,audio_mono,speaker_eq;
/* 0 stopped, 1 performance, 2 audition. */
static volatile uint32_t render_gate,gain,audio_late,audio_max_ticks,audio_clipped,audio_busy_ticks;
static uint32_t telemetry_at,telemetry_audio;
static unsigned telemetry_cpu,telemetry_battery=4,telemetry_changed=1; /* 4 unknown, 0..3 calibrated levels */
static int battery_raw;
#define MIDI_RING 128u
#define MIDI_QUEUE 64u
static volatile uint8_t uart_ring[MIDI_RING] __attribute__((aligned(16)));
static uint32_t uart_rd;
static stream_midi midi_parser;
static uint32_t midi_events[MIDI_QUEUE];
static volatile uint32_t midi_wr,midi_rd,midi_drops,cc_drops,midi_last_note;
static uint32_t midi_seen_drops;
static volatile unsigned gate_mask;
static uint32_t last_half=2;
static unsigned mounted,playing,buffering,screen,category,preview;
static volatile unsigned active_slot;
static volatile int keyboard_octave;
static volatile uint32_t keyboard_epoch;
static kb_state keyboard;
static const char *env_assign_feedback;
static char env_map_name[sizeof(((mf_entry *)0)->name)];
static unsigned auto_pending,prepared_mask;
static uint32_t auto_at;
static volatile unsigned panel_raw,panel_page_led=LED_BIT(LED_HOME);
static stream_encoder knob_encoder[7];
static unsigned home_page,seq_page=2,glo_page,fx_page,env_page,hold_setting=1,knob_speed=1,led_setting=1;
static unsigned take_page(void){return seq_page==TAKE_ARR_PAGE||seq_page==TAKE_FILE_PAGE;}
static unsigned calibration,cal_index,about;
static uint32_t hold_at;
static unsigned hold_armed;
static int8_t knob_direction[6]={1,1,1,1,1,1},cal_direction[6];
static uint32_t knob_last[6];
static stream_master master;
static uint32_t master_at;
static volatile int32_t knob_steps[7];
static unsigned dirty=1,pending_stop,play_events,button_events;
static unsigned record_active,record_rate=2,record_gain=100,record_seconds,record_meter,record_meter_init;
static unsigned record_page,record_threshold,record_auto,record_pre,record_trim,record_silence=5,record_waiting,record_multi,record_bank=1,record_note=36,record_step=1,record_last_bank;
static mf_entry record_last;
static uint32_t record_last_folder,record_at;
static const char *record_status="READY";
static char record_name[13]="rec001.wav";
/* Snapshot before the arena is returned to playback; no live redraw
   or additional USB requests from error reporting. */
static struct {uint32_t packets,rate,bulk_us,stall_us;uint16_t rx,stall_offset;uint8_t csr,reason,schedule,channels,bits,stage,opcode,owner,saved,stall_csr,buffered;} record_diag;
static const uint32_t record_rates[]={11025,22050,44100};
static int us_capture_pump(unsigned bulk);
static void ui_draw(void);
static void ui_header(unsigned force);
static void telemetry_service(uint32_t now,unsigned sample_battery);
static void sequence_pick(void);
static void sequence_focus(void);
static int pattern_victim(void);
static void pattern_select_slot(unsigned);
static void record_draw_live(void);
static int sel_quiet(void);
static int sel_lock(unsigned *paused);
/* Nonzero only during a normal foreground draw, never during storage IO. */
static unsigned ui_refill_state;
static unsigned raw_prev,stable;
static uint32_t scan_at,screen_at,media_at;
static unsigned save_op,save_char,save_confirm,save_done;
static unsigned edit_page,edit_confirm,edit_saved_valid,edit_hold_released;
static uint32_t edit_cursor;
static sc_chop chop;
static unsigned chop_method,chop_equal_count=8,chop_threshold=8,chop_marker,chop_slice,chop_base=36,chop_target,chop_multi,chop_gap=40;
static uint32_t chop_cursor;
/* The IRQ queue bounds pending input events, not the total number of markers. */
#define LAZY_QUEUE 64u
static volatile unsigned lazy_armed,lazy_wr,lazy_rd,lazy_overflow;
static volatile uint32_t lazy_base,lazy_marks[LAZY_QUEUE];
static se_process edit_params;
static mf_entry edit_saved;
static const char *edit_status="SELECT WAV IN SEL";
static char edit_result[40];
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
    take_cancel("TAKE INTERRUPTED");
    render_gate=0;sequence_step_route=0;keyboard_epoch++;lazy_armed=0;pattern_loading=0;song_interrupt();
    if(sequence_transport.running||sequence_transport.armed)sequence_status="SEQUENCE STOPPED";
    if(sequence_record){sq_record_finish(&sequence_bank,&sequence_transport,&sequence_capture,0);sequence_record=0;}
    if(auto_mode==1)auto_mode=0;
    __asm__ volatile("" ::: "memory");
    pv_stop(&player);scene_interrupt();
}
#include "wifi_record.h"
/* LCD transfers are synchronous and share the foreground with USB refill.
   One regular refill opportunity per completed stripe; never in an IRQ or
   in probe/progress UI nested inside another USB operation. */
static void ui_stream_yield(void){
    if(record_active){if(record_source)wifi_service(2);else (void)us_capture_pump(0);return;}
    if(ui_refill_state!=1u||!playing||buffering||pending_stop||!render_gate)return;
    ui_refill_state=0; /* Suppress nested status/probe yields during the USB transaction. */
    if(pv_service(&player)<0){ui_refill_state=2;close_gate();}
    else{take_drain_live();ui_refill_state=1;}
}
/* Editing a source or sharing the arena with project IO/preview invalidates
   the prepared performance. Coalesce rotary edits, resume automatically. */
static void request_prepare(void){
    close_gate();playing=buffering=preview=pending_stop=0;prepared_mask=0;
    auto_pending=mounted&&!vol.write_failed;
    auto_at=fm1_ticks();dirty=1;
    if(auto_pending&&screen!=SAVE)status="MIDI UPDATING";
}
/* Directory scans share the foreground USB reader. Freeze/stop voices during
   them, retain immutable attack data when no assignment actually changes. */
static unsigned suspend_performance(void){
    unsigned suspended=render_gate==1u;
    if(suspended)close_gate();
    return suspended;
}
static void resume_performance(unsigned suspended){
    if(!suspended||!playing||preview||auto_pending)return;
    uint32_t ie=fm1_icfg();fm1_irq_off();
    midi_rd=midi_wr;midi_seen_drops=midi_drops;cc_rd=cc_wr;
    __asm__ volatile("" ::: "memory");render_gate=1;
    fm1_icfg_set(ie);fm1_irq_on();
}
/* TIMER5 is the sole producer for both physical and external note events. */
static void midi_enqueue(unsigned e){
    uint32_t w=midi_wr;
    if(w-midi_rd>=MIDI_QUEUE)midi_drops++;
    else{midi_events[w&(MIDI_QUEUE-1u)]=e;__asm__ volatile("" ::: "memory");midi_wr=w+1u;}
}
static void song_trigger_enqueue(unsigned key){
    uint32_t w=song_trigger_wr;
    if(key>=SG_PHYSICAL)return;
    if(w-song_trigger_rd>=16u){song_trigger_drops++;return;}
    song_trigger_queue[w&15u]=(uint8_t)key;__asm__ volatile("" ::: "memory");song_trigger_wr=w+1u;
}
static void panel_note_emit(unsigned e){
    if(song_local_route&&(e>>11)==PV_LOCAL_ON){
        int key=(int)(e&127u)-(int)KB_BASE-12*keyboard_octave;
        if(key>=0&&key<(int)SG_PHYSICAL)song_trigger_enqueue((unsigned)key);
        return;
    }
    midi_enqueue(e);
}
static void midi_poll(void){
    uint32_t n=fm1_uart1_rx_take();
    if(n>MIDI_RING){
        uart_rd=(uart_rd+n)&(MIDI_RING-1u);
        memset(&midi_parser,0,sizeof midi_parser);
        midi_drops+=n;return;
    }
    while(n--){
        unsigned byte=uart_ring[uart_rd];unsigned e=midi_pitched_byte(&midi_parser,(uint8_t)byte);
        uart_rd=(uart_rd+1u)&(MIDI_RING-1u);
        if(e&MIDI_CC_FLAG){
            uint32_t w=cc_wr;if(w-cc_rd<16u){cc_events[w&15u]=e;__asm__ volatile("" ::: "memory");cc_wr=w+1u;}
            else if(render_gate==1u)cc_drops++;
            continue;
        }
        if(e&&render_gate==1u){
            if(song_midi_route&&(e>>11)==PV_ON&&((e>>7)&15u)==song_midi_channel){
                unsigned n=e&127u;if(n>=song_midi_base&&n-song_midi_base<SG_PHYSICAL)song_trigger_enqueue(n-song_midi_base);
                continue;
            }
            if((e>>11)==PV_ON)midi_last_note=e;
            midi_enqueue(e|((e>>11)==PV_ON?byte<<16:0u));
        }
    }
}
static void midi_dispatch(unsigned gated){
    uint32_t w=midi_wr,r=midi_rd;
    if(midi_seen_drops!=midi_drops){
        midi_seen_drops=midi_drops;midi_rd=w;
        if(gated){song_cancel_requested=1;if(auto_mode==1)auto_mode=0;if(sequence_record){sq_record_finish(&sequence_bank,&sequence_transport,&sequence_capture,0);sequence_record=0;}pv_stop(&player);}
        return;
    }
    __asm__ volatile("" ::: "memory");
    while(r!=w){
        unsigned packed=midi_events[r&(MIDI_QUEUE-1u)],e=packed&0xffffu;
        if(gated){
            if((e>>11)==PV_PANIC)song_cancel_requested=1;
            if(sequence_record){
                unsigned type=e>>11,ch=(e>>7)&15u,note=e&127u,local=type==PV_LOCAL_ON||type==PV_LOCAL_OFF;
                unsigned next=player.clock_edge||player.clock_phase>=PV_GRID_DEN/2u;
                /* Keep the old pattern's last input on its current step
                   only when the next boundary actually switches banks. */
                unsigned capture_next=next,phase=0;
                if(!player.clock_edge)phase=sq_quant_phase(player.clock_phase/(PV_GRID_DEN/SQ_PHASES),macros.quant_strength,&capture_next);
                else capture_next=1;
                if(sequence_transport.armed&&capture_next&&(player.clock_tick+!player.clock_edge)%pv_bar(&player)==0){capture_next=0;phase=0;}
                unsigned target=sequence_record==2u?sequence_transport.replace_track:active_slot;
                if(type==PV_OFF||type==PV_LOCAL_OFF){if(sequence_capture_owner[local][note]==ch&&sequence_capture.note[local][note].active){sq_record_off(&sequence_bank,&sequence_transport,&sequence_capture,local,note,next);sequence_revision++;}}
                else if(type==PV_PANIC)sq_record_finish(&sequence_bank,&sequence_transport,&sequence_capture,next);
                else if((type==PV_ON&&ch==tracks[target].channel)||(type==PV_LOCAL_ON&&ch==target)){
                    if(sq_record_on_timed(&sequence_bank,&sequence_transport,&sequence_capture,local,target,note,local?127u:packed>>16,capture_next,phase)==1){
                        sequence_capture_owner[local][note]=(uint8_t)ch;pattern_dirty|=1u<<sequence_transport.pattern;sequence_revision++;
                    }
                }
            }
            if(sequence_step_route&&!sequence_record&&!sequence_transport.running&&!sequence_transport.armed&&!sequence_transport.scene){
                unsigned type=e>>11,ch=(e>>7)&15u,note=e&127u,local=type==PV_LOCAL_ON;
                if((type==PV_ON&&ch==tracks[active_slot].channel)||(local&&ch==active_slot)){
                    unsigned step=sequence_step,len=sequence_bank.length[sequence_pattern][active_slot],duration=sequence_duration;
                    if(step<len){
                        if(duration>len-step)duration=len-step;
                        unsigned velocity=local?127u:packed>>16;
                        if(sq_put(&sequence_bank,sequence_pattern,active_slot,step,note,velocity,duration)==1){
                            sequence_note=note;sequence_velocity=velocity;pattern_dirty|=1u<<sequence_pattern;sequence_revision++;
                        }else sequence_capture.dropped++;
                    }
                }
            }
            pv_event_mask(&player,e,gate_mask);
        }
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
    player.sequence_gate=gate_mask;
    if(gated==1u&&(metronome_volume||player.metro_enabled))pv_set_metronome(&player,metronome_volume,metronome_always||((sequence_record||auto_mode==1)&&(sequence_transport.running||sequence_transport.armed)));
    unsigned replace_pending=sequence_transport.replace_armed;uint32_t launch_before=sequence_transport.launch_serial;
    if(gated==1u)audio_clipped+=pv_render_fx(&player,abuf+half*HALF_WORDS,HALF_FRAMES,&output_state,&effects,&project_eq,mix_gain,audio_mono,speaker_eq,gain);
    else audio_clipped+=pv_render_stereo(gated?&player:0,abuf+half*HALF_WORDS,HALF_FRAMES,
                                  &output_state,mix_gain,audio_mono,speaker_eq,gain);
    if(replace_pending&&sequence_transport.launch_serial!=launch_before&&sequence_transport.replace_count){pattern_dirty|=1u<<sequence_transport.pattern;sequence_revision++;}
    unsigned late=fm1_audio_free_half()!=half;if(late)audio_late++;
    take_capture_irq(launch_before);
    if(!late&&fm1_audio_free_half()!=half)audio_late++;
    uint32_t elapsed=fm1_ticks()-t;audio_busy_ticks+=elapsed;
    if(elapsed>audio_max_ticks)audio_max_ticks=elapsed;
}
/* TIMER5 alone owns the panel shift register after startup. Its priority
 * is below ALNK0; MIDI UART polling only publishes events. No USB/LCD. */
extern void isr_timer5(void);
void fm1_panel_irq(void){
    fm1_timer5_ack();midi_poll();
    /* Full input scan during performance: keep audio IRQ higher priority. */
    unsigned enc,k[6];uint32_t notes;
    unsigned gate=render_gate;
    uint32_t old_notes=keyboard.stable;
    panel_raw=keys_scan(&enc,k,1,panel_page_led|(gate==2u?LED_BIT(LED_PLAY):0),
                        song_local_route?(song_led_bright|(((fm1_ticks()/(150u*TICKS_MS))&1u)?song_led_pending:0u)):(gate==1u||lazy_armed?old_notes:0),&notes);
    kb_tick(&keyboard,notes,gate==1u,active_slot,keyboard_octave,keyboard_epoch,panel_note_emit);
    if(gate==2u&&lazy_armed&&(keyboard.stable&~old_notes)&&player.voice[0].active){
        if(lazy_wr-lazy_rd<LAZY_QUEUE){
            lazy_marks[lazy_wr%LAZY_QUEUE]=lazy_base+player.voice[0].pos;
            __asm__ volatile("" ::: "memory");lazy_wr++;
        }else lazy_overflow=1;
    }
    for(unsigned i=0;i<7;i++){
        int32_t n=knob_steps[i]+stream_encoder_sample(&knob_encoder[i],i==5?enc:i==6?k[5]:k[i]);
        knob_steps[i]=n>127?127:n< -127?-127:n;
    }
}
static void key_service(void){
    uint32_t now=fm1_ticks();if(now-scan_at<5u*TICKS_MS)return;scan_at=now;
    unsigned raw=panel_raw;
    if(raw==raw_prev&&raw!=stable){
        unsigned press=raw&~stable;stable=raw;if(!(stable&NEXT))sequence_drag=0;
        if(press&PLAY){
            if(screen==HOME&&calibration){if(calibration==1){hold_at=now;hold_armed=1;}}
            else if(preview&&(playing||buffering)&&!pending_stop){pending_stop=1;close_gate();}
            else if(!buffering)play_events=1;
        }
        if(!buffering&&screen==SEQ&&seq_page==2&&(press&PREV)){
            sequence_delete_pending=1;sequence_delete_at=now;press&=~PREV;
        }
        if(!buffering)button_events|=press&~PLAY;
    }
    if(sequence_delete_pending){
        if(screen!=SEQ||seq_page!=2||buffering||record_active)sequence_delete_pending=0;
        else if(!(stable&PREV)){sequence_delete_pending=0;button_events|=PREV;}
        else if(now-sequence_delete_at>=(300u+100u*hold_setting)*TICKS_MS){sequence_delete_pending=0;button_events|=KEY_DELETE_STEP;}
    }
    if(hold_armed){
        if(!(raw&PLAY)||screen!=HOME||calibration!=1)hold_armed=0;
        else if(now-hold_at>=(300u+100u*hold_setting)*TICKS_MS){
            calibration=2;cal_index=0;hold_armed=0;dirty=1;
            uint32_t ie=fm1_icfg();fm1_irq_off();for(unsigned i=0;i<7;i++)knob_steps[i]=0;fm1_icfg_set(ie);fm1_irq_on();
        }
    }
    raw_prev=raw;
}
static int usb_cancel_requested(void){
    if(playing||buffering||record_active)key_service();
    /* Stop the audio immediately, but let a pending USB transaction finish.
       An aborted BOT transfer could otherwise discard the mounted project. */
    return 0;
}
static void probe_status(const char *s){textline(226,s,WHITE,1);}
#include "usb.h"
static uint32_t ticks_cb(void *ctx){(void)ctx;return fm1_ticks();}
static int read_sector(void *ctx,uint32_t lba,uint8_t *dst){
    (void)ctx;
    unsigned measure=perf_live&&render_gate==1u&&lba!=us_lba;
    uint32_t start=measure?fm1_ticks():0;
    if(us_read(lba)||sie_fault)return -1;
    if(measure)up_add(&perf_live_stats,(fm1_ticks()-start)/FM1_TICKS_PER_US);
    memcpy(dst,us_sec,512);
    return 0;
}
static int write_sector(void *ctx,uint32_t lba,uint8_t *src){(void)ctx;return us_write(lba,src)||sie_fault?-1:0;}
static int sync_usb(void *ctx){(void)ctx;return us_sync()||sie_fault?-1:0;}
static int wifi_load_identity(void){
    return mounted?sr_wifi_identity(&vol,catalog.root,wifi_random,write_sector,sync_usb,wifi_mac,wifi_pass):-1;
}
static void reset_tracks(void){
    memset(tracks,0,sizeof tracks);
    for(unsigned i=0;i<PV_TRACKS;i++){tracks[i].root=60;tracks[i].note=36;tracks[i].enabled=1;tracks[i].gate=1;fx_defaults(&tracks[i].fx);}
}
static void disconnect(const char *why){
    env_assign_feedback=0;env_map_name[0]=0;
    wifi_stop();wifi_identity_ready=0;
    close_gate();playing=buffering=pending_stop=mounted=preview=auto_pending=prepared_mask=0;player.mask=0;
    perf_ready=perf_live=perf_write_ready=perf_write_confirm=0;perf_write_status="READY";perf_live_stats=(up_stats){0};perf_live_result=(up_result){0};
    record_last=(mf_entry){0};record_last_folder=0;
    memset(&catalog,0,sizeof catalog);memset(&folders,0,sizeof folders);memset(&files,0,sizeof files);
    if(screen==SEL&&sel_modal)ui_modal_clear(38,184);
    memset(&sel_tree,0,sizeof sel_tree);sel_modal=sel_clip_op=sel_refresh_pending=0;sel_status=0;
    if(screen==EDIT){lazy_rd=lazy_wr=lazy_overflow=0;editor.valid=0;editor.plot_dirty=1;edit_saved_valid=edit_confirm=0;edit_status=why;}
    reset_tracks();sq_init(&sequence_bank);sq_bind(&sequence_transport,&sequence_bank);auto_mode=0;memset(&sequence_capture,0,sizeof sequence_capture);sequence_pattern=sequence_step=0;pattern_reset();project_eq=(fx_eq){0};cc_defaults(&macros);cc_rt=(cc_runtime){0};rec_wait=rec_delete=rec_pick=0;cc_rd=cc_wr;project_name[0]=0;save_confirm=0;if(save_done){save_done=0;ui_clear(186,54);}fm1_usb_host_off();status=why;dirty=1;
}
static void mount_usb(void){
    /* When already disconnected, assignments are empty; keep independently
       configured track settings from before the initial mount. */
    fm1_usb_host_off();status="MOUNTING USB";sie_fault=0;probe_status(status);
    if(us_mount((uint8_t *)&arena,4096)||sie_fault){disconnect(us_err?us_err:"USB ERROR");return;}
    if(mf_mount(&vol,read_sector,ticks_cb,0,us_blocks)){disconnect("FAT32 REQUIRED");return;}
    int rc=st_mount(&vol,&catalog);
    if(rc!=1){disconnect(rc<0?"DIRECTORY ERROR":"STREAMER FOLDER REQUIRED");return;}
    mounted=1;perf_ready=perf_live=perf_write_ready=perf_write_confirm=0;perf_write_status="READY";perf_live_stats=(up_stats){0};perf_live_result=(up_result){0};status="READY";dirty=1;
}
static int perf_read(void *ctx,uint32_t lba){
    (void)ctx;fm1_wdt_feed();us_lba=~0u;return us_read(lba)||sie_fault?-1:0;
}
static void perf_run(void){
    if(!mounted){mount_usb();if(!mounted)return;}
    if(vol.writing||buffering||preview)return;
    unsigned paused=suspend_performance();perf_ready=0;perf_live=0;
    perf_live_stats=(up_stats){0};perf_live_result=(up_result){0};
    status="USB READ TEST - PLEASE WAIT";probe_status(status);
    uint32_t end=vol.limit<us_blocks?vol.limit:us_blocks;
    int rc=up_run(vol.data_lba,end,0,perf_read,ticks_cb,0,FM1_TICKS_PER_US,&perf_seq);
    if(!rc)rc=up_run(vol.data_lba,end,1,perf_read,ticks_cb,0,FM1_TICKS_PER_US,&perf_multi);
    if(rc==-1){disconnect("USB BENCHMARK FAILED");return;}
    perf_ready=rc==0;status=rc?"USB TEST TOO SLOW":"USB READ TEST COMPLETE";
    /* Do not replay panel/MIDI input held during the exclusive test. */
    uint32_t ie=fm1_icfg();fm1_irq_off();
    for(unsigned i=0;i<7;i++)knob_steps[i]=0;
    play_events=button_events=0;cc_rd=cc_wr;
    fm1_icfg_set(ie);fm1_irq_on();
    resume_performance(paused);dirty=1;
}
static void perf_write_progress(void *ctx,unsigned percent){
    (void)ctx;char msg[]="WRITING TEST 000%";
    msg[13]=(char)('0'+percent/100u);msg[14]=(char)('0'+percent/10u%10u);msg[15]=(char)('0'+percent%10u);
    probe_status(msg);fm1_wdt_feed();
}
static void perf_write_verify(void *ctx,unsigned percent){
    (void)ctx;char msg[]="VERIFYING TEST 000%";
    msg[15]=(char)('0'+percent/100u);msg[16]=(char)('0'+percent/10u%10u);msg[17]=(char)('0'+percent%10u);
    probe_status(msg);fm1_wdt_feed();
}
static void perf_write_run(void){
    perf_write_confirm=0;dirty=1;
    if(!mounted){mount_usb();if(!mounted){perf_write_status="CONNECT USB STICK";return;}}
    if(vol.writing||buffering||preview||record_active)return;
    if(vol.write_failed||sie_fault){perf_write_status="USB ERROR - CHECK STICK";return;}
    if(!us_media_present()){disconnect("USB REMOVED");perf_write_status="USB REMOVED";return;}
    /* Exclusively reuse the recording workspace, never modify an assigned WAV.
       Automatic MIDI preparation after the checked scratch space is released. */
    request_prepare();auto_pending=0;buffering=1;perf_live=0;
    memset(&player,0,sizeof player);
    us_record_link *link=&arena.recording;mf_record *r=&link->pcm.file;
    memset(r,0,sizeof *r);perf_write_ready=0;perf_write_result=(up_write_result){0};
    perf_write_status="RESERVING TEST SPACE";probe_status(perf_write_status);
    int rc=mf_write_begin(&vol,write_sector,sync_usb),verified=0;
    const char *result=rc==MF_WRITE_DIRTY?"USB DIRTY - REPAIR ON PC":"USB WRITE INIT FAILED";
    if(!rc){rc=mf_record_open_scratch(&vol,r,MF_SCRATCH_MAX_BYTES);result=rc==-2?"NO CONTIGUOUS SPACE":"TEST RESERVE FAILED";}
    if(!rc){rc=mf_record_set_deferred(r,us_record_blocks,us_record_readback,link->checksums,SR_MAX_CHECKSUMS,perf_write_verify);result="TEST SETUP FAILED";}
    if(!rc){
        rc=up_write_run(r,link->pcm.ring,ticks_cb,0,FM1_TICKS_PER_US,perf_write_progress,&perf_write_result);
        result="USB WRITE TEST FAILED";
        if(rc>=0){
            /* Verify all complete batches even on a budget-limited test. */
            if(mf_record_discard_verified(r))result="TEST VERIFY FAILED";
            else{verified=1;result=rc?"TIME LIMIT - VERIFIED":"WRITE TEST VERIFIED";}
        }
    }
    /* Unwritten reservations can be released. If any writes were attempted
       without a verified discard, keep the dirty guard and fail closed. */
    if(r->v&&!sie_fault&&!vol.write_failed){
        if(r->size!=44u)vol.write_failed=1;
        else if(mf_record_abort(r))vol.write_failed=1;
    }
    if(vol.writing){
        if(sie_fault){vol.write_failed=1;vol.writing=0;}
        else if(mf_write_end(&vol))verified=0;
    }
    uint32_t ie=fm1_icfg();fm1_irq_off();
    for(unsigned i=0;i<7;i++)knob_steps[i]=0;
    play_events=button_events=0;midi_rd=midi_wr;cc_rd=cc_wr;
    fm1_icfg_set(ie);fm1_irq_on();
    if(sie_fault||vol.write_failed){unsigned bad_verify=r->verify_failed;disconnect("USB ERROR - CHECK STICK ON PC");perf_write_status=bad_verify?"VERIFY FAILED - CHECK STICK":"USB ERROR - CHECK STICK";}
    else{request_prepare();perf_write_ready=verified;perf_write_status=result;}
    dirty=1;
}
static void perf_toggle(void){
    if(!mounted){mount_usb();if(!mounted)return;}
    perf_live^=1u;
    perf_live_stats=(up_stats){0};perf_live_result=(up_result){0};perf_live_at=fm1_ticks();dirty=1;
}
static void perf_service(uint32_t now){
    if(!perf_live)return;
    uint32_t elapsed=now-perf_live_at;
    if(elapsed<1000u*TICKS_MS)return;
    perf_live_result=up_result_of(&perf_live_stats,elapsed/FM1_TICKS_PER_US);
    perf_live_stats=(up_stats){0};perf_live_at=now;
    if(screen==GLO&&glo_page==3)dirty=1;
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
/* Revalidate last published take against the current mounted directory. */
static int record_select_last(void){
    if(!mounted||!record_last.cluster)return 0;
    unsigned paused=suspend_performance();mf_entry folder,file;
    char bank[8];sr_bank_name(bank,record_last_bank);
    unsigned cat=record_last_bank?ST_INSTRUMENTS:ST_SAMPLES;
    int rc=mf_find_dir(&vol,catalog.category[cat],record_last_bank?bank:"RECORDINGS",&folder);
    if(rc==1&&folder.cluster==record_last_folder){
        rc=mf_find_file(&vol,folder.cluster,record_last.name,&file);
        if(rc==1&&(file.cluster!=record_last.cluster||file.size!=record_last.size))rc=0;
    }else if(rc==1)rc=0;
    if(rc==1){
        if(open_category(cat))rc=-1;
        else if((rc=st_list_find(&vol,&folders,folder.cluster,0))==1){
            if(open_files())rc=-1;
            else rc=st_list_find(&vol,&files,file.cluster,file.size);
        }
    }
    if(!rc){record_last=(mf_entry){0};record_last_folder=0;record_status="NO SAVED TAKE";dirty=1;}
    if(rc>=0)resume_performance(paused);
    return rc;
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
static pv_map_ref browser_reference(void){
    const mf_entry *folder=st_selected(&folders);
    return st_reference(category,folder?folder->cluster:0,st_selected(&files));
}
static void save_assignment(void){
    st_track *t=&tracks[active_slot];const mf_entry *folder=st_selected(&folders);
    if(t->mode==ST_MULTI)t->instrument=folder?folder->cluster:0;
    else *current_ref()=browser_reference();
}
/* Resolve only the selected note, independently of the browsing candidate.
   Never scan directories from LCD rendering or audio IRQ. */
static void env_map_lookup(void){
    st_track *t=&tracks[active_slot];env_map_name[0]=0;
    if(t->mode!=ST_MAP||!mounted||!current_ref()->cluster)return;
    pv_map_ref r=*current_ref();
    if(st_ref_equal(r,browser_reference())){
        const mf_entry *e=st_selected(&files);
        if(e){memcpy(env_map_name,e->name,sizeof env_map_name);return;}
    }
    if(preview)request_prepare();
    unsigned paused=suspend_performance();mf_dir d;mf_entry e;
    if(!mf_open_dir(&vol,st_folder(r),&d)){
        int rc;while((rc=mf_next_wav(&d,&e))>0){
            if(e.cluster==r.cluster&&e.size==r.size){memcpy(env_map_name,e.name,sizeof env_map_name);break;}
            fm1_wdt_feed();
        }
    }
    resume_performance(paused);
}
/* ENV applies the highlighted file (or OFF). Confirmation is independent
   of the MIDI status so that even an unchanged assignment is acknowledged. */
static void map_assign_selected(void){
    if(!mounted||buffering){env_assign_feedback="USB NOT READY";dirty=1;return;}
    pv_map_ref selected=browser_reference();
    if(category&&!selected.cluster){env_assign_feedback="SELECT A WAV FIRST";dirty=1;return;}
    if(!st_ref_equal(*current_ref(),selected)){request_prepare();*current_ref()=selected;}
    env_map_lookup();
    env_assign_feedback=selected.cluster?"ASSIGNMENT APPLIED":"ASSIGNMENT CLEARED";dirty=1;
}
static void dismiss_save_result(void){
    if(save_done){save_done=0;ui_clear(186,54);dirty=1;}
}
static int edit_scan(void){
    const mf_entry *entry=st_selected(&files);mf_file f;
    if(!entry||mf_open(&vol,&f,entry))return -1;
    unsigned paused=suspend_performance();
    status="READING WAVEFORM";probe_status(status);
    int rc=se_scan(&editor,mf_read_at,&f);
    if(rc<0){
        if(sie_fault||vol.errors)return -1;
        editor.valid=0;editor.plot_dirty=1;status="WAVEFORM READ ERROR";
    }else status="READY";
    resume_performance(paused);dirty=1;return 0;
}
static int edit_open(void){
    const mf_entry *entry=st_selected(&files);mf_file f;mw_wav w;
    if(!mounted||!entry){status="SELECT WAV IN SEL";return 0;}
    unsigned paused=suspend_performance();
    int rc=mf_open(&vol,&f,entry)||mw_parse(mf_read_at,&f,entry->size,&w)||se_init(&editor,&w);
    if(rc){
        if(sie_fault||vol.errors)return -1;
        editor.valid=0;editor.plot_dirty=1;status="INVALID WAV";
    }else rc=edit_scan();
    resume_performance(paused);return rc;
}
static void chop_bounds(void){
    if(chop.count){
        if(chop_marker>=chop.count)chop_marker=chop.count-1;
        if(chop_slice>=chop.count)chop_slice=chop.count-1;
        if(chop.count<=128u&&chop_base>128u-chop.count)chop_base=128u-chop.count;
    }else chop_marker=chop_slice=0;
    edit_confirm=0;dirty=1;
}
static void chop_reset(void){
    sc_reset(&chop,editor.start,editor.end);chop_marker=chop_slice=0;chop_cursor=editor.start;
    lazy_rd=lazy_wr=lazy_overflow=0;chop_bounds();
}
/* Explicit zero-crossing snap: read a bounded PCM window, no file writes.
   Do not change trim or markers if either read fails. */
static int edit_snap_action(void){
    if(!editor.valid||!mounted)return 0;
    unsigned paused;if(!sel_lock(&paused)){edit_status="STOP SOUND FIRST";dirty=1;return 0;}
    mf_file f;const mf_entry *entry=st_selected(&files);
    int rc=!entry||mf_open(&vol,&f,entry)?-1:se_snap(&editor,edit_page==4,mf_read_at,&f);
    if(rc<0)edit_status="SNAP READ ERROR";
    else if(rc){edit_saved_valid=edit_confirm=0;if(edit_page==0)chop_reset();edit_status="ZERO CROSSINGS SNAPPED";}
    else edit_status="NO CLOSER CROSSING";
    buffering=0;resume_performance(paused);dirty=1;
    return rc<0&&(sie_fault||vol.errors)?-1:0;
}
static void chop_lazy_service(void){
    unsigned w=lazy_wr;
    while(lazy_rd!=w){
        uint32_t frame=lazy_marks[lazy_rd%LAZY_QUEUE];
        __asm__ volatile("" ::: "memory");lazy_rd++;
        if(screen==EDIT&&edit_page==2&&chop_method==SC_LAZY){
            if(sc_add(&chop,frame)){chop_bounds();edit_status="MARK ADDED";}
            else if(chop.count>=sc_capacity(&chop)){edit_status="MARK MEMORY FULL";dirty=1;}
        }
    }
    if(lazy_overflow){lazy_overflow=0;edit_status="MARK INPUT OVERRUN";dirty=1;}
}
static uint32_t chop_move_cursor(uint32_t frame,int delta){
    uint32_t step=editor.span/SE_COLS;if(!step)step=1;
    uint32_t n=delta<0?0u-(unsigned)delta:(unsigned)delta;
    uint32_t room=delta<0?frame-editor.start:editor.end-frame;
    if(n>room/step)return delta<0?editor.start:editor.end;
    return delta<0?frame-n*step:frame+n*step;
}
static int chop_generate(void){
    if(!editor.valid)return 0;
    if(preview)request_prepare();
    edit_confirm=0;
    if(chop_method==SC_MANUAL){
        int at=sc_add(&chop,chop_cursor);
        if(at){chop_marker=(unsigned)at;edit_status="MARK ADDED";}
        else edit_status=chop.count>=sc_capacity(&chop)?"MARK MEMORY FULL":"MARK MUST BE INSIDE SLICE";
    }else if(chop_method==SC_EQUAL){
        if(chop_equal_count>editor.end-editor.start)edit_status="SOURCE TOO SHORT";
        else if(chop_equal_count>sc_capacity(&chop))edit_status="MARK MEMORY FULL";
        else {sc_reset(&chop,editor.start,editor.end);sc_equal(&chop,chop_equal_count);chop_marker=0;edit_status="EQUAL SLICES READY";}
    }else if(chop_method==SC_LAZY){
        chop_reset();edit_status="PLAY THEN PRESS KEYS";
    }else{
        const mf_entry *entry=st_selected(&files);mf_file f;
        request_prepare();auto_pending=0;buffering=1;
        edit_status="DETECTING SLICES";probe_status(edit_status);
        int rc=!entry||mf_open(&vol,&f,entry)?-1:sc_detect_gap(&chop,&editor,mf_read_at,&f,chop_method,sr_level(chop_threshold),chop_gap,arena.chop_scratch,sizeof(arena.chop_scratch)/sizeof(uint32_t));
        buffering=0;
        if(rc<0&&(vol.errors||sie_fault))return -1;
        edit_status=rc==SC_NO_SPACE?"MARK MEMORY FULL - NO CHANGE":rc<0?"DETECTION FAILED":rc==0?"NO SOUND DETECTED":"DETECTED SLICES READY";
        if(rc>0){chop_marker=0;chop_cursor=chop.edge[0];}
        request_prepare();
    }
    chop_bounds();return 0;
}
static void record_wifi_ready(void){
    if(!mounted){record_status="CONNECT USB STICK";dirty=1;return;}
    request_prepare();auto_pending=0;buffering=1;
    record_status="STARTING WIFI";ui_draw();
    int rc=wifi_start();
    request_prepare();
    record_status=rc?(vol.write_failed?"USB ERROR - CHECK STICK":wifi_fault?"WIFI UNAVAILABLE":"WIFI.KEY ERROR - CHECK USB"):"WIFI READY";
    dirty=1;
}
/* playing is the armed MIDI state, not a voice count. Test actual
   active voices and queued note events under the audio IRQ mask, then
   exclude the producer before any library read or write. */
static int sel_quiet(void){
    return !take_active()&&!sequence_transport.running&&!sequence_transport.armed&&sel_usb_idle(buffering,record_active,preview,pv_active(&player),midi_wr!=midi_rd||pv_pending(&player),abuf,2u*HALF_WORDS);
}
static int sel_lock(unsigned *paused){
    uint32_t ie=fm1_icfg();fm1_irq_off();
    if(!sel_quiet()){fm1_icfg_set(ie);fm1_irq_on();return 0;}
    *paused=render_gate==1u;
    if(*paused)close_gate();
    buffering=1;
    fm1_icfg_set(ie);fm1_irq_on();return 1;
}
static void sel_busy(void){sel_status="STOP SOUND FIRST";sel_warning=1;dirty=1;}
static int sel_refresh(void){
    unsigned paused;
    if(!sel_lock(&paused)){sel_refresh_pending=1;sel_busy();return 0;}
    int rc=sb_refresh(&vol,&catalog,&sel_tree);
    buffering=0;resume_performance(paused);
    sel_refresh_pending=0;sel_status=0;sel_warning=0;dirty=1;return rc;
}
static int enter_screen(unsigned s){
    if(take_active()&&s!=SEQ&&s!=FX&&s!=GLO&&s!=ARP){take_status="STOP TAKE FIRST";dirty=1;return 0;}
    if(s==EDIT&&take_work){if(take_dirty){status="SAVE / CLOSE TAKE FIRST";dirty=1;return 0;}take_release();}
    if(s==EDIT&&screen==EDIT)return 0;
    if(screen==SEL&&s==EDIT&&(sel_modal||!sel_quiet()||sel_refresh_pending)){sel_busy();return 0;}
    unsigned old_screen=screen;
    if(old_screen==SEL&&s!=SEL){sel_modal=sel_clip_op=sel_refresh_pending=0;sel_status=0;}
    if(s==SEL&&sel_modal)ui_modal_clear(38,184);
    env_assign_feedback=0;sequence_drag=sequence_delete_pending=0;sequence_export_confirm=pattern_confirm=song_confirm=song_assign=0;scene_confirm=scene_assign=0;if(!song_run&&!scene_mode)pattern_loading=0;
    play_events=0;perf_write_confirm=0; /* Do not apply a pending PLAY to a different page. */
    if(preview)request_prepare();
    unsigned from_rec=0;
    if(old_screen==REC&&record_last.cluster&&(s==EDIT||s==ENV)){
        if(s==ENV&&tracks[active_slot].mode==ST_MULTI&&!record_last_bank){record_status="SELECT MAP/CLASSIC TRACK";dirty=1;return 0;}
        int rc=record_select_last();if(rc<0)return -1;from_rec=rc==1;
    }
    if(old_screen==REC&&s!=REC)wifi_stop();
    dismiss_save_result();if(s!=LFO){rec_delete=0;if(rec_wait==1||(rec_wait==2&&s!=FX&&s!=GLO))rec_wait=0;}screen=s;env_page=0;calibration=about=hold_armed=0;song_routes();
    ui_edit_mode_set(s==EDIT);
    panel_page_led=LED_BIT(s==HOME?LED_HOME:s==ARP?LED_ARP:s==SEQ?LED_SEQ:s==SEL?LED_SEL:s==ENV?LED_ENV:s==GLO?LED_GLO:s==FX?LED_FX:s==LFO?LED_LFO:s==REC?LED_REC:s==EDIT?LED_EDIT:LED_SAVE);dirty=1;
    if(s==EDIT){
        tools_release();
        edit_page=edit_confirm=edit_saved_valid=edit_cursor=0;se_defaults(&edit_params);
        chop_method=SC_MANUAL;chop_target=chop_multi=0;sc_reset(&chop,0,0);lazy_rd=lazy_wr=lazy_overflow=0;
        edit_status="READY";editor.plot_dirty=1;
        if(old_screen!=SEL&&old_screen!=ENV&&!from_rec){status=edit_status="SELECT WAV IN SEL";return 0;}
        if(old_screen==SEL){
            const sb_row *r=sb_selected(&sel_tree);memset(&files,0,sizeof files);
            if(r&&!(r->flags&SB_DIR)){files.parent=r->parent;files.count=1;files.row[0]=r->entry;}
        }
        int rc=edit_open();if(!editor.valid)edit_status=status;else {chop_reset();edit_cursor=editor.start;}return rc;
    }
    if(s==ARP){auto_confirm=0;if(auto_page==2)take_auto_focus();else automation_pick();return 0;}
    if(s==SEQ&&seq_page==2)sequence_focus();else if(s==SEQ&&seq_page==AUTO_PAGE)automation_pick();else if(s==SEQ&&seq_page>=2)sequence_pick();
    if(s==SEQ&&seq_page==8&&!scene_indexed)scene_prepare();
    if(s==SEQ){if(seq_page==5)song_browser_row=SG_ROWS;if(!mounted)mount_usb();if(seq_page==TAKE_ARR_PAGE)take_arr_focus();if(seq_page==4&&!pattern_initialized)pattern_refresh();if(seq_page==6&&!song_indexed)song_prepare();if(seq_page==7&&!song_files_ready)song_file_refresh();if(seq_page==10&&!scene_files_ready)scene_file_refresh();return 0;}
    if(s==GLO&&take_active()){glo_page=1;return 0;}
    if(s==LFO||s==HOME||s==FX||(s==GLO&&rec_wait==2&&!mounted))return 0;
    if(!mounted)mount_usb();
    if(s==REC){
        record_seconds=record_meter=0;memset(&record_diag,0,sizeof record_diag);
        record_status=!mounted?"CONNECT USB STICK":!us_devices.audio.ep?"CONNECT USB AUDIO":"READY";
        if(mounted&&(record_source||us_devices.audio.ep)){
            unsigned paused=suspend_performance();mf_entry e;
            memcpy(record_name,"rec001.wav",11);
            int rc=catalog.category[ST_SAMPLES]?mf_find_dir(&vol,catalog.category[ST_SAMPLES],"RECORDINGS",&e):0;
            if(rc==1)rc=sr_next_name(&vol,e.cluster,record_name);
            if(rc<0)record_status="RECORDINGS FOLDER ERROR";
            if(record_last.cluster)memcpy(record_name,record_last.name,sizeof record_name);
            resume_performance(paused);
        }
        if(record_source)record_wifi_ready();
        return 0;
    }
    if(s==ENV&&from_rec){env_map_lookup();return 0;}
    if(!mounted||s==GLO)return 0;
    if(screen==SEL){sel_modal=0;sel_status=0;return sel_refresh();}
    unsigned paused=suspend_performance();int rc=0;
    if(screen==ENV){
        uint32_t old=tracks[active_slot].instrument;
        rc=recall_env();if(!rc)env_map_lookup();
        if(!rc&&old!=tracks[active_slot].instrument)request_prepare();
    }else if(screen==SAVE){
        save_op=project_name[0]?1:0;save_char=save_confirm=0;
        rc=st_list_open(&vol,&folders,catalog.category[ST_PROJECTS],1);
    }
    if(!rc)resume_performance(paused);
    return rc;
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
    if(save_op==0&&k[3]){
        int target=(int)folders.selected+k[3];
        unsigned paused=folders.count&&(target<0||(unsigned)target>=folders.count)?suspend_performance():0;
        if(st_list_move(&vol,&folders,k[3]))return -1;
        resume_performance(paused);save_confirm=0;dirty=1;
    }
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
static unsigned sequence_busy(void){return sequence_transport.running||sequence_transport.armed;}
static void sequence_focus(void){
    sequence_note=sq_first_note(&sequence_bank,sequence_pattern,active_slot,60);sequence_pick();
}
static void sequence_pick(void){
    unsigned len=sequence_bank.length[sequence_pattern][active_slot];
    if(sequence_step>=len)sequence_step=len-1u;
    unsigned onset;
    const sq_note *n=sq_cover(&sequence_bank,sequence_pattern,active_slot,sequence_step,sequence_note,&onset);
    if(n){sequence_velocity=n->velocity;sequence_duration=n->duration;}
}
static unsigned sequence_insert(void){
    unsigned changed=0,start=sequence_step;
    const sq_note *n=sq_cover(&sequence_bank,sequence_pattern,active_slot,sequence_step,sequence_note,&start);
    if(!n){
        unsigned len=sequence_bank.length[sequence_pattern][active_slot];
        unsigned dur=sequence_duration;if(dur>len-start)dur=len-start;
        if(sq_put(&sequence_bank,sequence_pattern,active_slot,start,sequence_note,sequence_velocity,dur)!=1){sequence_status="PATTERN MEMORY FULL";return 0;}
        pattern_dirty|=1u<<sequence_pattern;sequence_duration=dur;changed=1;
    }else{sequence_velocity=n->velocity;sequence_duration=n->duration;}
    sequence_drag=1;sequence_drag_start=start;sequence_status="NOTE SET // HOLD OCT+ K1: EXTEND";return changed;
}
static void sequence_knobs(const int32_t k[7]){
    if(scene_mode){sequence_status="STOP SCENE FIRST";dirty=1;return;}
    sequence_export_confirm=0;
    if(song_run){sequence_status="STOP SONG FIRST";dirty=1;return;}
    if(pattern_loading){sequence_status="LOADING PATTERN";dirty=1;return;}
    unsigned changed=0,history=0;
    if(!sequence_busy()&&((seq_page==2&&(k[2]||k[3]||(k[0]&&(stable&NEXT))))||(seq_page==3&&k[1]&&!k[0])))history=tools_begin();
    if(seq_page==2&&(k[0]||k[1]||k[4]||k[6])){sequence_step_route=0;tools_flush_step();step_history_session=0;}
    if(seq_page==3&&k[2]&&!sequence_record&&sequence_busy()&&clamped(sequence_step_keys?1u:0u,k[2],3u)==2u)tools_record_begin();
    uint32_t ie=fm1_icfg();fm1_irq_off();
    unsigned old=sequence_pattern,track=active_slot;
    if(seq_page==2){
        if(!(stable&NEXT))sequence_drag=0;
        if(k[6]){active_slot=clamped(active_slot,k[6],PV_TRACKS-1u);sequence_drag=0;if(track!=active_slot)sequence_focus();}
        if(k[2]||k[3])sequence_drag=0;
        if(k[1]){sequence_note=clamped(sequence_note,k[1],127);sequence_drag=0;}
        unsigned len=sequence_bank.length[sequence_pattern][active_slot];
        if(sequence_step>=len)sequence_step=len-1u;
        if(k[4]){
            unsigned page=clamped(sequence_step/16u,k[4]>0?1:-1,(len-1u)/16u);
            sequence_step=page*16u+sequence_step%16u;if(sequence_step>=len)sequence_step=len-1u;
            sequence_drag=0;
        }
        sequence_pick();
        if(k[0]){
            if((stable&NEXT)&&!sequence_busy()){
                if(!sequence_drag){changed|=sequence_insert();button_events&=~NEXT;}
                if(sequence_drag){
                    unsigned start=sequence_drag_start;
                    const sq_note *n=sq_get(&sequence_bank,sequence_pattern,active_slot,start,sequence_note);
                    if(n){
                        unsigned end=clamped(start+n->duration-1u,k[0],len-1u);if(end<start)end=start;
                        unsigned duration=end-start+1u;
                        if(sq_put(&sequence_bank,sequence_pattern,active_slot,start,sequence_note,n->velocity,duration)==1){
                            sequence_step=end;sequence_duration=duration;pattern_dirty|=1u<<sequence_pattern;changed=1;
                        }
                    }
                }
            }else{sequence_step=clamped(sequence_step,k[0],len-1u);sequence_pick();}
        }
        unsigned start=sequence_step;
        const sq_note *n=sq_cover(&sequence_bank,sequence_pattern,active_slot,sequence_step,sequence_note,&start);
        if(k[2]||k[3]){
            if(n&&sequence_busy())sequence_status="STOP TO EDIT NOTE";
            else{
                unsigned v=1u+clamped(sequence_velocity-1u,k[2],126),d=1u+clamped(sequence_duration-1u,k[3],SQ_STEPS-1u);
                if((k[3]||!n)&&d>len-start)d=len-start;
                if(n&&(v!=n->velocity||d!=n->duration)){if(sq_put(&sequence_bank,sequence_pattern,active_slot,start,sequence_note,v,d)==1){pattern_dirty|=1u<<sequence_pattern;changed=1;}}
                sequence_velocity=v;sequence_duration=d;
            }
        }
    }else{
        if(k[0]&&(sequence_transport.count_in||sequence_record==2u||auto_mode==1)){sequence_status="CANCEL COUNT-IN TO CHANGE PATTERN";}
        else if(k[0]){
            unsigned p=sequence_pattern;
            do {unsigned next=clamped(p,k[0]>0?1:-1,SQ_PATTERNS-1u);if(next==p)break;p=next;
                if(pattern_cache[p].parent||(pattern_dirty&(1u<<p))){sequence_pattern=p;break;}
            }while(1);
        }
        if(k[4])active_slot=clamped(active_slot,k[4],PV_TRACKS-1u);
        if(old!=sequence_pattern&&sequence_busy())sq_request(&sequence_transport,sequence_pattern,musical_bar(),0,0);
        if(old!=sequence_pattern||track!=active_slot)sequence_focus();
        if(k[1]){
            if(sequence_busy())sequence_status="STOP TO EDIT LENGTH";
            else{unsigned len=1u+clamped(sequence_bank.length[sequence_pattern][active_slot]-1u,k[1],SQ_STEPS-1u);
                if(len!=sequence_bank.length[sequence_pattern][active_slot]){sq_length(&sequence_bank,sequence_pattern,active_slot,len);pattern_dirty|=1u<<sequence_pattern;changed=1;}sequence_pick();}
        }
        if(k[2]&&(sequence_transport.count_in||sequence_transport.replace_armed)){sequence_status="PLAY: CANCEL COUNT-IN";}
        else if(k[2]){
            unsigned current=sequence_record?sequence_record+1u:sequence_step_keys?1u:0u,mode=clamped(current,k[2],3u);
            if((mode==3u||current==3u)&&sequence_busy())sequence_status="STOP TO CHANGE REPLACE";
            else{
                if(mode<2u&&sequence_record){sq_record_finish(&sequence_bank,&sequence_transport,&sequence_capture,0);sequence_revision++;}
                sequence_record=mode>=2u?mode-1u:0u;sequence_step_keys=mode==1u;
            }
        }
        if(k[3]){macros.bpm=(uint8_t)(40u+clamped(macros.bpm-40u,k[3],200));effects.bpm=macros.bpm;pv_set_bpm(&player,macros.bpm);}
    }
    fm1_icfg_set(ie);fm1_irq_on();
    if(old!=sequence_pattern)tools_forget();
    else if(changed&&history){sqe_commit(sequence_tools);step_history_session=0;}
    dirty=1;
}
static void sequence_edit(unsigned b){
    if(scene_mode){sequence_status="STOP SCENE FIRST";dirty=1;return;}
    if(pattern_loading||song_run)return;
    unsigned history=!sequence_busy()&&tools_begin(),changed=0;
    uint32_t ie=fm1_icfg();fm1_irq_off();sequence_pick();
    if(sequence_busy())sequence_status="STOP TO EDIT NOTES";
    else if(b&NEXT)changed=sequence_insert();
    else if(b&KEY_DELETE_STEP){
        unsigned p=sequence_pattern,t=active_slot,s=sequence_step;
        while(sequence_bank.head[p][t][s]&&sequence_bank.event[sequence_bank.head[p][t][s]-1u].note<128u){unsigned note=sequence_bank.event[sequence_bank.head[p][t][s]-1u].note;sq_remove(&sequence_bank,p,t,s,note);pattern_dirty|=1u<<p;changed=1;}
        sequence_drag=0;sequence_status="STEP CLEARED";
    }else if(b&PREV){
        unsigned start=sequence_step;const sq_note *n=sq_cover(&sequence_bank,sequence_pattern,active_slot,sequence_step,sequence_note,&start);
        int rc=n?sq_remove(&sequence_bank,sequence_pattern,active_slot,start,sequence_note):0;
        if(rc>0){pattern_dirty|=1u<<sequence_pattern;changed=1;}
        sequence_drag=0;sequence_status=rc>0?"NOTE REMOVED":"NO NOTE HERE";
    }
    fm1_icfg_set(ie);fm1_irq_on();
    if(changed&&history){sqe_commit(sequence_tools);step_history_session=0;}dirty=1;
}
static void sequence_export(unsigned b){
    if(b&PREV){sequence_export_confirm=0;sequence_status="EXPORT CANCELLED";dirty=1;return;}
    if(!mounted||!project_name[0]){sequence_status="SAVE PROJECT FIRST";dirty=1;return;}
    if(!sel_quiet()){sequence_export_confirm=0;sequence_status="STOP SOUND FIRST";dirty=1;return;}
    if(!sequence_export_confirm){sequence_export_confirm=1;sequence_status="OCT+ AGAIN: EXPORT MIDI";dirty=1;return;}
    if(dirty)return;
    unsigned paused;if(!sel_lock(&paused)){sequence_status="STOP SOUND FIRST";dirty=1;return;}
    sequence_export_confirm=0;request_prepare();auto_pending=0;buffering=1;perf_live=0;
    memset(&player,0,sizeof player);vol.errors=0;
    uint8_t ch[SQ_TRACKS];for(unsigned t=0;t<SQ_TRACKS;t++)ch[t]=tracks[t].channel;
    probe_status("EXPORTING MIDI");
    int rc=sp_export_midi_meter(&vol,&catalog,project_name,&sequence_bank,sequence_pattern,macros.bpm,macros.meter_beats,macros.meter_unit,ch,
        (uint8_t*)&arena,sizeof arena,write_sector,sync_usb,sequence_filename);
    sequence_status=rc?(vol.write_failed?"USB ERROR - REPAIR ON PC":"MIDI EXPORT FAILED"):sequence_filename;
    request_prepare();
}
/* USB pattern browser: bounded RAM windows, idle scans/writes, one
 * sector per foreground service when loading an already indexed entry. */
static const mf_entry *pattern_selected(const mp_list *l){return l->count?&l->row[l->selected]:0;}
static void pattern_reset(void){
    take_release();tools_release();auto_clear_pattern=SQ_PATTERNS;
    memset(pattern_cache,0,sizeof pattern_cache);memset(&pattern_banks,0,sizeof pattern_banks);memset(&pattern_files,0,sizeof pattern_files);
    pattern_dirty=pattern_loading=pattern_initialized=pattern_confirm=pattern_root=pattern_age=0;pattern_op=MP_NEW;sequence_step_keys=sequence_step_route=0;scene_reset();song_reset();
    for(unsigned p=0;p<SQ_PATTERNS;p++){
        if(sequence_bank.used[p])pattern_dirty|=1u<<p;
        for(unsigned t=0;t<SQ_TRACKS;t++)if(sequence_bank.length[p][t]!=16)pattern_dirty|=1u<<p;
    }
}
static int pattern_equal(const pattern_slot *s,uint32_t parent,const mf_entry *e){
    return s->parent==parent&&s->file.cluster==e->cluster&&s->file.size==e->size&&!strcmp(s->file.name,e->name);
}
static void pattern_select_slot(unsigned p){
    if(p!=sequence_pattern)tools_forget();
    uint32_t ie=fm1_icfg();fm1_irq_off();
    sequence_pattern=p;pattern_cache[p].age=++pattern_age;sequence_focus();
    if(sequence_busy()&&!scene_mode)sq_request(&sequence_transport,p,musical_bar(),0,0);
    fm1_icfg_set(ie);fm1_irq_on();dirty=1;
}
static int pattern_protected(unsigned p){
    return p==sequence_pattern||(pattern_dirty&(1u<<p))||(!sequence_transport.scene&&((sequence_transport.running&&p==sequence_transport.pattern)||(sequence_transport.armed&&p==sequence_transport.queued)));
}
static int pattern_victim(void){
    int pick=-1;
    for(unsigned p=0;p<SQ_PATTERNS;p++)if(!pattern_protected(p)&&
        (pick<0||pattern_cache[p].age<pattern_cache[pick].age))pick=(int)p;
    return pick;
}
static int pattern_refresh_locked(void){
    mf_entry project,root;pattern_root=0;
    if(!project_name[0]||mf_find_dir(&vol,catalog.category[ST_PROJECTS],project_name,&project)!=1)return -1;
    int rc=mf_find_dir(&vol,project.cluster,"PATTERNS",&root);if(rc<0)return -1;
    pattern_root=rc?root.cluster:0;
    if(mp_list_scan(&vol,&pattern_banks,pattern_root,1,0))return -1;
    const mf_entry *bank=pattern_selected(&pattern_banks);
    if(mp_list_scan(&vol,&pattern_files,bank?bank->cluster:0,0,0))return -1;
    pattern_initialized=1;return 0;
}
static void pattern_refresh(void){
    if(!mounted||!project_name[0]){sequence_status="SAVE PROJECT FIRST";return;}
    unsigned paused;if(!sel_lock(&paused)){sequence_status="STOP SOUND TO BROWSE";return;}
    sequence_status=pattern_refresh_locked()?"PATTERN LIST ERROR":"BANKS READY";
    buffering=0;resume_performance(paused);dirty=1;
}
static int pattern_move_locked(mp_list *l,int delta){
    if(!l->total)return 0;
    uint32_t at=l->first+l->selected;
    if(delta<0){if(at)at--;}else if(at+1u<l->total)at++;
    if(at>=l->first&&at-l->first<l->count){l->selected=at-l->first;return 0;}
    if(mp_list_scan(&vol,l,l->parent,l->dirs,(at/MP_ROWS)*MP_ROWS))return -1;
    if(at-l->first>=l->count)return -1;
    l->selected=at-l->first;return 0;
}
/* Shared in-page pattern browsing; all disk access holds the quiet gate.
 * No second directory cache and no scan while the encoder is stationary. */
static int pattern_browse_locked(int bank_delta,int file_delta){
    if(!pattern_initialized&&pattern_refresh_locked())return -1;
    if(bank_delta){
        if(pattern_move_locked(&pattern_banks,bank_delta))return -1;
        const mf_entry *b=pattern_selected(&pattern_banks);
        uint32_t parent=b?b->cluster:0;
        if(parent!=pattern_files.parent&&mp_list_scan(&vol,&pattern_files,parent,0,0))return -1;
    }else if(file_delta&&pattern_move_locked(&pattern_files,file_delta))return -1;
    return 0;
}
static int pattern_focus_ref_locked(const char *bank,const char *name){
    if(!pattern_initialized&&pattern_refresh_locked())return -1;
    const mf_entry *b=pattern_selected(&pattern_banks);
    if(!b||strcmp(b->name,bank)){
        mf_entry found;if(!pattern_root||mf_find_dir(&vol,pattern_root,bank,&found)!=1||mp_list_focus(&vol,&pattern_banks,found.cluster)||mp_list_scan(&vol,&pattern_files,found.cluster,0,0))return -1;
    }
    char file[13];if(mp_name(name,file))return -1;
    for(unsigned i=0;i<pattern_files.count;i++)if(!strcmp(file,pattern_files.row[i].name)){pattern_files.selected=i;return 0;}
    mf_entry found;if(mf_find_file(&vol,pattern_files.parent,file,&found)!=1)return -1;
    return mp_list_focus(&vol,&pattern_files,found.cluster);
}
static unsigned pattern_steps_locked(const mf_entry *e){
    mf_file f;if(!e||e->size<16u||e->size>MP_WIRE_MAX||mf_open(&vol,&f,e)||mf_read_at(&f,0,pattern_wire,e->size)||mp_validate(pattern_wire,e->size)<0)return 0;
    unsigned steps=1;for(unsigned t=0;t<SQ_TRACKS;t++)if(pattern_wire[4+t]>steps)steps=pattern_wire[4+t];
    return steps;
}
static void pattern_name_edit(int delta){
    static const char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_- ";
    char name[9];unsigned i=0;while(i<8&&pattern_name[i]){name[i]=pattern_name[i];i++;}
    while(i<8)name[i++]=' ';
    name[8]=0;unsigned a=0;while(a<38&&alphabet[a]!=name[pattern_char])a++;
    int x=(int)a+delta;while(x<0)x+=39;name[pattern_char]=alphabet[x%39];i=8;while(i&&name[i-1]==' ')i--;name[i]=0;memcpy(pattern_name,name,9);
}
static void pattern_knobs(const int32_t k[7]){
    if(pattern_loading){sequence_status="LOADING PATTERN";return;}
    if(k[2]){pattern_op=clamped(pattern_op,k[2],MP_OPS-1);pattern_confirm=0;dirty=1;}
    if(pattern_confirm==1){
        if(k[3]){pattern_name_edit(k[3]);dirty=1;}
        if(k[4]){pattern_char=clamped(pattern_char,k[4],7);dirty=1;}
        return;
    }
    if(!k[0]&&!k[1])return;
    pattern_confirm=0;
    /* Cached file selection during playback does not scan the directory. */
    if(!k[0]&&k[1]&&pattern_files.count){
        int next=(int)pattern_files.selected+(k[1]<0?-1:1);
        if(next>=0&&(unsigned)next<pattern_files.count){pattern_files.selected=(unsigned)next;dirty=1;return;}
    }
    unsigned paused;if(!sel_lock(&paused)){sequence_status="STOP SOUND TO BROWSE";dirty=1;return;}
    int rc=0;
    if(!pattern_initialized)rc=pattern_refresh_locked();
    if(!rc&&k[0]){
        rc=pattern_move_locked(&pattern_banks,k[0]);const mf_entry *bank=pattern_selected(&pattern_banks);
        if(!rc)rc=mp_list_scan(&vol,&pattern_files,bank?bank->cluster:0,0,0);
    }else if(!rc&&k[1])rc=pattern_move_locked(&pattern_files,k[1]);
    sequence_status=rc?"PATTERN LIST ERROR":"BANKS READY";
    buffering=0;resume_performance(paused);dirty=1;
}
static int pattern_fetch(uint32_t parent,const mf_entry *e,unsigned kind){
    if(!e||!parent||sequence_record)return -2;
    for(unsigned p=0;p<SQ_PATTERNS;p++)if(pattern_equal(&pattern_cache[p],parent,e)){
        pattern_cache[p].age=++pattern_age;return (int)p;
    }
    int p=pattern_victim();if(p<0){sequence_status="SAVE PATTERNS FIRST";return -2;}
    if(e->size<16||e->size>MP_WIRE_MAX||mf_open(&vol,&pattern_reader,e)){sequence_status="INVALID PATTERN FILE";return -2;}
    pattern_target=(unsigned)p;pattern_target_parent=parent;pattern_offset=0;pattern_loading=1;pattern_load_kind=kind;
    sequence_status="LOADING PATTERN";return -1;
}
static void pattern_load(void){
    if(song_run){sequence_status="STOP SONG FIRST";return;}
    const mf_entry *e=pattern_selected(&pattern_files);
    if(!e){sequence_status="SELECT PATTERN";return;}
    if(sequence_record){sequence_status="TURN REC OFF FIRST";return;}
    int p=pattern_fetch(pattern_files.parent,e,0);
    if(p>=0){pattern_select_slot((unsigned)p);sequence_status="PATTERN READY";}
}
static void pattern_service(void){
    if(!pattern_loading||!mounted||buffering||record_active||preview||sequence_record||pending_stop)return;
    if(playing&&!pv_headroom(&player))return;
    uint32_t size=pattern_reader.entry.size;
    if(pattern_offset<size){
        int seek=mf_seek_step(&pattern_reader,pattern_offset,1);
        if(seek<0){pattern_loading=0;song_load_failed();sequence_status="PATTERN READ ERROR";dirty=1;return;}
        if(seek>0)return;
        uint32_t n=size-pattern_offset;if(n>512)n=512;
        if(mf_read_at(&pattern_reader,pattern_offset,pattern_wire+pattern_offset,n)){pattern_loading=0;song_load_failed();sequence_status="PATTERN READ ERROR";dirty=1;return;}
        pattern_offset+=n;return;
    }
    if(pattern_load_kind==3||pattern_load_kind==TAKE_LOAD_SCENE){pattern_loading=0;if(pattern_load_kind==3)scene_loaded();else take_lane_loaded();return;}
    int n=mp_validate(pattern_wire,size);
    if(n<0){pattern_loading=0;song_load_failed();sequence_status="INVALID PATTERN FILE";dirty=1;return;}
    /* Never evict sounding, queued, selected or unsaved patterns. The
       recorder is disabled during load; IRQ only reads other slots. */
    unsigned p=pattern_target;
    while((unsigned)n>SQ_POOL_EVENTS-sequence_bank.count+sequence_bank.used[p]){
        int victim=-1;for(unsigned i=0;i<SQ_PATTERNS;i++)if(i!=p&&!pattern_protected(i)&&sequence_bank.used[i]&&(victim<0||pattern_cache[i].age<pattern_cache[victim].age))victim=(int)i;
        if(victim<0){pattern_loading=0;song_load_failed();sequence_status="SAVE PATTERNS FIRST";dirty=1;return;}
        mp_clear(&sequence_bank,(unsigned)victim);memset(&pattern_cache[victim],0,sizeof pattern_cache[0]);
    }
    if(pattern_protected(p)||mp_decode(&sequence_bank,p,pattern_wire,size)){pattern_loading=0;song_load_failed();sequence_status="PATTERN CACHE FULL";dirty=1;return;}
    pattern_cache[p]=(pattern_slot){pattern_reader.entry,pattern_target_parent,++pattern_age};
    pattern_loading=0;if(!pattern_load_kind)pattern_select_slot(p);else if(pattern_load_kind==TAKE_LOAD_SONG)take_loaded(p,pattern_load_kind);else song_loaded(p,pattern_load_kind);sequence_status="PATTERN READY";dirty=1;
}
static void pattern_action(unsigned b){
    dirty=1;if(song_run||scene_mode){sequence_status="STOP SONG/SCENE FIRST";return;}if(b&PREV){pattern_confirm=pattern_loading=0;sequence_status="CANCELLED";return;}
    if(pattern_loading)return;
    if(pattern_op==MP_NEW){
        if(sequence_busy()||sequence_record){sequence_status="STOP SEQ / REC FIRST";return;}
        int p=pattern_victim();if(p<0){sequence_status="SAVE PATTERNS FIRST";return;}
        uint32_t ie=fm1_icfg();fm1_irq_off();mp_clear(&sequence_bank,(unsigned)p);
        unsigned len=musical_bar();if(len>SQ_STEPS)len=SQ_STEPS;
        for(unsigned t=0;t<SQ_TRACKS;t++)sq_length(&sequence_bank,(unsigned)p,t,len);
        memset(&pattern_cache[p],0,sizeof pattern_cache[0]);pattern_dirty|=1u<<(unsigned)p;fm1_icfg_set(ie);fm1_irq_on();
        pattern_select_slot((unsigned)p);sequence_step=sequence_drag=pattern_confirm=0;seq_page=2;song_routes();sequence_status="NEW PATTERN // OCT+: ADD";return;
    }
    if(pattern_op==MP_CLEAR_RAM){
        if(sequence_busy()||sequence_record){sequence_status="STOP SEQ / REC FIRST";return;}
        if(!pattern_confirm){pattern_confirm=2;sequence_status="CLEAR WORKING PATTERN? OCT+ YES";return;}
        tools_forget();
        uint32_t ie=fm1_icfg();fm1_irq_off();mp_clear(&sequence_bank,sequence_pattern);memset(&pattern_cache[sequence_pattern],0,sizeof pattern_cache[0]);pattern_dirty&=~(1u<<sequence_pattern);
        sequence_step=sequence_drag=pattern_confirm=0;sequence_pick();fm1_icfg_set(ie);fm1_irq_on();sequence_status="WORKING PATTERN CLEARED";return;
    }
    if(!mounted||!project_name[0]){sequence_status="SAVE PROJECT FIRST";return;}
    if(!pattern_initialized){pattern_refresh();if(!pattern_initialized)return;}
    if(pattern_op==MP_REFRESH){pattern_refresh();return;}
    if(pattern_op==MP_LOAD){pattern_load();return;}
    if(!sel_quiet()){pattern_confirm=0;sequence_status="STOP SOUND FIRST";return;}
    const mf_entry *bank=pattern_selected(&pattern_banks),*e=pattern_selected(&pattern_files);
    if(pattern_op!=MP_BANK_NEW&&!bank){sequence_status="CREATE BANK FIRST";return;}
    if((pattern_op==MP_RENAME||pattern_op==MP_DELETE)&&!e){sequence_status="SELECT PATTERN";return;}
    pattern_slot *slot=&pattern_cache[sequence_pattern];
    int replace=pattern_op==MP_SAVE&&slot->parent==pattern_files.parent&&slot->file.cluster;
    if(!pattern_confirm){
        pattern_char=0;memset(pattern_name,0,sizeof pattern_name);
        if(pattern_op==MP_BANK_NEW)memcpy(pattern_name,"BANK001",8);
        else if(pattern_op==MP_RENAME){unsigned len=(unsigned)strlen(e->name)-4u;memcpy(pattern_name,e->name,len);}
        else if(!replace&&pattern_op!=MP_DELETE){if(mp_generic(pattern_files.highest,pattern_name)){sequence_status="ENTER CUSTOM NAME";memcpy(pattern_name,"PATTERN",8);}}
        pattern_confirm=(replace||pattern_op==MP_DELETE)?2:1;
        sequence_status=pattern_confirm==1?"EDIT NAME // OCT+ CONFIRM":"OCT+ AGAIN TO CONFIRM";return;
    }
    unsigned paused;if(!sel_lock(&paused)){sequence_status="STOP SOUND FIRST";return;}
    int rc=-1;char filename[13];mf_entry saved={0},project,root;
    unsigned op=pattern_op;pattern_confirm=0;
    if(mf_write_begin(&vol,write_sector,sync_usb)==0){
        if(op==MP_BANK_NEW){
            unsigned kind;
            if(sp_name_ok(pattern_name)&&mf_find_dir(&vol,catalog.category[ST_PROJECTS],project_name,&project)==1&&
               !mf_mkdir(&vol,project.cluster,"PATTERNS",&root)&&mf_mut_find(&vol,root.cluster,pattern_name,&saved,&kind)==0)
                rc=mf_mkdir(&vol,root.cluster,pattern_name,&saved);
        }else if(op==MP_RENAME||op==MP_DELETE){
            /* Do not destroy a disk identity held by unsaved RAM edits. */
            unsigned locked=0;for(unsigned p=0;p<SQ_PATTERNS;p++)if(pattern_equal(&pattern_cache[p],pattern_files.parent,e)&&(pattern_dirty&(1u<<p)))locked=1;
            if(!locked){
                if(op==MP_DELETE)rc=mf_mut_remove(&vol,pattern_files.parent,e,0);
                else if(!mp_name(pattern_name,filename))rc=mf_mut_rename(&vol,pattern_files.parent,e,0,filename,&saved);

            }
        }else{
            if(replace){unsigned len=(unsigned)strlen(slot->file.name)-4u;memcpy(pattern_name,slot->file.name,len);pattern_name[len]=0;
                mf_entry check;if(mf_find_file(&vol,slot->parent,slot->file.name,&check)!=1||!pattern_equal(slot,slot->parent,&check))replace=-1;}
            if(op==MP_SAVE_LANE)rc=mp_save_lane(&vol,pattern_files.parent,pattern_name,&sequence_bank,sequence_pattern,active_slot,pattern_wire,&saved);
            else if(replace>=0)rc=mp_save(&vol,pattern_files.parent,pattern_name,&sequence_bank,sequence_pattern,pattern_wire,replace,&saved);

        }
        if(mf_write_end(&vol))rc=-1;
    }
    if(!rc){
        song_indexed=song_prefetch=scene_indexed=0;
        if(op==MP_RENAME||op==MP_DELETE){
                if(!rc)for(unsigned p=0;p<SQ_PATTERNS;p++)if(pattern_equal(&pattern_cache[p],pattern_files.parent,e)){
                    if(op==MP_DELETE){mp_clear(&sequence_bank,p);memset(&pattern_cache[p],0,sizeof pattern_cache[0]);pattern_dirty&=~(1u<<p);if(p==sequence_pattern){tools_forget();sequence_pick();}}
                    else pattern_cache[p].file=saved;
                }
        }else if(op==MP_SAVE||op==MP_SAVE_AS){
            if(!rc){*slot=(pattern_slot){saved,pattern_files.parent,++pattern_age};pattern_dirty&=~(1u<<sequence_pattern);}
        }
    }
    if(!rc){
        if(op==MP_BANK_NEW){uint32_t cluster=saved.cluster;if(pattern_refresh_locked())rc=-1;else{
            if(mp_list_focus(&vol,&pattern_banks,cluster)||mp_list_scan(&vol,&pattern_files,cluster,0,0))rc=-1;
        }}else{uint32_t parent=pattern_files.parent;if(mp_list_scan(&vol,&pattern_files,parent,0,0))rc=-1;else if(op!=MP_DELETE&&saved.cluster&&mp_list_focus(&vol,&pattern_files,saved.cluster))rc=-1;}
    }
    sequence_status=rc?(vol.write_failed?"USB ERROR - CHECK STICK":"PATTERN ACTION FAILED"):"PATTERN ACTION OK";
    buffering=0;if(!vol.write_failed)resume_performance(paused);else request_prepare();
}
static void pattern_rebind(const char *name){
    mf_entry old,newp,oldroot,newroot,bank,newbank,e;
    int ok=project_name[0]&&mf_find_dir(&vol,catalog.category[ST_PROJECTS],project_name,&old)==1&&
        mf_find_dir(&vol,catalog.category[ST_PROJECTS],name,&newp)==1&&mf_find_dir(&vol,old.cluster,"PATTERNS",&oldroot)==1&&
        mf_find_dir(&vol,newp.cluster,"PATTERNS",&newroot)==1;
    for(unsigned p=0;p<SQ_PATTERNS;p++)if(pattern_cache[p].parent){
        int found=0;
        mf_dir d;if(ok&&!mf_open_dir(&vol,oldroot.cluster,&d)){
            while(mf_next_dir(&d,&bank)==1)if(bank.cluster==pattern_cache[p].parent){found=1;break;}
        }
        if(found&&mf_find_dir(&vol,newroot.cluster,bank.name,&newbank)==1&&
           mf_find_file(&vol,newbank.cluster,pattern_cache[p].file.name,&e)==1){
            pattern_cache[p].parent=newbank.cluster;pattern_cache[p].file=e;
        }else{memset(&pattern_cache[p],0,sizeof pattern_cache[0]);pattern_dirty|=1u<<p;}
    }
    pattern_initialized=pattern_confirm=pattern_root=0;memset(&pattern_banks,0,sizeof pattern_banks);memset(&pattern_files,0,sizeof pattern_files);
}
enum {SG_FILE_LOAD,SG_FILE_NEW,SG_FILE_SAVE,SG_FILE_SAVE_AS,SG_FILE_DELETE,SG_FILE_REFRESH,SG_FILE_DUP,SG_FILE_DUP_PATTERNS};
static const char *const song_file_actions[]={"LOAD","NEW","SAVE","SAVE AS","DELETE","REFRESH","DUP SONG","DUP+PATS"};
static const char *const song_quant_names[]={"NOW","BEAT","1 BAR","2 BARS","4 BARS"};
static void song_routes(void){
    unsigned slocal=screen==SEQ&&seq_page==6&&!calibration&&!about;
    unsigned clocal=screen==SEQ&&seq_page==8&&!calibration&&!about;
    sequence_step_route=0;tools_flush_step();step_history_session=0;
    unsigned local=slocal||clocal, route=clocal||(scene_mode&&!slocal);
    if(local!=song_local_route||route!=scene_trigger_route)song_trigger_rd=song_trigger_wr;
    scene_trigger_route=route;song_local_route=local;live_note_mode=local;song_midi_route=local||song_run==2||scene_mode;
    song_midi_channel=route?scene.channel:song.channel;song_midi_base=route?scene.base:song.base;
    if(!slocal)song_assign=0;
    if(!clocal)scene_assign=0;
}
static void song_interrupt(void){
    song_motion_reset();if(song_run==1&&song_auto_mode==1)song_auto_mode=0;song_run=song_queued=song_assign=0;song_current=song_pending=SG_ROWS;song_prefetch=0;song_cancel_requested=0;
    song_trigger_rd=song_trigger_wr;
    song_midi_route=song_local_route;
    song_led_bright=song_led_pending=live_note_dim=0;
}
static void song_reset(void){
    memset(&song_motion,0,sizeof song_motion);memset(&song_motion_undo,0,sizeof song_motion_undo);song_auto_mode=0;sg_init(&song);memset(&song_refs,0,sizeof song_refs);memset(&song_files,0,sizeof song_files);
    song_browser_row=SG_ROWS;song_row=song_bank=song_key=song_file_op=song_confirm=song_char=song_dirty=song_indexed=song_files_ready=0;
    song_active_name[0]=song_name[0]=0;song_interrupt();song_routes();song_status="ADD A SAVED PATTERN";
}
static void song_stop(void){
    uint32_t ie=fm1_icfg();fm1_irq_off();pv_seq_stop(&player);song_interrupt();pattern_loading=0;
    fm1_icfg_set(ie);fm1_irq_on();scene_interrupt();song_routes();song_status="SONG STOPPED";dirty=1;
}
static int song_project(mf_entry *project){
    return mounted&&project_name[0]&&mf_find_dir(&vol,catalog.category[ST_PROJECTS],project_name,project)==1?0:-1;
}
static void song_prepare(void){
    if(song_indexed)return;
    if(!mounted||!project_name[0]){song_status="SAVE PROJECT FIRST";dirty=1;return;}
    unsigned paused;if(!sel_lock(&paused)){song_status="STOP SOUND TO INDEX SONG";dirty=1;return;}
    mf_entry p,root;int rc=song_project(&p)?-1:mf_find_dir(&vol,p.cluster,"PATTERNS",&root);
    if(rc>=0)rc=sg_resolve(&vol,rc?root.cluster:0,&song,&song_refs);
    if(rc>=0){song_indexed=1;song_status=rc?"MISSING PATTERN REFERENCES":"SONG READY";}
    else song_status="SONG INDEX FAILED";
    buffering=0;resume_performance(paused);dirty=1;
}
static int song_fetch(unsigned row,unsigned kind){
    if(row>=song.count||!song_refs.cluster[row])return -2;
    mf_entry e={.cluster=song_refs.cluster[row],.size=song_refs.size[row]};
    if(mp_name(song.row[row].name,e.name))return -2;
    return pattern_fetch(song_refs.parent[row],&e,kind);
}
static void song_loaded(unsigned slot,unsigned kind){
    if(kind!=1||!song_run||song_pending>=song.count)return;
    if(take_arranging()&&take_song_pending(slot)){song_pending=SG_ROWS;song_queued=0;song_status="SAVE PATTERN / TAKE CAPACITY";dirty=1;return;}
    uint32_t ie=fm1_icfg();fm1_irq_off();
    unsigned chain=song_run==1&&song_current<song.count;
    if(chain&&(!sequence_transport.running||!sequence_transport.remaining)){
        song_pending=SG_ROWS;song_queued=0;song_status="NEXT PATTERN NOT READY";fm1_icfg_set(ie);fm1_irq_on();return;
    }
    unsigned ticks=song_run==1?sg_ticks_meter(&sequence_bank,slot,song.row[song_pending].repeat,musical_bar()):
        song.once?sg_ticks_meter(&sequence_bank,slot,1,musical_bar()):0u;
    if(song_run==1&&song.row[song_pending].steps)sq_request_cycle(&sequence_transport,slot,musical_bar(),song.row[song_pending].steps,song.row[song_pending].repeat,chain);
    else sq_request(&sequence_transport,slot,song_run==1?musical_bar():sg_division_meter(song.quant,macros.meter_beats,macros.meter_unit),ticks,chain);
    song_queued=1;song_seen_launch=sequence_transport.launch_serial;if(take_arranging())take_pending_valid=1;
    fm1_icfg_set(ie);fm1_irq_on();song_status="PATTERN QUEUED";dirty=1;
}
static void song_load_failed(void){
    if(pattern_load_kind==TAKE_LOAD_SONG||pattern_load_kind==TAKE_LOAD_SCENE){take_load_failed();return;}
    if(pattern_load_kind==3){scene_load_failed();return;}
    if(pattern_load_kind==1){song_pending=SG_ROWS;song_queued=0;song_status="PATTERN LOAD FAILED";dirty=1;}
}
static void song_request(unsigned row){
    if(row>=song.count)return;
    if(!song_indexed){song_prepare();if(!song_indexed)return;}
    if(render_gate!=1u||!player.sequence||sequence_record||auto_mode==1){song_status="WAIT MIDI READY / REC OFF";dirty=1;return;}
    if(song_run==2){
        uint32_t ie=fm1_icfg();fm1_irq_off();
        if(song_queued&&song_seen_launch!=sequence_transport.launch_serial){song_current=song_pending;song_seen_launch=sequence_transport.launch_serial;}
        sq_cancel_queue(&sequence_transport);take_pending_valid=0;fm1_icfg_set(ie);fm1_irq_on();
        pattern_loading=0;song_queued=0;
    }
    song_pending=row;
    int p=song_fetch(row,1);
    if(p>=0)song_loaded((unsigned)p,1);
    else if(p==-2){song_pending=SG_ROWS;song_queued=0;song_status="MISSING OR CACHE FULL";}
    else song_status="LOADING PATTERN";
    dirty=1;
}
static void song_begin(unsigned mode,unsigned row){
    if(take_arranging()&&(take_source!=PR_SONG||mode!=2u))return;
    if(row>=song.count){song_status="SONG EMPTY";dirty=1;return;}
    if(sequence_record||auto_mode==1){song_status="TURN SEQ/AUTO REC OFF";dirty=1;return;}
    if(!song_indexed){song_prepare();if(!song_indexed)return;}
    if(mode==1)for(unsigned i=row;i<song.count;i++)if(!song_refs.cluster[i]){song_status="MISSING PATTERN - FIX SONG";dirty=1;return;}
    if(render_gate!=1u||!player.sequence){song_status="WAIT MIDI READY";dirty=1;return;}
    if(scene_mode||(sequence_busy()&&song_run!=mode))song_stop();
    if(song_auto_mode==1)sg_motion_clear(&song_motion_undo,&sequence_bank,0,SG_AUTO_KEYS,UINT32_MAX);
    song_motion_reset();pattern_loading=0;song_run=mode;song_current=song_pending=SG_ROWS;song_queued=0;song_seen_launch=sequence_transport.launch_serial;
    song_routes();song_request(row);
    if(song_pending==SG_ROWS&&!sequence_busy()){song_run=0;song_routes();}
}
static void song_led_update(void){
    if(!song_local_route)return;
    uint32_t bright=1u<<sg_physical(1,song_bank),pending=0,dim=0;
    for(unsigned k=0;k<SG_KEYS;k++){
        unsigned r=song.key[song_bank][k];if(!r)continue;
        uint32_t b=1u<<sg_physical(0,k);dim|=b;
        if(song_run==2&&r==song_current+1u&&sequence_transport.running)bright|=b;
        if(song_run==2&&r==song_pending+1u)pending|=b;
    }
    for(unsigned k=0;k<SG_BANKS;k++)dim|=1u<<sg_physical(1,k);
    song_led_bright=bright;song_led_pending=pending;live_note_dim=dim;
}
static void song_handle_key(unsigned physical){
    if(take_playing||(take_arranging()&&take_source!=PR_SONG))return;
    unsigned black,k;if(sg_key(physical,&black,&k))return;
    if(black){song_bank=k;song_prefetch=0;song_status="LIVE BANK SELECTED";dirty=1;return;}
    song_key=k;
    if(song_assign){
        if(take_recording){song_assign=0;return;}
        if(!sequence_busy()&&!song_run&&song_row<song.count){
            sg_assign(&song,song_bank,k,song_row);song_dirty=1;song_assign=0;song_prefetch=0;song_status="KEY ASSIGNED";
        }else song_status="STOP SONG TO ASSIGN";
    }else{
        unsigned row=song.key[song_bank][k];
        if(!row)song_status="UNASSIGNED KEY";
        else if(song_run==2)song_request(row-1u);
        else song_begin(2,row-1u);
    }dirty=1;
}
static void song_service(void){
    if(take_playing){if(song_cancel_requested){song_cancel_requested=0;take_load_failed();}song_trigger_rd=song_trigger_wr;return;}
    if(song_cancel_requested){song_cancel_requested=0;if(take_recording)take_cancel("TAKE INTERRUPTED");if(scene_mode){scene_stop();return;}if(song_run){song_stop();return;}song_trigger_rd=song_trigger_wr;}
    if(song_run&&song_queued&&song_seen_launch!=sequence_transport.launch_serial){
        song_seen_launch=sequence_transport.launch_serial;song_current=song_pending;song_pending=SG_ROWS;song_queued=0;
        song_status="PATTERN PLAYING";dirty=1;
        if(song_run==1&&song_current+1u<song.count){pattern_loading=0;song_request(song_current+1u);}
    }
    uint32_t w=song_trigger_wr,r=song_trigger_rd;
    while(r!=w){unsigned key=song_trigger_queue[r&15u];r++;song_trigger_rd=r;if(song_local_route||song_midi_route){if(scene_trigger_route)scene_handle_key(key);else song_handle_key(key);}if(song_trigger_rd!=r)break;}
    if(song_run&&!sequence_busy()&&song_current<song.count&&
       !(song_run==2&&song_pending<song.count&&pattern_loading&&pattern_load_kind==1)){
        unsigned ended=song_current,mode=song_run;
        if(pattern_loading&&pattern_load_kind==1)pattern_loading=0;
        song_interrupt();song_routes();song_status=mode==1&&ended+1u<song.count?"CHAIN STOPPED - PATTERN NOT READY":"SONG COMPLETE";dirty=1;
    }else if(song_run&&!sequence_busy()&&!pattern_loading&&song_pending==SG_ROWS){
        song_interrupt();song_routes();dirty=1;
    }
    /* Opportunistically warm at most three assigned keys after each bank
       selection. Requests always supersede background prefetch. */
    if(song_local_route&&!scene_trigger_route&&!scene_mode&&song_run!=1&&song_indexed&&!song_assign&&!sequence_record&&!pattern_loading&&song_pending==SG_ROWS&&song_prefetch<SG_KEYS){
        unsigned loaded=0;
        for(unsigned k=0;k<song_prefetch;k++)if(song.key[song_bank][k])loaded++;
        if(loaded<3&&render_gate==1u){
            while(song_prefetch<SG_KEYS){
                unsigned row=song.key[song_bank][song_prefetch++];if(!row)continue;
                (void)song_fetch(row-1u,2);break;
            }
        }
    }
    if(scene_trigger_route)scene_led_update();else song_led_update();
}
static void song_timing_changed(const char *message){song_dirty=1;song_status=message;dirty=1;}
static void song_changed(const char *message){
    song_indexed=song_prefetch=0;song_timing_changed(message);
}
static void song_arr_action(unsigned b){
    if(scene_mode||song_run||sequence_busy()){song_status="STOP SONG FIRST";dirty=1;return;}
    if(b&PREV){
        if(song_row<song.count&&!sg_remove(&song,song_row)){
            if(song_row&&song_row>=song.count)song_row--;
            song_browser_row=SG_ROWS;song_changed("ROW REMOVED");
        }else{song_status="SONG EMPTY";dirty=1;}
        return;
    }
    if(song.count){
        if(!sg_repeat_last(&song)){song_row=song.count-1u;song_browser_row=SG_ROWS;song_changed("ROW ADDED");}
        else {song_status="SONG FULL";dirty=1;}
        return;
    }
    unsigned paused;if(!sel_lock(&paused)){song_status="STOP SOUND FIRST";dirty=1;return;}
    int rc=pattern_browse_locked(0,0);unsigned steps=0;
    if(!rc&&pattern_files.first)rc=mp_list_scan(&vol,&pattern_files,pattern_files.parent,0,0);
    pattern_files.selected=0;
    const mf_entry *bank=pattern_selected(&pattern_banks),*e=pattern_selected(&pattern_files);
    if(!rc&&bank&&e&&(steps=pattern_steps_locked(e))&&!sg_add(&song,bank->name,e->name,1)){
        song.row[0].steps=(uint8_t)steps;song_row=song_browser_row=0;song_changed("ROW ADDED");
    }else{song_status="NO VALID PATTERN IN BANK";dirty=1;}
    buffering=0;resume_performance(paused);
}
static void song_arr_browse(int bank_delta,int file_delta,int length_delta){
    unsigned paused;if(!sel_lock(&paused)){song_status="STOP SOUND FIRST";dirty=1;return;}
    int rc=pattern_browse_locked(0,0);
    sg_row *row=song.count?&song.row[song_row]:0;
    if(!rc&&row&&song_browser_row!=song_row){
        /* A missing reference can be repaired by choosing a new bank/file. */
        (void)pattern_focus_ref_locked(row->bank,row->name);song_browser_row=song_row;
    }
    if(!rc&&(bank_delta||file_delta))rc=pattern_browse_locked(bank_delta,file_delta);
    const mf_entry *bank=pattern_selected(&pattern_banks),*e=pattern_selected(&pattern_files);
    if(!rc&&row&&bank&&e){
        unsigned steps=pattern_steps_locked(e);
        if(steps){
            if(length_delta&&!bank_delta&&!file_delta){
                char expected[13];if(!mp_name(row->name,expected)&&!strcmp(row->bank,bank->name)&&!strcmp(expected,e->name)){
                    unsigned prior=row->steps?row->steps:sq_round_bar(steps,musical_bar());
                    row->steps=(uint8_t)(1u+clamped(prior-1u,length_delta,SG_ROW_STEPS_MAX-1u));song_timing_changed("ROW LENGTH SET");
                }else rc=-1;
            }else{char previous[13];if(!mp_name(row->name,previous)&&!strcmp(row->bank,bank->name)&&!strcmp(previous,e->name))song_status="PATTERN SELECTED";
                else if(!sg_replace(&song,song_row,bank->name,e->name,steps))song_changed("PATTERN SELECTED");else rc=-1;}
        }else rc=-1;
    }else if(!rc&&!row){song_status=bank&&e?"BANK READY":"EMPTY BANK";}
    else rc=-1;
    if(rc)song_status="NO VALID PATTERN IN BANK";
    buffering=0;resume_performance(paused);dirty=1;
}
static int song_files_locked(void){
    mf_entry p,e;if(song_project(&p))return -1;
    int rc=mf_find_dir(&vol,p.cluster,"SONGS",&e);if(rc<0)return -1;
    if(mp_list_scan(&vol,&song_files,rc?e.cluster:0,2,0))return -1;
    song_files_ready=1;return 0;
}
static void song_file_refresh(void){
    unsigned paused;if(!project_name[0]){song_status="SAVE PROJECT FIRST";dirty=1;return;}
    if(!sel_lock(&paused)){song_status="STOP SOUND FIRST";dirty=1;return;}
    song_status=song_files_locked()?"SONG LIST FAILED":"SONG FILES READY";buffering=0;resume_performance(paused);dirty=1;
}
static void song_name_edit(int delta){
    memcpy(pattern_name,song_name,9);pattern_char=song_char;pattern_name_edit(delta);memcpy(song_name,pattern_name,9);
}
static void song_dup_yield(void *ctx){(void)ctx;fm1_wdt_feed();}
static int song_dup_index(uint32_t project,uint32_t *root){
    mf_entry e;*root=0;
    int r=mf_find_dir(&vol,project,"PATTERNS",&e);
    if(r<0)return -1;
    if(r==1)*root=e.cluster;
    song_indexed=0; /* this fresh lookup may replace a stale live index */
    if(sg_resolve(&vol,*root,&song,&song_refs))return -1;
    for(unsigned i=0;i<song.count;i++)for(unsigned p=0;p<SQ_PATTERNS;p++)
        if((pattern_dirty&(1u<<p))&&pattern_cache[p].parent==song_refs.parent[i]&&pattern_cache[p].file.cluster==song_refs.cluster[i])return 1;
    return 0;
}
static void song_file_action(unsigned b){
    dirty=1;
    if(b&PREV){song_confirm=0;song_status="CANCELLED";return;}
    if(!mounted||!project_name[0]){song_status="SAVE PROJECT FIRST";return;}
    if(!song_files_ready){song_file_refresh();return;}
    if(song_file_op==SG_FILE_REFRESH){song_file_refresh();return;}
    if(!sel_quiet()||song_run||scene_mode){song_status="STOP SOUND FIRST";song_confirm=0;return;}
    const mf_entry *e=pattern_selected(&song_files);
    if((song_file_op==SG_FILE_LOAD||song_file_op==SG_FILE_DELETE)&&!e){song_status="SELECT SONG FILE";return;}
    unsigned duplicate=song_file_op==SG_FILE_DUP||song_file_op==SG_FILE_DUP_PATTERNS;
    if(duplicate&&!song_active_name[0]&&!song.count){song_status="LOAD OR CREATE SONG FIRST";return;}
    if(!song_confirm){
        song_char=0;memset(song_name,0,9);
        if(duplicate||song_file_op==SG_FILE_SAVE_AS||(song_file_op==SG_FILE_SAVE&&!song_active_name[0])){
            if(mp_generic(song_files.highest,song_name))memcpy(song_name,"SONG",5);else memcpy(song_name,"SON",3);
            song_confirm=1;song_status=duplicate?"NAME COPY // OCT+ CONFIRM":"EDIT NAME // OCT+ SAVE";
        }else{song_confirm=2;song_status=song_dirty&&(song_file_op==SG_FILE_LOAD||song_file_op==SG_FILE_NEW)?"DISCARD EDITS? OCT+ AGAIN":"OCT+ AGAIN TO CONFIRM";}
        return;
    }
    if(take_work&&take_dirty){song_status="SAVE TAKE FIRST";return;}
    if((uintptr_t)_chop_end-(uintptr_t)_chop_start<(duplicate?sizeof(sg_dup_work):SG_MOTION_MAX)){song_status="NO SONG WORKSPACE";return;}
    unsigned paused;if(!sel_lock(&paused)){song_status="STOP SOUND FIRST";return;}
    if(take_work)take_release();
    tools_release();
    sg_motion_clear(&song_motion_undo,&sequence_bank,0,SG_AUTO_KEYS,UINT32_MAX);
    uint8_t *motion_wire=(uint8_t *)(void *)_chop_start;
    int rc=-1;unsigned op=song_file_op;mf_entry p,root,saved;
    song_confirm=0;
    if(op==SG_FILE_NEW){sg_motion_clear(&song_motion,&sequence_bank,0,SG_AUTO_KEYS,UINT32_MAX);sg_init(&song);song_active_name[0]=0;song_dirty=song_indexed=song_row=song_prefetch=song_bank=song_key=0;rc=0;}
    else if(op==SG_FILE_LOAD){
        mf_file f;if(e->size<=SG_MOTION_MAX&&!mf_open(&vol,&f,e)&&!mf_read_at(&f,0,motion_wire,e->size)&&!sg_motion_decode(&song,&song_motion,&sequence_bank,motion_wire,e->size)){
            memset(song_active_name,0,9);memcpy(song_active_name,e->name,strlen(e->name)-4u);song_dirty=song_indexed=song_row=song_prefetch=song_bank=song_key=0;rc=0;
        }
    }else if(duplicate){
        uint32_t pattern_parent=0;int deep=op==SG_FILE_DUP_PATTERNS;
        const char *failure=0;
        if(song_project(&p))failure="SAVE PROJECT FIRST";
        else if(deep){
            int check=song_dup_index(p.cluster,&pattern_parent);
            if(check>0)failure="SAVE/DISCARD REFERENCED PATTERN EDITS";
            else if(check<0)failure="MISSING PATTERN - FIX SONG";
        }
        if(!failure){
            if(mf_write_begin(&vol,write_sector,sync_usb))failure="USB WRITE LOCK FAILED";
            else{
                sg_dup_work *w=(sg_dup_work *)(void *)motion_wire;
                probe_status(deep?"DUPLICATING PATTERNS":"DUPLICATING SONG");
                if(!mf_mkdir(&vol,p.cluster,"SONGS",&root))
                    rc=sg_duplicate(&vol,root.cluster,pattern_parent,song_name,&song,&song_motion,&sequence_bank,deep?&song_refs:0,w,pattern_wire,&saved,song_dup_yield,0);
                if(mf_write_end(&vol))rc=-1;
                if(!rc){
                    song=w->song;memcpy(song_active_name,song_name,9);song_dirty=0;song_indexed=0;song_prefetch=0;
                    if(deep)pattern_initialized=0;
                    if(song_files_locked()||mp_list_focus(&vol,&song_files,saved.cluster))song_files_ready=0;
                    song_status=deep?"COPY READY // NEW PATTERN BANK":"COPY READY // SHARED PATTERNS";
                }else if(rc==SG_DUP_EXISTS){failure="NAME EXISTS // CHOOSE ANOTHER";song_confirm=1;}
                else if(rc==SG_DUP_SOURCE)failure="INVALID PATTERN OR SONG";
                else if(rc==SG_DUP_CLEANUP)failure="COPY FAILED // CHECK NEW BANK";
                else failure="DUPLICATE FAILED";
            }
        }
        if(failure)song_status=vol.write_failed?"USB ERROR - CHECK STICK":failure;
        song_routes();buffering=0;if(!vol.write_failed)resume_performance(paused);else request_prepare();return;
    }else if(!song_project(&p)&&!mf_write_begin(&vol,write_sector,sync_usb)){
        if(op==SG_FILE_DELETE){
            rc=mf_mut_remove(&vol,song_files.parent,e,0);
        }else if(!mf_mkdir(&vol,p.cluster,"SONGS",&root)){
            unsigned replace=op==SG_FILE_SAVE&&song_active_name[0];
            if(replace)memcpy(song_name,song_active_name,9);
            rc=sg_motion_save(&vol,root.cluster,song_name,&song,&song_motion,&sequence_bank,motion_wire,replace,&saved);
        }
        if(mf_write_end(&vol))rc=-1;
        if(!rc){
            if(op==SG_FILE_DELETE){
                char base[9]={0};memcpy(base,e->name,strlen(e->name)-4u);
                if(!strcmp(base,song_active_name)){song_active_name[0]=0;song_dirty=1;}
            }else{memcpy(song_active_name,song_name,9);song_dirty=0;}
            if(song_files_locked())rc=-1;else if(op!=SG_FILE_DELETE&&mp_list_focus(&vol,&song_files,saved.cluster))rc=-1;
        }
    }
    song_routes();song_status=rc?(vol.write_failed?"USB ERROR - CHECK STICK":"SONG ACTION FAILED"):"SONG READY";
    buffering=0;if(!vol.write_failed)resume_performance(paused);else request_prepare();
}
static void song_knobs(const int32_t k[7]){
    if(seq_page==5){
        if(k[4]){song_row=clamped(song_row,k[4],song.count?song.count-1u:0u);song_browser_row=SG_ROWS;}
        if(song_run||scene_mode||sequence_busy()){dirty=1;return;}
        if(k[6]&&song.count){
            unsigned to=clamped(song_row,k[6],song.count-1u);
            if(to!=song_row&&!sg_move(&song,song_row,to)){song_row=to;song_browser_row=SG_ROWS;song_changed("ROW MOVED");}
        }
        if(k[1]&&song.count){
            song.row[song_row].repeat=(uint8_t)(1u+clamped(song.row[song_row].repeat-1u,k[1],98));song_timing_changed("REPETITIONS SET");
        }
        if(k[3]||k[0])song_arr_browse(k[3],k[3]?0:k[0],0);
        if(k[2]&&song.count){
            if(!song.row[song_row].steps)song_arr_browse(0,0,k[2]);
            else{song.row[song_row].steps=(uint8_t)(1u+clamped(song.row[song_row].steps-1u,k[2],SG_ROW_STEPS_MAX-1u));song_timing_changed("ROW LENGTH SET");}
        }
    }else if(seq_page==6){
        if(k[0])song_row=clamped(song_row,k[0],song.count?song.count-1u:0u);
        if(k[1]){song_bank=clamped(song_bank,k[1],SG_BANKS-1);song_prefetch=0;}
        if(k[2])song_key=clamped(song_key,k[2],SG_KEYS-1);
        if(k[3]){song.quant=(uint8_t)clamped(song.quant,k[3],4);song_dirty=1;}
        if(k[4]){song.channel=(uint8_t)clamped(song.channel,k[4],15);song_dirty=1;song_routes();}
        if(k[6]){song.once=k[6]>0;song_dirty=1;}
    }else{
        if(k[4]&&!song_run&&!sequence_busy()){song.base=(uint8_t)clamped(song.base,k[4],101);song_dirty=1;song_routes();}
        if(k[1]){song_file_op=clamped(song_file_op,k[1],SG_FILE_DUP_PATTERNS);song_confirm=0;}
        if(song_confirm==1){if(k[2])song_char=clamped(song_char,k[2],7);if(k[3])song_name_edit(k[3]);}
        else if(k[0]){
            unsigned paused;if(sel_lock(&paused)){if(!song_files_ready)song_files_locked();if(pattern_move_locked(&song_files,k[0]))song_status="SONG LIST FAILED";buffering=0;resume_performance(paused);}
            else song_status="STOP SOUND FIRST";
            song_confirm=0;
        }
    }dirty=1;
}
static void song_buttons(unsigned b){
    if(take_active()){song_status="FINISH TAKE FIRST";dirty=1;return;}
    if(seq_page==5)song_arr_action(b);
    else if(seq_page==7)song_file_action(b);
    else{
        if(song_run||sequence_busy()){song_status="STOP SONG TO ASSIGN";dirty=1;return;}
        if(b&NEXT){if(song.count){song_assign=1;song_status="BLACK BANK THEN WHITE KEY";}else song_status="ADD PATTERN TO SONG";}
        else if(song_assign){song_assign=0;song_status="ASSIGN CANCELLED";}
        else if(song.key[song_bank][song_key]){sg_assign(&song,song_bank,song_key,song.count);song_dirty=1;song_status="KEY UNASSIGNED";}
        dirty=1;
    }
}
static void song_play(void){
    if(scene_mode){scene_stop();return;}if(song_run||sequence_busy()){song_stop();return;}
    if(seq_page==5)song_begin(1,0);
    else if(seq_page==6){unsigned row=song.key[song_bank][song_key];if(row)song_begin(2,row-1u);else{song_status="PRESS ASSIGNED WHITE KEY";dirty=1;}}
    else{song_status="USE ARRANGE OR LIVE PAGE";dirty=1;}
}
/* Scene assignments are disk references; two independently cached lane sets
 * share the ordinary event pool. Only the audio IRQ commits launch groups. */
static void scene_interrupt(void){
    if(pattern_load_kind==3)pattern_loading=0;
    if(scene_mode)for(unsigned p=0;p<2;p++)for(unsigned t=0;t<6;t++)mp_lane_clear(&sequence_bank,SQ_SCENE_FIRST+p,t);
    scene_mode=scene_want_mask=scene_ready_mask=scene_queued=scene_assign=0;
    memset(scene_resident,255,sizeof scene_resident);
    scene_trigger_route=screen==SEQ&&seq_page==8;
}
static void scene_reset(void){
    scene_interrupt();sl_init(&scene);memset(scene_refs,0,sizeof scene_refs);memset(&scene_files,0,sizeof scene_files);
    scene_track=scene_key=scene_src_lane=scene_combo=scene_combo_track=scene_file_op=scene_confirm=scene_char=scene_dirty=scene_indexed=scene_files_ready=scene_bank_mode=scene_preset_bank=0;
    scene_name[0]=scene_active_name[0]=0;scene_status="ASSIGN SAVED PATTERNS";
}
static void scene_stop(void){
    uint32_t ie=fm1_icfg();fm1_irq_off();pv_seq_stop(&player);fm1_icfg_set(ie);fm1_irq_on();
    scene_interrupt();song_routes();scene_status="SCENE STOPPED";dirty=1;
}
static void scene_prepare(void){
    if(scene_indexed)return;
    if(!mounted||!project_name[0]){scene_status="SAVE PROJECT FIRST";dirty=1;return;}
    unsigned paused;if(!sel_lock(&paused)){scene_status="STOP SOUND TO INDEX";dirty=1;return;}
    mf_entry p,root;int rc=song_project(&p)?-1:mf_find_dir(&vol,p.cluster,"PATTERNS",&root);
    if(rc>=0)rc=sl_resolve(&vol,rc?root.cluster:0,&scene,scene_refs);
    scene_indexed=rc>=0;scene_status=rc<0?"SCENE INDEX FAILED":rc?"MISSING PATTERN REFERENCES":"SCENE READY";
    buffering=0;resume_performance(paused);dirty=1;
}
static void scene_sync(void){
    if(scene_queued&&!sequence_transport.armed){scene_want_mask=scene_ready_mask=scene_queued=0;scene_status="SCENE LAUNCHED";dirty=1;}
}
static void scene_load_failed(void){
    scene_want_mask=scene_ready_mask=scene_queued=0;pattern_loading=0;scene_status="CLIP LOAD FAILED / CACHE FULL";dirty=1;
}
static void scene_request(unsigned mask,const uint8_t cmd[6]){
    if(!mask||(take_arranging()&&take_source!=PR_SCENE))return;
    if(!scene_indexed){scene_prepare();if(!scene_indexed)return;}
    for(unsigned t=0;t<6;t++)if((mask&(1u<<t))&&cmd[t]>=SL_PLAY){
        unsigned k=cmd[t]-SL_PLAY;if(k>=16||!scene_refs[t][k].cluster){scene_status="MISSING / UNASSIGNED CLIP";dirty=1;return;}
    }
    if(render_gate!=1u||!player.sequence||sequence_record||auto_mode==1){scene_status="WAIT MIDI READY / REC OFF";dirty=1;return;}
    if(!scene_mode){if(song_run||sequence_busy())song_stop();pattern_loading=0;scene_mode=1;song_routes();}
    uint32_t ie=fm1_icfg();fm1_irq_off();scene_sync();
    if(scene_queued){sq_cancel_queue(&sequence_transport);take_pending_valid=0;scene_queued=0;}
    for(unsigned t=0;t<6;t++)if(mask&(1u<<t)){
        scene_wanted[t]=cmd[t];scene_ready_mask&=~(1u<<t);
        if(cmd[t]==SL_STOP)scene_ready_mask|=1u<<t;
    }
    scene_want_mask|=mask;fm1_icfg_set(ie);fm1_irq_on();
    if(pattern_loading&&pattern_load_kind==3)pattern_loading=0;
    scene_status="PREPARING SCENE";dirty=1;
}
static void scene_loaded(void){
    unsigned t=scene_load_track,k=scene_wanted[t]-SL_PLAY,p=SQ_SCENE_FIRST+scene_stage[t],src=scene.clip[t][k].lane;
    int n=mp_lane_events(pattern_wire,pattern_reader.entry.size,src);
    if(n<0){scene_load_failed();return;}
    mp_lane_clear(&sequence_bank,p,t);scene_resident[scene_stage[t]][t]=255;
    while((unsigned)n>SQ_POOL_EVENTS-sequence_bank.count){
        int victim=-1;for(unsigned i=0;i<SQ_PATTERNS;i++)if(!pattern_protected(i)&&sequence_bank.used[i]&&(victim<0||pattern_cache[i].age<pattern_cache[victim].age))victim=(int)i;
        if(victim>=0){mp_clear(&sequence_bank,(unsigned)victim);memset(&pattern_cache[victim],0,sizeof pattern_cache[0]);continue;}
        unsigned evicted=0;
        for(unsigned a=0;a<2&&!evicted;a++)for(unsigned j=0;j<6;j++)
            if(scene_resident[a][j]!=255&&(!(sequence_transport.scene_active&(1u<<j))||sequence_transport.scene_slot[j]!=a)&&(!(scene_ready_mask&(1u<<j))||scene_stage[j]!=a)){
                mp_lane_clear(&sequence_bank,SQ_SCENE_FIRST+a,j);scene_resident[a][j]=255;evicted=1;break;
            }
        if(!evicted){scene_load_failed();return;}
    }
    if(mp_lane_decode(&sequence_bank,p,t,pattern_wire,pattern_reader.entry.size,src)){scene_load_failed();return;}
    scene_resident[scene_stage[t]][t]=(uint8_t)k;scene_ready_mask|=1u<<t;dirty=1;
}
static void scene_service(void){
    if(!scene_mode||take_playing)return;
    static unsigned last_active;unsigned active=sequence_transport.scene_active;if(active!=last_active){last_active=active;dirty=1;}
    scene_sync();
    if(scene_queued||!scene_want_mask||pattern_loading||render_gate!=1u)return;
    for(unsigned t=0;t<6;t++)if((scene_want_mask&~scene_ready_mask)&(1u<<t)){
        unsigned k=scene_wanted[t]-SL_PLAY,active=sequence_transport.scene_active&(1u<<t),a=active?1u-sequence_transport.scene_slot[t]:scene_resident[1][t]==k?1u:0u;
        scene_stage[t]=(uint8_t)a;
        if(scene_resident[a][t]==k){scene_ready_mask|=1u<<t;continue;}
        sg_ref *r=&scene_refs[t][k];mf_entry e={.cluster=r->cluster,.size=r->size};
        if(mp_name(scene.clip[t][k].name,e.name)||mf_open(&vol,&pattern_reader,&e)){scene_load_failed();return;}
        pattern_offset=0;pattern_loading=1;pattern_load_kind=3;scene_load_track=t;return;
    }
    uint8_t keys[6];for(unsigned t=0;t<6;t++)keys[t]=scene_wanted[t]>=SL_PLAY?scene_wanted[t]-SL_PLAY:SQ_SCENE_STOP;
    if(take_arranging()&&take_scene_pending()){scene_load_failed();scene_status="TAKE CAPACITY";return;}
    uint32_t ie=fm1_icfg();fm1_irq_off();
    int rc=sq_scene_request(&sequence_transport,scene_want_mask,scene_stage,keys,scene.once,sg_division_meter(scene.quant,macros.meter_beats,macros.meter_unit));
    if(!rc){scene_queued=1;if(take_arranging())take_pending_valid=1;}
    fm1_icfg_set(ie);fm1_irq_on();
    if(rc)scene_load_failed();else{scene_status="SCENE QUEUED";dirty=1;}
}
static void scene_launch_selected(void){
    uint8_t cmd[6]={0};unsigned mask=0;
    if(scene_bank_mode){memcpy(cmd,scene.combo[scene_combo],6);for(unsigned t=0;t<6;t++)if(cmd[t])mask|=1u<<t;}
    else{cmd[scene_track]=(uint8_t)(SL_PLAY+scene_key);mask=1u<<scene_track;}
    if(mask)scene_request(mask,cmd);else{scene_status="EMPTY COMBINATION";dirty=1;}
}
static void scene_handle_key(unsigned physical){
    if(take_playing||(take_arranging()&&take_source!=PR_SCENE))return;
    unsigned black,k;if(sg_key(physical,&black,&k))return;
    if(black){
        if(k<6){scene_track=k;scene_bank_mode=0;}
        else if(k<8&&!scene_assign){uint8_t cmd[6];memset(cmd,SL_STOP,6);if(scene_mode)scene_request(k==6?1u<<scene_track:63u,cmd);}
        else if(k>=8&&!scene_assign){scene_bank_mode=1;scene_preset_bank=k-8;scene_combo=scene_preset_bank*16+scene_key;}
    }else{
        scene_key=k;
        if(scene_assign){
            if(take_recording){scene_assign=0;return;}
            scene_status="OCT+ CONFIRM CLIP";
        }else{if(scene_bank_mode)scene_combo=scene_preset_bank*16+k;scene_launch_selected();}
    }dirty=1;
}
static void scene_led_update(void){
    if(!song_local_route)return;
    uint32_t bright=1u<<sg_physical(1,scene_bank_mode?8+scene_preset_bank:scene_track),pending=0,dim=0;
    for(unsigned k=0;k<11;k++)dim|=1u<<sg_physical(1,k);
    for(unsigned k=0;k<16;k++){
        unsigned bit=1u<<sg_physical(0,k);
        if(scene_bank_mode){
            unsigned assigned=0,match=1,waiting=1;
            for(unsigned t=0;t<6;t++){
                unsigned a=scene.combo[16*scene_preset_bank+k][t];if(!a)continue;
                assigned=1;unsigned current=(sequence_transport.scene_active&(1u<<t))?SL_PLAY+sequence_transport.scene_key[t]:SL_STOP;
                if(current!=a)match=0;
                if(!(scene_want_mask&(1u<<t))||scene_wanted[t]!=a)waiting=0;
            }
            if(assigned){dim|=bit;if(match&&scene_mode)bright|=bit;if(waiting)pending|=bit;}
        }
        else{
            unsigned t=scene_track;if(scene.clip[t][k].bank[0])dim|=bit;
            if((sequence_transport.scene_active&(1u<<t))&&sequence_transport.scene_key[t]==k)bright|=bit;
            if((scene_want_mask&(1u<<t))&&scene_wanted[t]==SL_PLAY+k)pending|=bit;
        }
    }
    song_led_bright=bright;song_led_pending=pending;live_note_dim=dim;
}
static int scene_files_locked(void){
    mf_entry p,e;if(song_project(&p))return -1;
    int rc=mf_find_dir(&vol,p.cluster,"SCENES",&e);if(rc<0)return -1;
    if(mp_list_scan(&vol,&scene_files,rc?e.cluster:0,3,0))return -1;
    scene_files_ready=1;return 0;
}
static void scene_file_refresh(void){
    unsigned paused;if(!project_name[0]){scene_status="SAVE PROJECT FIRST";dirty=1;return;}
    if(!sel_lock(&paused)){scene_status="STOP SOUND FIRST";dirty=1;return;}
    scene_status=scene_files_locked()?"SCENE LIST FAILED":"SCENE FILES READY";buffering=0;resume_performance(paused);dirty=1;
}
static void scene_file_action(unsigned b){
    dirty=1;if(b&PREV){scene_confirm=0;scene_status="CANCELLED";return;}
    if(!mounted||!project_name[0]){scene_status="SAVE PROJECT FIRST";return;}
    if(!scene_files_ready||scene_file_op==SG_FILE_REFRESH){scene_file_refresh();return;}
    if(scene_mode||song_run||!sel_quiet()){scene_status="STOP SOUND FIRST";return;}
    const mf_entry *e=pattern_selected(&scene_files);unsigned op=scene_file_op;
    if((op==SG_FILE_LOAD||op==SG_FILE_DELETE)&&!e){scene_status="SELECT SCENE FILE";return;}
    if(!scene_confirm){
        scene_char=0;memset(scene_name,0,9);
        if(op==SG_FILE_SAVE_AS||(op==SG_FILE_SAVE&&!scene_active_name[0])){
            if(mp_generic(scene_files.highest,scene_name))memcpy(scene_name,"SCENE",6);else memcpy(scene_name,"SCN",3);
            scene_confirm=1;scene_status="EDIT NAME // OCT+ SAVE";
        }else{scene_confirm=2;scene_status=scene_dirty&&(op==SG_FILE_NEW||op==SG_FILE_LOAD)?"DISCARD EDITS? OCT+ AGAIN":"OCT+ AGAIN TO CONFIRM";}
        return;
    }
    unsigned paused;if(!sel_lock(&paused)){scene_status="STOP SOUND FIRST";return;}
    int rc=-1;mf_entry p,root,saved;scene_confirm=0;
    if(op==SG_FILE_NEW){sl_init(&scene);scene_active_name[0]=0;scene_dirty=scene_indexed=0;rc=0;}
    else if(op==SG_FILE_LOAD){
        mf_file f;if(e->size==SL_WIRE_SIZE&&!mf_open(&vol,&f,e)&&!mf_read_at(&f,0,pattern_wire,e->size)&&!sl_decode(&scene,pattern_wire,e->size)){
            memset(scene_active_name,0,9);memcpy(scene_active_name,e->name,strlen(e->name)-4u);scene_dirty=scene_indexed=0;rc=0;}
    }else if(!song_project(&p)&&!mf_write_begin(&vol,write_sector,sync_usb)){
        if(op==SG_FILE_DELETE)rc=mf_mut_remove(&vol,scene_files.parent,e,0);
        else if(!mf_mkdir(&vol,p.cluster,"SCENES",&root)){
            unsigned replace=op==SG_FILE_SAVE&&scene_active_name[0];
            if(replace)memcpy(scene_name,scene_active_name,9);
            rc=sl_save(&vol,root.cluster,scene_name,&scene,pattern_wire,replace,&saved);
        }
        if(mf_write_end(&vol))rc=-1;
        if(!rc){
            if(op==SG_FILE_DELETE){char base[9]={0};memcpy(base,e->name,strlen(e->name)-4u);if(!strcmp(base,scene_active_name)){scene_active_name[0]=0;scene_dirty=1;}}
            else{memcpy(scene_active_name,scene_name,9);scene_dirty=0;}
            if(scene_files_locked())rc=-1;else if(op!=SG_FILE_DELETE&&mp_list_focus(&vol,&scene_files,saved.cluster))rc=-1;
        }
    }
    song_routes();scene_status=rc?"SCENE FILE ACTION FAILED":"SCENE READY";buffering=0;if(!vol.write_failed)resume_performance(paused);else request_prepare();
}
static void scene_knobs(const int32_t k[7]){
    if(seq_page==8){
        if(scene_assign){
            if(k[4]){scene_track=clamped(scene_track,k[4],5);scene_bank_mode=0;}
            if(k[1])scene_src_lane=clamped(scene_src_lane,k[1],5);
            if(k[2])scene_key=clamped(scene_key,k[2],15);
            if(k[0]||k[3]){
                unsigned paused;if(sel_lock(&paused)){scene_status=pattern_browse_locked(k[3],k[3]?0:k[0])?"PATTERN BROWSE FAILED":"OCT+ CONFIRM CLIP";scene_assign=1;buffering=0;resume_performance(paused);}else scene_status="STOP SOUND FIRST";
            }
            dirty=1;return;
        }
        if(k[0])scene_src_lane=clamped(scene_src_lane,k[0],5);
        if(k[1]){scene_track=clamped(scene_track,k[1],5);scene_bank_mode=0;}
        if(k[2]){scene_key=clamped(scene_key,k[2],15);if(scene_bank_mode)scene_combo=16*scene_preset_bank+scene_key;}
        if(k[3]){scene.quant=(uint8_t)clamped(scene.quant,k[3],4);scene_dirty=1;}
        if(k[4]){scene.channel=(uint8_t)clamped(scene.channel,k[4],15);scene_dirty=1;song_routes();}
        if(k[6]){if(k[6]>0)scene.once|=1u<<scene_track;else scene.once&=~(1u<<scene_track);scene_dirty=1;}
    }else if(seq_page==9){
        if(k[0])scene_combo=clamped(scene_combo,k[0],47);
        if(k[1])scene_combo_track=clamped(scene_combo_track,k[1],5);
        if(k[2]){
            unsigned t=scene_combo_track,a=scene.combo[scene_combo][t],next=clamped(a,k[2],17);
            while(next>=SL_PLAY&&!scene.clip[t][next-SL_PLAY].bank[0]){if(k[2]>0){if(next==17){next=a;break;}next++;}else next--;}
            scene.combo[scene_combo][t]=(uint8_t)next;scene_dirty=1;
        }
        if(k[3]){macros.bpm=(uint8_t)(40u+clamped(macros.bpm-40u,k[3],200));effects.bpm=macros.bpm;pv_set_bpm(&player,macros.bpm);}
        if(k[4]){scene.base=(uint8_t)clamped(scene.base,k[4],101);scene_dirty=1;song_routes();}
    }else{
        if(k[1]){scene_file_op=clamped(scene_file_op,k[1],5);scene_confirm=0;}
        if(scene_confirm==1){if(k[2])scene_char=clamped(scene_char,k[2],7);if(k[3]){memcpy(pattern_name,scene_name,9);pattern_char=scene_char;pattern_name_edit(k[3]);memcpy(scene_name,pattern_name,9);}}
        else if(k[0]){unsigned paused;if(sel_lock(&paused)){if(!scene_files_ready)scene_files_locked();if(pattern_move_locked(&scene_files,k[0]))scene_status="SCENE LIST FAILED";buffering=0;resume_performance(paused);}else scene_status="STOP SOUND FIRST";scene_confirm=0;}
    }dirty=1;
}
static void scene_buttons(unsigned b){
    if(take_active()){scene_status="FINISH TAKE FIRST";dirty=1;return;}
    if(seq_page==10){scene_file_action(b);return;}
    if(seq_page==9){
        if(b&NEXT){uint32_t ie=fm1_icfg();fm1_irq_off();for(unsigned t=0;t<6;t++)scene.combo[scene_combo][t]=(sequence_transport.scene_active&(1u<<t))?SL_PLAY+sequence_transport.scene_key[t]:SL_STOP;fm1_icfg_set(ie);fm1_irq_on();scene_status="COMBINATION CAPTURED";}
        else{memset(scene.combo[scene_combo],SL_KEEP,6);scene_status="COMBINATION CLEARED";}
        scene_dirty=1;dirty=1;return;
    }
    if(scene_mode||sequence_busy()){scene_status="STOP SCENE TO ASSIGN";dirty=1;return;}
    if(b&NEXT){
        unsigned assigning=scene_assign,paused;if(!sel_lock(&paused)){scene_status="STOP SOUND FIRST";dirty=1;return;}
        if(!assigning){
            int rc=pattern_browse_locked(0,0);const sl_clip *c=&scene.clip[scene_track][scene_key];
            if(!rc){if(c->bank[0]){(void)pattern_focus_ref_locked(c->bank,c->name);scene_src_lane=c->lane;}scene_assign=1;scene_bank_mode=0;scene_status="CHOOSE SOURCE // OCT+ SET";}
            else scene_status="PATTERN BROWSE FAILED";
        }else{
            const mf_entry *bank=pattern_selected(&pattern_banks),*e=pattern_selected(&pattern_files);
            if(bank&&e&&pattern_steps_locked(e)&&!sl_assign(&scene,scene_track,scene_key,bank->name,e->name,scene_src_lane)){
                scene_dirty=1;scene_assign=0;scene_refs[scene_track][scene_key]=(sg_ref){pattern_files.parent,e->cluster,e->size};scene_indexed=0;scene_status="CLIP ASSIGNED";
            }else{scene_assign=1;scene_status="SELECT VALID PATTERN";}
        }
        buffering=0;resume_performance(paused);
    }
    else if(scene_assign){scene_assign=0;scene_status="ASSIGN CANCELLED";}
    else{sl_unassign(&scene,scene_track,scene_key);scene_dirty=1;memset(&scene_refs[scene_track][scene_key],0,sizeof(sg_ref));scene_status="CLIP UNASSIGNED";}
    dirty=1;
}
static void scene_play(void){
    if(scene_assign){scene_status="OCT+ SET // OCT- CANCEL";dirty=1;return;}
    if(scene_mode){scene_stop();return;}
    if(seq_page==8)scene_launch_selected();
    else if(seq_page==9){scene_bank_mode=1;scene_preset_bank=scene_combo/16;scene_key=scene_combo%16;scene_launch_selected();}
    else{scene_status="USE SCENE LIVE OR COMBOS";dirty=1;}
}

static sqe_selection tool_selection(void){
    unsigned first=sequence_step,last=tool_scope==SQE_RANGE?tool_last:first;
    if(tool_scope==SQE_NOTE){unsigned onset=first;if(sq_cover(&sequence_bank,sequence_pattern,active_slot,first,sequence_note,&onset))first=last=onset;}
    if(tool_scope==SQE_RANGE&&last<first){unsigned tmp=first;first=last;last=tmp;}
    return (sqe_selection){(uint8_t)active_slot,(uint8_t)first,(uint8_t)last,(uint8_t)sequence_note,(uint8_t)tool_scope};
}
static void tool_knobs(const int32_t k[7]){
    tool_scope=clamped(tool_scope,k[0],SQE_SCOPES-1u);
    unsigned len=sequence_bank.length[sequence_pattern][active_slot];
    tool_last=clamped(tool_last,k[1],len-1u);
    unsigned prior=tool_action;tool_action=clamped(tool_action,k[2],TOOL_COUNT-1u);
    if(prior!=tool_action){tool_quant=macros.quant_strength;tool_swing=macros.swing;}
    if(k[3]){
        if(tool_action==TOOL_TRANSPOSE)tool_transpose=(int)clamped((unsigned)(tool_transpose+48),k[3],96)-48;
        else if(tool_action==TOOL_VELOCITY)tool_velocity=(int)(1u+clamped((unsigned)tool_velocity-1u,k[3],199));
        else if(tool_action==TOOL_RANDOM)tool_random=(int)clamped((unsigned)tool_random,k[3],126);
        else if(tool_action==TOOL_QUANT)tool_quant=clamped(tool_quant,k[3],100);
        else if(tool_action==TOOL_SWING)tool_swing=clamped(tool_swing,k[3],12);
    }
    if(k[4]){active_slot=clamped(active_slot,k[4],PV_TRACKS-1u);sequence_pick();tool_last=sequence_step;}
    if(k[6]){sequence_step=clamped(sequence_step,k[6],sequence_bank.length[sequence_pattern][active_slot]-1u);sequence_pick();}
    dirty=1;
}
static void tool_apply(unsigned b){
    dirty=1;
    if(b&PREV){seq_page=2;sequence_status="EDIT TOOLS CLOSED";song_routes();return;}
    if(tool_action==TOOL_QUANT||tool_action==TOOL_SWING){
        if(sequence_busy()||sequence_record||song_run||scene_mode){sequence_status="STOP SEQ / REC FIRST";return;}
        if(tool_action==TOOL_QUANT)macros.quant_strength=(uint8_t)tool_quant;
        else macros.swing=sequence_bank.swing=(uint8_t)tool_swing;
        sequence_status="TIMING UPDATED // SAVE PROJECT";return;
    }
    if(tool_action>=TOOL_MUTE){
        uint32_t ie=fm1_icfg();fm1_irq_off();
        unsigned mute=sequence_transport.mute_mask,solo=sequence_transport.solo_mask;
        if(tool_action==TOOL_MUTE)mute^=1u<<active_slot;
        else if(tool_action==TOOL_SOLO)solo^=1u<<active_slot;
        else mute=solo=0;
        if(player.sequence==&sequence_transport)pv_seq_mixer(&player,mute,solo);
        else sq_mixer(&sequence_transport,mute,solo,0,0);
        fm1_icfg_set(ie);fm1_irq_on();sequence_status="SEQUENCE MIX UPDATED";return;
    }
    if(sequence_busy()||sequence_record||song_run||scene_mode||pattern_loading){sequence_status="STOP SEQ / REC FIRST";return;}
    if(!tools_lease()){sequence_status="NO EDIT WORKSPACE";return;}
    sequence_step_route=0;tools_flush_step();step_history_session=0;
    unsigned p=sequence_pattern;int rc=0;const char *success="EDIT APPLIED";
    sqe_selection sel=tool_selection();
    switch(tool_action){
    case TOOL_UNDO:case TOOL_REDO:
        rc=sqe_undo(sequence_tools,&sequence_bank,p,tool_action==TOOL_REDO);success=tool_action==TOOL_REDO?"REDONE":"UNDONE";break;
    case TOOL_COPY:
        rc=sqe_copy(sequence_tools,&sequence_bank,p,sel);sequence_status=rc>0?"COPIED":rc==0?"EMPTY SELECTION":"COPY FAILED";return;
    case TOOL_PASTE:rc=sqe_paste(sequence_tools,&sequence_bank,p,active_slot,sequence_step);success="PASTED";break;
    case TOOL_DUPLICATE:{
        int dest=pattern_victim();if(dest<0){sequence_status="SAVE PATTERNS FIRST";return;}
        rc=sqe_duplicate(sequence_tools,&sequence_bank,p,(unsigned)dest);
        if(rc>0){memset(&pattern_cache[dest],0,sizeof pattern_cache[0]);pattern_dirty|=1u<<(unsigned)dest;pattern_select_slot((unsigned)dest);seq_page=2;song_routes();sequence_status="DUPLICATE READY";return;}
        break;
    }
    case TOOL_TRANSPOSE:rc=sqe_transform(sequence_tools,&sequence_bank,p,sel,SQE_TRANSPOSE,tool_transpose);break;
    case TOOL_VELOCITY:rc=sqe_transform(sequence_tools,&sequence_bank,p,sel,SQE_VELOCITY,tool_velocity);break;
    case TOOL_RANDOM:rc=sqe_transform(sequence_tools,&sequence_bank,p,sel,SQE_RANDOMIZE,tool_random);break;
    case TOOL_DELETE:rc=sqe_transform(sequence_tools,&sequence_bank,p,sel,SQE_DELETE,0);success="SELECTION DELETED";break;
    }
    if(rc>0){pattern_dirty|=1u<<p;sequence_revision++;sequence_pick();sequence_status=success;}
    else sequence_status=rc==0?"NOTHING TO EDIT":rc==-2?"PATTERN MEMORY FULL":rc==-3?"OUT OF RANGE / COLLISION":"EDIT FAILED";
}
static const uint8_t seq_pages[]={2,3,SEQ_TOOLS_PAGE,4,5,6,7,8,9,10,TAKE_ARR_PAGE,TAKE_FILE_PAGE};
static void seq_knobs(const int32_t k[7]){
    if(k[5]){
        sequence_export_confirm=pattern_confirm=song_confirm=song_assign=scene_confirm=scene_assign=0;sequence_drag=sequence_delete_pending=0;
        unsigned page=0;while(page+1u<sizeof seq_pages&&seq_pages[page]!=seq_page)page++;
        if(ui_page_turn(&page,k[5],sizeof seq_pages)){
            if(take_playing)return;
            if(take_arranging()){
                if(take_page())seq_page=take_source==PR_SONG?6u:8u;
                else if(take_source==PR_SCENE&&seq_page==8&&k[5]>0)seq_page=9;
                else if(take_source==PR_SCENE&&seq_page==9&&k[5]<0)seq_page=8;
                else seq_page=TAKE_ARR_PAGE;
                song_routes();dirty=1;return;
            }
            seq_page=seq_pages[page];if(seq_page==5)song_browser_row=SG_ROWS;song_routes();if(seq_page==2)sequence_focus();else if(seq_page<=4||seq_page==SEQ_TOOLS_PAGE)sequence_pick();if(seq_page==SEQ_TOOLS_PAGE)tool_last=sequence_step;if(seq_page==4&&!pattern_initialized)pattern_refresh();if(seq_page==6&&!song_indexed)song_prepare();if(seq_page==7&&!song_files_ready)song_file_refresh();if(seq_page==8&&!scene_indexed)scene_prepare();if(seq_page==10&&!scene_files_ready)scene_file_refresh();if(seq_page==TAKE_FILE_PAGE)take_file_refresh();if(seq_page==TAKE_ARR_PAGE)take_arr_focus();if(seq_page==AUTO_PAGE)automation_pick();dirty=1;}
        return;
    }
    if(take_page()){take_knobs(k);return;}
    if(seq_page==AUTO_PAGE){if(!take_active())automation_knobs(k);return;}
    if(take_active()){if(take_recording&&seq_page==6)song_knobs(k);else if(take_recording&&seq_page==8)scene_knobs(k);return;}
    if(seq_page==SEQ_TOOLS_PAGE){tool_knobs(k);return;}
    if(seq_page>=8){scene_knobs(k);return;}
    if(seq_page>=5){song_knobs(k);return;}
    if(seq_page==4){pattern_knobs(k);return;}
    sequence_knobs(k);
}
static void home_knobs(const int32_t k[7]){
    if(about){if(k[3]<0||k[5]){about=0;dirty=1;}return;}
    if(calibration==1){if(k[3]<0||k[5]){calibration=hold_armed=0;dirty=1;}return;}
    if(k[5]){if(ui_page_turn(&home_page,k[5],3)){meter_rejected=0;dirty=1;}return;}
    if(!home_page){
        if(k[0]){hold_setting=clamped(hold_setting,k[0],3);dirty=1;}
        if(k[1]){knob_speed=k[1]>0;dirty=1;}
        if(k[2]){led_setting=clamped(led_setting,k[2],2);led_dim_us=led_setting*3u;dirty=1;}
        if(k[3]>0){calibration=1;dirty=1;}
    }else if(home_page==1){
        if(k[0]){audio_mono=k[0]>0;dirty=1;}
        if(k[1]){speaker_eq=clamped(speaker_eq,k[1],2);dirty=1;}
        if(k[2]){mix_gain=clamped(mix_gain,k[2],2);dirty=1;}
        if(k[3]>0){about=1;dirty=1;}
    }else{
        if(k[0]){metronome_volume=clamped(metronome_volume,k[0],100u);dirty=1;}
        if(k[1]||k[2]){
            unsigned beats=1u+clamped(macros.meter_beats-1u,k[1],15u);
            unsigned unit=macros.meter_unit,idx=unit==2u?0u:unit==4u?1u:unit==8u?2u:3u;
            unit=2u<<clamped(idx,k[2],3u);
            uint32_t ie=fm1_icfg();fm1_irq_off();
            if(take_active()||sequence_busy()||song_run||scene_mode||pattern_loading||preview||buffering||!pv_set_meter(&player,beats,unit))meter_rejected=1;
            else{macros.meter_beats=(uint8_t)beats;macros.meter_unit=(uint8_t)unit;meter_rejected=0;}
            fm1_icfg_set(ie);fm1_irq_on();dirty=1;
        }
        if(k[3]){metronome_always=k[3]>0;dirty=1;}
        if(k[4]){metronome_countin=clamped(metronome_countin,k[4],2u);dirty=1;}
    }
}
static int has_source(const st_track *t){
    if(t->mode==ST_CLASSIC)return !!t->classic.cluster;
    if(t->mode==ST_MULTI)return !!t->instrument;
    for(unsigned n=0;n<128;n++)if(t->map[n].cluster)return 1;
    return 0;
}
/* All CC writes use the same bounded parameter interface as panel edits.
   Only foreground owns the bank; the audio IRQ sees short atomic updates. */
/* Pattern automation changes the render state, not the saved base mixer.
 * No USB, UI painting or project mutation in the sample-clock callback. */
static unsigned param_value(unsigned track,unsigned id){
    if(track<PV_TRACKS&&id<CT_BPM&&render_gate==1u)return cc_live_get(id,&player.track[track]);
    return cc_get(id,&tracks[track<PV_TRACKS?track:0],&project_eq,&macros);
}
static unsigned motion_value_for(unsigned track,unsigned id,unsigned *overridden){
    unsigned key=track*SQ_AUTO_TARGETS+id;
    *overridden=1;
    if(take_work&&take_recording&&(take_work->cap.motion_mask[track]&(1u<<id)))return take_work->cap.motion_value[key];
    if(take_work&&take_playing&&(take_work->edit.motion_mask[track]&(1u<<id)))return take_work->edit.motion_value[key];
    if(song_motion_started&&song_auto_mode!=2&&song_motion_cursor[key]){
        const sq_note *a=&sequence_bank.event[song_motion_cursor[key]-1u];
        if(a->velocity!=SG_AUTO_RELEASE){
            unsigned v=a->velocity;
            if((a->phase&128u)&&a->next){
                const sq_note *b=&sequence_bank.event[a->next-1u];
                unsigned first=sg_motion_step(a),last=sg_motion_step(b);
                if(b->velocity!=SG_AUTO_RELEASE&&song_motion_last>=first&&song_motion_last<last){
                    int delta=(int)b->velocity-(int)v;
                    v=(unsigned)((int)v+delta*(int)(song_motion_last-first)/(int)(last-first));
                }
            }return v;
        }
    }
    if(pattern_motion_mask[track]&(1u<<id))return pattern_motion_values[key];
    *overridden=0;return cc_get(id,&tracks[track],&project_eq,&macros);
}
static unsigned motion_override(unsigned track,unsigned id){
    unsigned key=track*SQ_AUTO_TARGETS+id,bit=1u<<id;
    if(take_work&&((take_recording&&(take_work->cap.motion_mask[track]&bit))||(take_playing&&(take_work->edit.motion_mask[track]&bit))))return 1;
    if(song_motion_started&&song_auto_mode!=2&&song_motion_cursor[key]&&sequence_bank.event[song_motion_cursor[key]-1u].velocity!=SG_AUTO_RELEASE)return 1;
    return !!(pattern_motion_mask[track]&bit);
}
static void motion_apply(unsigned track,unsigned id){
    unsigned overridden;
    pv_track *rt=&player.track[track];
    unsigned value=motion_value_for(track,id,&overridden),changed=cc_live_get(id,rt)!=value;
    unsigned old_type=rt->fx.type;
    if(changed)cc_live_set(id,rt,value);
    /* Do not re-evaluate cutoff/resonance interpolation just to discover
       whether a layer owns that parameter. Preserve implicit LP enable. */
    if(id==CT_FILTER||id==CT_CUTOFF||id==CT_RESONANCE){
        unsigned filter_override,type=id==CT_FILTER?value:motion_value_for(track,CT_FILTER,&filter_override);
        if(id==CT_FILTER)filter_override=overridden;
        if(!filter_override&&!type&&(motion_override(track,CT_CUTOFF)||motion_override(track,CT_RESONANCE)))type=1;
        rt->fx.type=(uint8_t)type;
    }
    if((changed||old_type!=rt->fx.type)&&((screen==FX&&track==active_slot)||screen==GLO))dirty=1;
}
static void song_motion_reset(void){
    if(song_motion_started){
        song_motion_started=0;
        for(unsigned t=0;t<SQ_TRACKS;t++)for(uint32_t bits=song_motion_lanes[t];bits;bits&=bits-1u){
            unsigned id=sq_first_bit(bits),key=t*SQ_AUTO_TARGETS+id;
            if(song_motion_cursor[key])motion_apply(t,id);
        }
    }
    memset(song_motion_cursor,0,sizeof song_motion_cursor);
    memset(song_motion_lanes,0,sizeof song_motion_lanes);song_motion_last=UINT32_MAX;
}
static void motion_tick(void *ctx,uint32_t now){
    (void)ctx;if(take_playing&&player.motion_grid&&(int32_t)(now-player.motion_deadline)>=0)take_motion_tick(now);
    if(song_run!=1||!sequence_transport.running){if(song_motion_started)song_motion_reset();return;}
    if(!song_motion_started){
        if(sequence_transport.launch_serial==song_seen_launch)return;
        song_motion_origin=sequence_transport.launch_time;song_motion_started=1;song_motion_last=UINT32_MAX;
        for(unsigned t=0;t<SQ_TRACKS;t++)for(unsigned id=0;id<SQ_AUTO_TARGETS;id++)
            if(song_motion.head[t*SQ_AUTO_TARGETS+id])song_motion_lanes[t]|=1u<<id;
    }
    unsigned step=(now-song_motion_origin)/SQ_PHASES;
    if(step==song_motion_last)return;
    song_motion_last=step;
    if(song_auto_mode==2||!song_motion.count)return;
    for(unsigned t=0;t<SQ_TRACKS;t++)for(uint32_t bits=song_motion_lanes[t];bits;bits&=bits-1u){
        unsigned id=sq_first_bit(bits),k=t*SQ_AUTO_TARGETS+id;
        unsigned prev=song_motion_cursor[k],i=prev?sequence_bank.event[prev-1u].next:song_motion.head[k];
        while(i&&sg_motion_step(&sequence_bank.event[i-1u])<=step){song_motion_cursor[k]=(uint16_t)i;i=sequence_bank.event[i-1u].next;}
        if(song_motion_cursor[k]&&(prev!=song_motion_cursor[k]||(sequence_bank.event[prev-1u].phase&128u)))motion_apply(t,id);
    }
}
static void automation_emit(void *ctx,unsigned kind,unsigned track,unsigned id,unsigned value){
    (void)ctx;if(track>=PV_TRACKS)return;
    if(kind==SQ_AUTO_RESET){
        uint32_t old=pattern_motion_mask[track];pattern_motion_mask[track]=0;
        for(;old;old&=old-1u)motion_apply(track,sq_first_bit(old));
    }else if(id<SQ_AUTO_TARGETS){
        unsigned bit=1u<<id,key=track*SQ_AUTO_TARGETS+id;
        if(value==SQ_AUTO_RELEASE){
            if(!(pattern_motion_mask[track]&bit))return;
            pattern_motion_mask[track]&=~bit;
        }else{
            if((pattern_motion_mask[track]&bit)&&pattern_motion_values[key]==value)return;
            pattern_motion_values[key]=(uint8_t)value;pattern_motion_mask[track]|=bit;
        }
        motion_apply(track,id);
    }
}
static void param_apply(unsigned track,unsigned id,unsigned value){
    if(take_active()&&(take_playing||track>=PV_TRACKS||id>=SQ_AUTO_TARGETS))return;
    st_track *t=&tracks[track<PV_TRACKS?track:0];
    uint32_t ie=fm1_icfg();fm1_irq_off();
    unsigned capture=auto_mode==1&&track<PV_TRACKS&&id<SQ_AUTO_TARGETS&&render_gate==1u&&
        sequence_transport.running&&!sequence_transport.scene&&!song_run&&!scene_mode&&sequence_transport.pattern==sequence_pattern;
    if(take_recording&&take_type!=LT_ARR&&track<PV_TRACKS&&id<SQ_AUTO_TARGETS){
        (void)take_motion_capture(track,id,value);
    }else if(song_auto_mode==1&&song_motion_started&&song_run==1&&track<PV_TRACKS&&id<SQ_AUTO_TARGETS){
        unsigned key=track*SQ_AUTO_TARGETS+id;
        if(song_motion_undo.count)sg_motion_clear(&song_motion_undo,&sequence_bank,0,SG_AUTO_KEYS,UINT32_MAX);
        int rc=sg_motion_put_cursor(&song_motion,&sequence_bank,key,song_motion_last,value,auto_linear==1,&song_motion_cursor[key]);
        if(rc==1){song_dirty=1;song_motion_lanes[track]|=1u<<id;
            motion_apply(track,id);auto_status="SONG MOTION RECORDED";
        }else{song_auto_mode=0;auto_status="AUTOMATION FULL // REC OFF";}
    }else if(capture){
        unsigned step=sequence_transport.step[track],p=sequence_transport.pattern;
        int rc=sq_put_timed(&sequence_bank,p,track,step,SQ_AUTO_FIRST+id,value,1u+(auto_linear==1),0);
        if(rc==1){
            pattern_dirty|=1u<<p;sequence_revision++;
            sequence_transport.auto_ramps[track]&=~(1u<<id);
            sequence_transport.auto_active|=1u<<track;automation_emit(&player,SQ_AUTOMATION,track,id,value);
            auto_status="MOTION RECORDED";
        }else{auto_mode=0;auto_status=sequence_status="AUTOMATION FULL // REC OFF";}
    }else{
        cc_set(id,t,&project_eq,&macros,value);
        if((id==CT_CUTOFF||id==CT_RESONANCE)&&!t->fx.type)t->fx.type=1;
        if(id==CT_BPM){effects.bpm=macros.bpm;pv_set_bpm(&player,macros.bpm);}
        if(track<PV_TRACKS&&render_gate==1u){if(id<SQ_AUTO_TARGETS)motion_apply(track,id);else cc_live_set(id,&player.track[track],value);}
    }
    fm1_icfg_set(ie);fm1_irq_on();dirty=1;
}
static int macro_target(unsigned id){
    if(rec_wait!=2||macros.count>=CC_MAX||id>=CT_COUNT)return 0;
    cc_row *r=&macros.row[macros.count];*r=(cc_row){rec_cc,rec_ch,id>=CT_BPM?CC_GLOBAL:active_slot,id,CC_ON,0,127};
    rec_pick=macros.count++;rec_wait=0;rec_settle=fm1_ticks();cc_rt=(cc_runtime){0};enter_screen(LFO);return 1;
}
static void cc_service(void){
    for(unsigned budget=0;budget<8&&cc_rd!=cc_wr;budget++){
        __asm__ volatile("" ::: "memory");uint32_t e=cc_events[cc_rd&15u];cc_rd++;
        if(preview||buffering||auto_pending)continue;
        unsigned ch=(e>>14)&15,cc=(e>>7)&127,v=e&127;
        if(rec_wait==1&&screen==LFO){rec_cc=cc;rec_ch=ch;rec_wait=2;dirty=1;continue;}
        for(unsigned i=0;i<macros.count;i++){
            const cc_row *r=&macros.row[i];unsigned value;
            if(cc_match(r,&cc_rt,i,ch,cc,v,&value)&&value!=param_value(r->track,r->target))param_apply(r->track,r->target,value);
        }
    }
}
static void automation_pick(void){
    unsigned song_object=auto_page==1||(auto_page==3&&auto_manage_song==1);
    if(auto_page==3&&auto_manage_song==2)return;
    if(song_object){
        const sq_note *a=sg_motion_get(&song_motion,&sequence_bank,active_slot*SQ_AUTO_TARGETS+auto_target,auto_step_pick);
        auto_value=a&&a->velocity!=SG_AUTO_RELEASE?a->velocity:cc_get(auto_target,&tracks[active_slot],&project_eq,&macros);
        auto_linear=a?(a->velocity==SG_AUTO_RELEASE?2u:a->phase>>7):0;return;
    }
    unsigned len=sequence_bank.length[sequence_pattern][active_slot];
    if(auto_step_pick>=len)auto_step_pick=len-1u;
    const sq_note *a=sq_get(&sequence_bank,sequence_pattern,active_slot,auto_step_pick,SQ_AUTO_FIRST+auto_target);
    auto_value=a&&a->velocity!=SQ_AUTO_RELEASE?a->velocity:cc_get(auto_target,&tracks[active_slot],&project_eq,&macros);
    auto_linear=a?(a->velocity==SQ_AUTO_RELEASE?2u:!!(a->duration&SQ_AUTO_LINEAR)):0;
}
static void automation_knobs(const int32_t *k){
    if(k[5]){if(ui_page_turn(&auto_page,k[5],4)){auto_confirm=0;auto_step_pick=0;if(auto_page==2)take_auto_focus();else automation_pick();dirty=1;}return;}
    if(auto_page==2){take_auto_knobs(k);return;}
    if(k[4]){active_slot=clamped(active_slot,k[4],PV_TRACKS-1u);automation_pick();}
    if(auto_page==3){
        if(k[0]){auto_manage_song=clamped(auto_manage_song,k[0],2);if(auto_manage_song==2){if(take_work&&take_work->edit.selected_valid&&lt_is_motion(&take_work->edit.selected))auto_step_pick=take_work->edit.selected.at;else auto_step_pick=0;}automation_pick();}
        if(k[1])auto_scope=clamped(auto_scope,k[1],3);
        if(k[2]){auto_target=clamped(auto_target,k[2],SQ_AUTO_TARGETS-1u);automation_pick();}
        if(k[3])auto_step_pick=clamped(auto_step_pick,k[3],auto_manage_song==2?LT_MAX_TIME:auto_manage_song?SG_AUTO_MAX_STEP:sequence_bank.length[sequence_pattern][active_slot]-1u);
        if(k[0]||k[1]||k[2]||k[3]||k[4])auto_confirm=0;
        dirty=1;return;
    }
    if(k[0]||k[1]){auto_target=clamped(auto_target,k[0],SQ_AUTO_TARGETS-1u);auto_step_pick=clamped(auto_step_pick,k[1],auto_page==1?SG_AUTO_MAX_STEP:sequence_bank.length[sequence_pattern][active_slot]-1u);automation_pick();}
    if(k[2])auto_value=clamped(auto_value,k[2],cc_specs[auto_target].max);
    if(k[3])auto_linear=clamped(auto_linear,k[3],2u);
    if(k[6]){
        if(sequence_busy()||song_run||scene_mode||pattern_loading)auto_status="STOP TO CHANGE MODE";
        else{
            unsigned mode=clamped(auto_page==1?song_auto_mode:auto_mode,k[6],2);
            uint32_t ie=fm1_icfg();fm1_irq_off();
            if(auto_page==1){song_auto_mode=mode;if(mode==1)auto_mode=0;}
            else {auto_mode=mode;if(mode==1)song_auto_mode=0;}
            pv_seq_auto_enable(&player,auto_mode!=2);sequence_transport.auto_enabled=auto_mode!=2;fm1_icfg_set(ie);fm1_irq_on();
            auto_status=mode==1?"ARMED // PLAY THEN TURN KNOBS":mode==2?"MOTION BYPASSED":"MOTION ENABLED";
        }
    }dirty=1;
}
/* Keep detached song points as one reversible clear until the next song edit.
 * They retain their allocator ownership, never overwrite active note nodes. */
static unsigned song_clear_undo(unsigned first,unsigned last,unsigned step){
    sg_motion_clear(&song_motion_undo,&sequence_bank,0,SG_AUTO_KEYS,UINT32_MAX);
    for(unsigned k=first;k<last;k++){
        uint16_t *link=&song_motion.head[k],*tail=&song_motion_undo.head[k];
        while(*link){uint16_t i=*link;sq_note *a=&sequence_bank.event[i-1u];
            if(step!=UINT32_MAX&&sg_motion_step(a)!=step){link=&a->next;continue;}
            *link=a->next;*tail=i;tail=&a->next;*tail=0;song_motion.count--;song_motion_undo.count++;
        }
    }return song_motion_undo.count;
}
static unsigned song_clear_restore(void){
    unsigned n=song_motion_undo.count;
    for(unsigned k=0;k<SG_AUTO_KEYS;k++){
        uint16_t *link=&song_motion.head[k];
        while(song_motion_undo.head[k]){
            uint16_t i=song_motion_undo.head[k];sq_note *a=&sequence_bank.event[i-1u];
            song_motion_undo.head[k]=a->next;
            while(*link&&sg_motion_step(&sequence_bank.event[*link-1u])<sg_motion_step(a))link=&sequence_bank.event[*link-1u].next;
            a->next=*link;*link=i;link=&a->next;
        }
    }song_motion.count+=n;song_motion_undo.count=0;return n;
}
static void automation_buttons(unsigned b){
    if(sequence_busy()||song_run||scene_mode||pattern_loading){auto_status="STOP TO EDIT POINTS";dirty=1;return;}
    unsigned p=sequence_pattern,t=active_slot;
    if(auto_page==2){take_auto_buttons(b);return;}
    if(auto_page==3){
        if(auto_manage_song==2){take_clear_action(b);return;}
        if(b&PREV){
            if(auto_confirm){auto_confirm=0;auto_status="CLEAR CANCELLED";}
            else if(auto_manage_song){if(song_clear_restore()){song_dirty=1;auto_status="CLEAR UNDONE";}else auto_status="NOTHING TO UNDO";}
            else if(auto_clear_pattern==p&&auto_clear_revision==sequence_revision&&sequence_tools&&sqe_undo(sequence_tools,&sequence_bank,p,0)==1){pattern_dirty|=1u<<p;sequence_revision++;auto_clear_pattern=SQ_PATTERNS;auto_status="CLEAR UNDONE";}
            else auto_status="NOTHING TO UNDO";
            dirty=1;return;
        }
        if(!auto_confirm){auto_confirm=1;auto_status="OCT+ AGAIN TO CLEAR // OCT- CANCEL";dirty=1;return;}
        auto_confirm=0;
        unsigned first=auto_scope==3?0:t*SQ_AUTO_TARGETS+(auto_scope<2?auto_target:0);
        unsigned last=auto_scope==3?SG_AUTO_KEYS:auto_scope==2?(t+1u)*SQ_AUTO_TARGETS:first+1u;
        unsigned removed=0;
        if(auto_manage_song){removed=song_clear_undo(first,last,auto_scope?UINT32_MAX:auto_step_pick);if(removed)song_dirty=1;}
        else{
            if(!tools_begin()){auto_status="UNDO WORKSPACE REQUIRED";dirty=1;return;}
            for(unsigned key=first;key<last;key++)for(unsigned step=0;step<SQ_STEPS;step++)
                if(auto_scope||step==auto_step_pick)removed+=sq_remove(&sequence_bank,p,key/SQ_AUTO_TARGETS,step,SQ_AUTO_FIRST+key%SQ_AUTO_TARGETS)==1;
            if(removed){pattern_dirty|=1u<<p;sequence_revision++;sqe_commit(sequence_tools);auto_clear_pattern=p;auto_clear_revision=sequence_revision;}
        }
        auto_status=removed?"AUTOMATION CLEARED // OCT- UNDO":"NO POINTS IN SCOPE";dirty=1;return;
    }
    if(auto_page==1){
        unsigned key=t*SQ_AUTO_TARGETS+auto_target;
        int rc;
        if(b&NEXT){sg_motion_clear(&song_motion_undo,&sequence_bank,0,SG_AUTO_KEYS,UINT32_MAX);rc=sg_motion_put(&song_motion,&sequence_bank,key,auto_step_pick,auto_linear==2?SG_AUTO_RELEASE:auto_value,auto_linear==1);}
        else rc=(int)song_clear_undo(key,key+1u,auto_step_pick);
        if(rc==1)song_dirty=1;
        auto_status=rc==1?(b&NEXT?"SONG POINT SET":"SONG POINT REMOVED"):"NO CHANGE";dirty=1;return;
    }
    unsigned hist=tools_begin();
    unsigned len=sequence_bank.length[p][t];if(auto_step_pick>=len)auto_step_pick=len-1u;
    uint32_t ie=fm1_icfg();fm1_irq_off();
    int rc=b&NEXT?sq_put_timed(&sequence_bank,p,t,auto_step_pick,SQ_AUTO_FIRST+auto_target,auto_linear==2?SQ_AUTO_RELEASE:auto_value,1u+(auto_linear==1),0):
        sq_remove(&sequence_bank,p,t,auto_step_pick,SQ_AUTO_FIRST+auto_target);
    if(rc==1){pattern_dirty|=1u<<p;sequence_revision++;}
    fm1_icfg_set(ie);fm1_irq_on();
    if(rc==1&&hist)sqe_commit(sequence_tools);
    auto_status=rc==1?(b&NEXT?"POINT SET":"POINT REMOVED"):b&NEXT?"AUTOMATION FULL":"NO POINT";
    if(b&PREV)automation_pick();
    dirty=1;
}
static void rec_knobs(const int32_t k[7]){
    if(rec_settle){uint32_t now=fm1_ticks();if(now-rec_settle<160u*TICKS_MS){rec_settle=now;return;}rec_settle=0;}
    if(rec_delete||rec_wait||!macros.count)return;
    if(k[5])rec_pick=clamped(rec_pick,k[5],macros.count-1);
    cc_row *r=&macros.row[rec_pick];
    if(k[4]||k[6])r->flags=(r->flags&~CC_ON)|((k[6]?k[6]:k[4])>0?CC_ON:0);
    if(k[0])r->flags=(r->flags&~CC_TOGGLE)|(k[0]>0?CC_TOGGLE:0);
    if(k[1])r->lo=clamped(r->lo,k[1],127);
    if(k[2])r->hi=clamped(r->hi,k[2],127);
    if(k[3])r->flags=(r->flags&~CC_REVERSE)|(k[3]>0?CC_REVERSE:0);
    cc_rt=(cc_runtime){0};dirty=1;
}
static void rec_buttons(unsigned b){
    if(rec_delete){
        if(b&NEXT){for(unsigned i=rec_pick;i+1<macros.count;i++)macros.row[i]=macros.row[i+1];macros.count--;macros.row[macros.count]=(cc_row){0};if(rec_pick>=macros.count)rec_pick=macros.count?macros.count-1:0;cc_rt=(cc_runtime){0};}
        if(b&(NEXT|PREV))rec_delete=0;
    }else if(b&PREV){if(rec_wait)rec_wait=0;else if(macros.count)rec_delete=1;}
    else if((b&NEXT)&&!rec_wait&&macros.count<CC_MAX)rec_wait=1;
    dirty=1;
}
static void glo_knobs(const int32_t k[6]){
    if(take_active()){glo_page=1;if(k[4])active_slot=clamped(active_slot,k[4],PV_TRACKS-1);if(take_recording)for(unsigned i=0;i<2;i++)if(k[i])param_apply(active_slot,CT_VOLUME+i,clamped(param_value(active_slot,CT_VOLUME+i),k[i],cc_specs[CT_VOLUME+i].max));dirty=1;return;}
    if(k[5]){if(ui_page_turn(&glo_page,k[5],5)){perf_write_confirm=0;dirty=1;}return;}
    if(glo_page==4){if(k[3]&&rec_wait!=2){perf_write_confirm=k[3]>0;dirty=1;}return;}
    if(glo_page==3){if(k[3]>0&&rec_wait!=2)perf_run();return;}
    if(glo_page==2){
        for(unsigned i=0;i<4;i++)if(k[i]&&macro_target(CT_EQ_LOW+i))return;
        uint32_t ie=fm1_icfg();fm1_irq_off();
        if(k[0])project_eq.low=(int8_t)((int)clamped(project_eq.low+15,k[0],30)-15);
        if(k[1])project_eq.mid=(int8_t)((int)clamped(project_eq.mid+15,k[1],30)-15);
        if(k[2])project_eq.high=(int8_t)((int)clamped(project_eq.high+15,k[2],30)-15);
        if(k[3])project_eq.on=k[3]>0;
        fm1_icfg_set(ie);fm1_irq_on();dirty=1;return;
    }
    if(k[4]){active_slot=clamped(active_slot,k[4],PV_TRACKS-1);dirty=1;}
    st_track *t=&tracks[active_slot];
    unsigned old_channel=t->channel,old_enabled=t->enabled,old_gate=t->gate;
    if(!glo_page){
        /* K1 is deliberately read-only here: PRESETS in ENV changes mode. */
        if(k[1]){t->channel=(uint8_t)clamped(t->channel,k[1],15);dirty=1;}
        if(k[2]){t->enabled=k[2]>0;dirty=1;}
        if(k[3]&&t->mode!=ST_MAP){t->gate=k[3]>0;dirty=1;}
        if(old_channel==t->channel&&old_enabled==t->enabled&&old_gate==t->gate)return;
        unsigned bit=1u<<active_slot;
        if(!playing){if(has_source(t))request_prepare();return;}
        if(t->enabled&&!(prepared_mask&bit)){if(has_source(t))request_prepare();return;}
        /* Existing cached source: make routing/enable changes live without
           invalidating other tracks or leaving a voice on the old channel. */
        uint32_t ie=fm1_icfg();fm1_irq_off();
        pv_stop_track(&player,active_slot);
        player.track[active_slot].channel=t->channel;
        if(t->enabled)player.mask|=bit;else player.mask&=~bit;
        if(t->mode!=ST_MAP&&t->gate)gate_mask|=bit;else gate_mask&=~bit;
        fm1_icfg_set(ie);fm1_irq_on();
        return;
    }
    for(unsigned i=0;i<4;i++)if(k[i]&&macro_target(CT_VOLUME+i))return;
    for(unsigned i=0;i<4;i++)if(k[i]){
        unsigned id=CT_VOLUME+i;
        param_apply(active_slot,id,clamped(param_value(active_slot,id),k[i],cc_specs[id].max));
    }
}
#define CT_NONE 255u
static const uint8_t fx_targets[9][4]={
 {CT_DRIVE,CT_DRIVE_SHAPE,CT_DRIVE_TONE,CT_DRIVE_MIX},
 {CT_DELAY,CT_DELAY_TIME,CT_DELAY_FEEDBACK,CT_DELAY_SYNC},
 {CT_REVERB,CT_REVERB_SIZE,CT_REVERB_DECAY,CT_REVERB_DAMP},
 {CT_CHORUS,CT_CHORUS_RATE,CT_CHORUS_DEPTH,CT_CHORUS_WIDTH},
 {CT_CUTOFF,CT_FILTER,CT_FILTER_MIX,CT_NONE},
 {CT_RESONANCE,CT_CUTOFF,CT_FILTER,CT_FILTER_MIX},
 {CT_CRUSH,CT_CRUSH_MIX,CT_NONE,CT_NONE},
 {CT_DOWN,CT_DOWN_MIX,CT_NONE,CT_NONE},
 {CT_BPM,CT_NONE,CT_NONE,CT_NONE}
};
static void effect_knobs(const int32_t k[6]){
    if(k[5]){if(ui_page_turn(&fx_page,k[5],9))dirty=1;return;}
    if(k[4]){active_slot=clamped(active_slot,k[4],PV_TRACKS-1);dirty=1;}
    if(take_active()&&(take_playing||fx_page==8))return;
    if(fx_page==8&&rec_wait!=2&&(k[1]||k[2]||k[3])){
        st_track *t=&tracks[active_slot];
        t->quantize=(uint8_t)clamped(t->quantize,k[1],PV_TIMING_MAX);
        t->sync=(uint8_t)clamped(t->sync,k[2],PV_TIMING_MAX);
        uint32_t ie=fm1_icfg();fm1_irq_off();
        if(render_gate==1u){
            pv_set_timing(&player,active_slot,t->quantize,t->sync);
            if(k[3]>0&&!take_active())pv_reset_grid(&player);
        }
        fm1_icfg_set(ie);fm1_irq_on();dirty=1;
    }
    for(unsigned i=0;i<4;i++)if(k[i]){
        unsigned id=fx_targets[fx_page][i];if(id==CT_NONE)continue;
        if(macro_target(id))return;
        unsigned track=id>=CT_BPM?CC_GLOBAL:active_slot;
        unsigned value=param_value(track,id);
        param_apply(track,id,clamped(value,k[i],cc_specs[id].max));

    }
}
/* SELECT retains page navigation. All SEL file actions are available
   only during quiet/idle intervals; no action stops a sounding voice. */
static lb_item sel_item(const sb_row *r){
    return (lb_item){.entry=r->entry,.parent=r->parent,.dir=!!(r->flags&SB_DIR)};
}
static unsigned sel_max_name(void){return sel_job.op==LB_RENAME&&!sel_job.source.dir?18u:22u;}
static void sel_msg(const char *s,unsigned warning){sel_status=s;sel_warning=warning;dirty=1;}
static void sel_open_modal(unsigned mode){sel_modal=mode;sel_status=0;sel_warning=0;ui_modal_clear(38,184);dirty=1;}
static void sel_finish_modal(void){sel_modal=0;ui_modal_clear(38,184);dirty=1;}
static void sel_init_name(const char *name){
    unsigned max=sel_max_name(),n=0,len=0;while(name[len])len++;
    if(max==18&&len>=4)len-=4;
    memset(sel_name,' ',22);sel_name[22]=0;
    while(n<max&&n<len){sel_name[n]=name[n];n++;}
    if(max==18)memcpy(sel_name+18,".WAV",4);
    sel_cursor=n<max?n:max-1;
    sel_open_modal(SEL_NAME);
}
static int sel_make_name(void){
    unsigned n=sel_max_name();while(n&&sel_name[n-1]==' ')n--;
    memcpy(sel_job.name,sel_name,n);sel_job.name[n]=0;
    if(n&&sel_max_name()==18)memcpy(sel_job.name+n,".WAV",5);
    return n&&mf_mut_legal(sel_job.name);
}
static unsigned sel_mutable(const sb_row *r){return r&&!(r->flags&(SB_PROTECTED|SB_PROJECT));}
static void sel_clip_action(const sb_row *r,unsigned op,int steps){
    if(steps<0){sel_clip_op=0;sel_msg("CLIPBOARD CLEARED",0);return;}
    if(!sel_clip_op||sel_clip_op!=op){
        if(!sel_mutable(r)){sel_msg("PROTECTED ITEM",1);return;}
        sel_clip=*r;sel_clip_op=op;sel_msg(op==LB_COPY?"COPY: SELECT DESTINATION":"MOVE: SELECT DESTINATION",0);return;
    }
    if(!r||r->category==ST_PROJECTS||(r->flags&SB_PROJECT)){sel_msg("SELECT LIBRARY DESTINATION",1);return;}
    sel_job=(lb_job){.source=sel_item(&sel_clip),.dest=(r->flags&SB_DIR)?r->entry.cluster:r->parent,.op=op};
    memcpy(sel_job.name,sel_clip.entry.name,sizeof sel_job.name);
    if(sel_job.dest==sel_job.source.parent){sel_msg("CHOOSE DIFFERENT FOLDER",1);return;}
    sel_open_modal(SEL_CONFIRM);
}
static int sel_knobs(const int32_t k[7]){
    if(sel_modal){
        if(sel_modal==SEL_NAME){
            static const char chars[]="ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_- .";
            if(k[0])sel_cursor=clamped(sel_cursor,k[0],sel_max_name()-1);
            if(k[1]){
                unsigned at=0;while(at<39&&chars[at]!=sel_name[sel_cursor])at++;
                int n=(int)at+k[1];while(n<0)n+=40;sel_name[sel_cursor]=chars[n%40];
            }
            if(k[0]||k[1]){sel_status=0;dirty=1;}
        }else if(sel_modal==SEL_SHIFT&&k[0]){
            sel_job.shift=(int)clamped((unsigned)(sel_job.shift+127),k[0],254)-127;sel_status=0;dirty=1;
        }
        return 0;
    }
    if(sel_refresh_pending){if(k[4]||k[0]||k[1]||k[2]||k[3]||k[6])sel_busy();return 0;}
    if(k[4]){
        const sb_tree *t=&sel_tree;int step=k[4];
        unsigned need=step<0?(unsigned)(-step)>t->index-t->top:
            t->more&&(unsigned)step>=t->count-(t->index-t->top);
        unsigned paused=0;
        if(need&&!sel_lock(&paused)){sel_busy();return 0;}
        int rc=sb_move(&vol,&catalog,&sel_tree,step);
        if(need){buffering=0;resume_performance(paused);}
        sel_status=0;sel_warning=0;dirty=1;if(rc)return -1;
    }
    if(!(k[0]||k[1]||k[2]||k[3]||k[6]))return 0;
    if(!sel_quiet()){sel_busy();return 0;}
    const sb_row *r=sb_selected(&sel_tree);
    if(k[0])sel_clip_action(r,LB_COPY,k[0]);
    else if(k[3])sel_clip_action(r,LB_MOVE,k[3]);
    else if(k[1]){
        if(!sel_mutable(r)){sel_msg("PROTECTED ITEM",1);return 0;}
        sel_job=(lb_job){.source=sel_item(r),.dest=r->parent,.op=LB_RENAME};
        sel_init_name(r->entry.name);
    }else if(k[2]){
        if(!r||(r->flags&SB_PROTECTED)){sel_msg("PROTECTED ITEM",1);return 0;}
        sel_job=(lb_job){.source=sel_item(r),.op=LB_DELETE};sel_open_modal(SEL_CONFIRM);
    }else if(k[6]){
        if(!r||!(r->flags&SB_DIR)||r->category==ST_PROJECTS){sel_msg("SELECT LIBRARY FOLDER",1);return 0;}
        if(r->category==ST_INSTRUMENTS&&r->depth==1){
            sel_job=(lb_job){.source=sel_item(r),.op=LB_RENUMBER,.shift=0};sel_open_modal(SEL_SHIFT);
        }else{
            sel_job=(lb_job){.dest=r->entry.cluster,.op=LB_NEW};sel_init_name("FOLDER1");
        }
    }
    return 0;
}
static void sel_change(void *ctx,const lb_item *old,const lb_item *next){
    (void)ctx;lb_repair(&vol,&catalog,tracks,old,next);
    /* The most-recent REC shortcut uses a fixed recording folder scheme;
       invalidate it only when the tracked entry or its bank changed. */
    if(record_last.cluster&&((old->dir&&old->entry.cluster==record_last_folder)||
        (!old->dir&&old->parent==record_last_folder&&old->entry.cluster==record_last.cluster))){
        record_last=(mf_entry){0};record_last_folder=0;record_last_bank=0;
    }
    if(old->dir&&(!next||next->entry.cluster!=old->entry.cluster)){
        for(unsigned i=0;i<SB_DEPTH;i++)if(sel_tree.expanded[i]==old->entry.cluster){
            for(unsigned j=i;j<SB_DEPTH;j++)sel_tree.expanded[j]=0;
            break;
        }
    }
}
static void sel_progress(void *ctx,unsigned p){
    (void)ctx;if(sel_percent==p)return;
    if(sel_percent==UINT32_MAX){
        ui_modal_clear(38,184);textline(84,"USB LIBRARY OPERATION",WHITE,1);
        ui_border(8,122,224,18,BLUE);lcd_fill(9,123,222,16,BG);lcd_sync();
    }
    char pct[]="000%";pct[0]=(char)('0'+p/100);pct[1]=(char)('0'+p/10%10);pct[2]=(char)('0'+p%10);
    text_region(8,104,224,pct,WHITE,0,2,1);
    unsigned last=sel_percent==UINT32_MAX?0:222u*sel_percent/100u,now=222u*p/100u;
    if(now>last){lcd_fill(9+last,123,now-last,16,GREEN);lcd_sync();}
    sel_percent=p;fm1_wdt_feed();
}
static int sel_run(void){
    unsigned paused;if(!sel_lock(&paused)){sel_busy();return 0;}
    /* No voices or queued notes remain. Invalidate prepared tables before
       borrowing the audio arena, and suppress any USB refill/UI recursion. */
    request_prepare();auto_pending=0;buffering=1;perf_live=0;
    memset(&player,0,sizeof player);vol.errors=0;sel_percent=UINT32_MAX;
    probe_status("CHECKING LIBRARY");
    const lb_callbacks cb={sel_change,sel_progress,0};
    int rc=lb_execute(&vol,&catalog,project_name,&sel_job,&arena.library,write_sector,sync_usb,&cb);
    unsigned partial=arena.library.completed;
    if(rc==LB_DIRTY)vol.write_failed=1;
    if(sel_percent!=UINT32_MAX)ui_modal_clear(38,184);
    if(!vol.write_failed&&!sie_fault&&!vol.errors&&(rc==LB_OK||rc==LB_PARTIAL||partial)){
        if(sel_job.op==LB_RENAME&&rc==LB_OK){
            sb_row row={.parent=sel_job.dest,.entry=sel_job.source.entry};
            unsigned kind;if(mf_mut_find(&vol,sel_job.dest,sel_job.name,&row.entry,&kind)==1){
                if(sb_focus(&vol,&catalog,&sel_tree,&row))rc=LB_ERROR;
            }else if(sb_refresh(&vol,&catalog,&sel_tree))rc=LB_ERROR;
        }else if(sb_refresh(&vol,&catalog,&sel_tree))rc=LB_ERROR;
    }
    buffering=0;
    uint32_t ie=fm1_icfg();fm1_irq_off();
    for(unsigned i=0;i<7;i++)knob_steps[i]=0;
    play_events=button_events=0;cc_rd=cc_wr;midi_rd=midi_wr;fm1_icfg_set(ie);fm1_irq_on();
    if(sie_fault||vol.errors)return -1;
    if(vol.write_failed){sel_finish_modal();sel_clip_op=0;sel_msg("USB NEEDS REPAIR",1);request_prepare();return 0;}
    if(rc==LB_COLLISION&&sel_job.op!=LB_NEW&&sel_job.op!=LB_RENUMBER&&!sel_job.replace){
        sel_job.replace=1;sel_open_modal(SEL_COLLISION);sel_msg("NAME EXISTS",1);request_prepare();return 0;
    }
    sel_finish_modal();sel_clip_op=0;
    if(!rc)sel_msg(sel_job.op==LB_DELETE?"DELETED":sel_job.op==LB_COPY?"COPIED":sel_job.op==LB_MOVE?"MOVED":sel_job.op==LB_RENAME?"RENAMED":sel_job.op==LB_RENUMBER?"RENUMBERED":"FOLDER CREATED",0);
    else sel_msg(rc==LB_PROTECTED?"PROTECTED / ACTIVE PROJECT":rc==LB_RANGE?"MIDI NOTE RANGE EXCEEDED":rc==LB_DUPLICATE?"DUPLICATE MIDI NOTE":rc==LB_TYPE?"NAME / TYPE CONFLICT":rc==LB_COLLISION?"NAME EXISTS":rc==LB_INVALID?"INVALID SOURCE OR TARGET":rc==LB_PARTIAL?"PARTIAL - CHECK LIBRARY":rc==LB_SPACE?"NOT ENOUGH USB SPACE":rc==LB_SPACE_PARTIAL?"USB FULL - PARTIAL RESULTS":"FAILED - CHECK USB",1);
    request_prepare();return 0;
}
static int sel_buttons(unsigned b){
    if(!mounted)return 0;
    if(sel_modal){
        if(b&PREV){sel_finish_modal();sel_clip_op=0;sel_msg("CANCELLED",0);return 0;}
        if(!(b&NEXT)||dirty)return 0;
        if(sel_modal==SEL_NAME&&!sel_make_name()){sel_msg("INVALID NAME",1);return 0;}
        if(sel_modal==SEL_SHIFT&&!sel_job.shift){sel_msg("SET NOTE SHIFT",1);return 0;}
        return sel_run();
    }
    if(sel_refresh_pending){sel_busy();return 0;}
    if(b&(PREV|NEXT)){
        const sb_row *r=sb_selected(&sel_tree);
        if(!r||!(r->flags&SB_DIR)||(r->flags&SB_PROJECT)){
            if((b&PREV)&&sel_clip_op){sel_clip_op=0;sel_msg("CANCELLED",0);}return 0;
        }
        unsigned paused;if(!sel_lock(&paused)){sel_busy();return 0;}
        int rc=sb_expand(&vol,&catalog,&sel_tree,!!(b&NEXT));
        buffering=0;resume_performance(paused);sel_status=0;sel_warning=0;dirty=1;return rc;
    }
    return 0;
}
static int knob_service(void){
    if(buffering)return 0;
    unsigned have=0;for(unsigned i=0;i<7;i++)if(knob_steps[i])have=1;
    if(!have)return 0;
    int32_t k[7];uint32_t ie=fm1_icfg();fm1_irq_off();
    for(unsigned i=0;i<7;i++){k[i]=knob_steps[i];knob_steps[i]=0;}
    fm1_icfg_set(ie);fm1_irq_on();
    if(calibration==2){
        if(k[cal_index]){
            cal_direction[cal_index]=k[cal_index]>0?1:-1;
            if(++cal_index==6){memcpy(knob_direction,cal_direction,6);calibration=0;status="ENCODERS CALIBRATED";}
            dirty=1;
        }
        return 0;
    }
    if(screen!=LFO&&screen!=SEL&&screen!=ARP&&!(screen==SEQ&&(seq_page==2||seq_page==6||seq_page==8||seq_page==SEQ_TOOLS_PAGE||seq_page==AUTO_PAGE||take_page()))&&!(screen==EDIT&&(edit_page==0||edit_page==2||edit_page==4))){unsigned any=0;for(unsigned i=0;i<6;i++)if(k[i])any=1;if(!any)return 0;}
    uint32_t now=fm1_ticks();
    for(unsigned i=0;i<6;i++)if(k[i]){
        k[i]*=knob_direction[i];
        /* Accelerate continuous values only, never page/action selectors. */
        unsigned continuous=(screen==GLO&&glo_page==1&&(i==0||i==1||i==3))||(screen==FX&&i<4&&fx_targets[fx_page][i]!=CT_NONE&&cc_specs[fx_targets[fx_page][i]].max>15)||(screen==LFO&&(i==1||i==2))||
            (screen==ENV&&((i==0&&tracks[active_slot].mode!=ST_MULTI)||(env_page==1&&(i==1||i==2))||(env_page==2&&i==1)))||(screen==EDIT&&((edit_page==1&&i<3)||(edit_page==2&&chop_method==SC_EQUAL&&i==1)||(edit_page==4&&i==2)));
        if(knob_speed&&continuous&&knob_last[i]&&now-knob_last[i]<70u*TICKS_MS)k[i]*=4;
        knob_last[i]=now;
    }
    if(screen==HOME){home_knobs(k);return 0;}
    if(screen==ARP){unsigned any=0;for(unsigned i=0;i<7;i++)if(k[i])any=1;if(any&&!take_active())automation_knobs(k);return 0;}
    if(screen==SEQ){seq_knobs(k);return 0;}
    if(screen==GLO){glo_knobs(k);return 0;}
    if(screen==FX){effect_knobs(k);return 0;}
    if(screen==LFO){rec_knobs(k);return 0;}
    if(screen==EDIT){
        if(k[5]){
            if(ui_page_turn(&edit_page,k[5],5)){if(preview)request_prepare();edit_confirm=0;dirty=1;}
            return 0;
        }
        if(!editor.valid)return 0;
        if(edit_page==2){
            unsigned old_method=chop_method;uint32_t old_view=editor.view,old_span=editor.span;
            if(k[0]){chop_method=clamped(chop_method,k[0],SC_LAZY);if(chop_method!=old_method){if(preview)request_prepare();edit_status="EDIT: APPLY METHOD";dirty=1;}}
            if(chop_method==SC_MANUAL){
                if(k[4]){chop_marker=clamped(chop_marker,k[4],chop.count-1);if(chop_marker)chop_cursor=chop.edge[chop_marker];}
                if(k[1]){
                    uint32_t frame=chop_move_cursor(chop_cursor,k[1]);
                    if(chop_marker){sc_move(&chop,chop_marker,frame);chop_cursor=chop.edge[chop_marker];}
                    else chop_cursor=frame;
                }
                if(k[4]||k[1]){
                    if(chop_cursor<editor.view)editor.view=chop_cursor;
                    else if(chop_cursor>editor.view+editor.span)editor.view=chop_cursor-editor.span;
                }
                if(k[6]<0&&chop_marker){sc_remove(&chop,chop_marker);chop_marker=0;edit_status="MARK REMOVED";}
                if(k[6]>0){if(chop_generate())return -1;}
            }else if(chop_method==SC_EQUAL)chop_equal_count=1+clamped(chop_equal_count-1,k[1],sc_capacity(&chop)-1);
            else if(chop_method==SC_SILENCE||chop_method==SC_TRANSIENT)chop_threshold=clamped(chop_threshold-1,k[1],SR_LEVEL_STEPS-1)+1;
            if(chop_method==SC_SILENCE||chop_method==SC_TRANSIENT)chop_gap=5u*(clamped(chop_gap/5u-1u,k[2],399)+1u);
            else if(k[2])se_zoom(&editor,k[2]);
            if(k[3])se_scroll(&editor,k[3]);
            if(k[1]||k[2]||k[3]||k[4]||k[6]){
                if(preview)request_prepare();
                chop_bounds();
                if(old_view!=editor.view||old_span!=editor.span)return edit_scan();
            }
            return 0;
        }
        if(edit_page==4){
            uint32_t v=editor.view,span=editor.span;
            mw_loop before=editor.loop;unsigned enabled=editor.loop_enabled;
            se_loop_marker(&editor,0,k[0]);se_loop_marker(&editor,1,k[1]);
            if(k[2]){
                unsigned max=se_loop_fade_max(&editor);
                if(max<editor.rate/1000u)editor.loop.fade=clamped(editor.loop.fade,k[2],max);
                else{
                    unsigned ms=(editor.loop.fade*1000u+editor.rate/2u)/editor.rate;
                    ms=clamped(ms,k[2],MW_FADE_MAX_MS);
                    editor.loop.fade=ms*editor.rate/1000u;se_loop_clamp(&editor);
                }
            }
            if(editor.end-editor.start>=2u&&k[3]){
                unsigned mode=clamped(editor.loop_enabled?1u+editor.loop.tail:0u,k[3],2);
                editor.loop_enabled=mode!=0;editor.loop.tail=mode==2;
            }
            if(k[4])se_zoom(&editor,k[4]);
            if(k[6])se_scroll(&editor,k[6]);
            if(before.start!=editor.loop.start||before.end!=editor.loop.end||before.fade!=editor.loop.fade||before.tail!=editor.loop.tail||enabled!=editor.loop_enabled){
                edit_saved_valid=edit_confirm=0;edit_status="SAVE TO CREATE LOOP WAV";
                if(preview)request_prepare();
            }
            if(v!=editor.view||span!=editor.span){if(preview)request_prepare();return edit_scan();}
            dirty=1;return 0;
        }
        if(edit_page==3){
            if(k[0]||k[1]||k[2]||k[3]){
                if(preview)request_prepare();
                if(k[3]){chop_multi=clamped(chop_multi,k[3],1);chop_target=0;}
                chop_base=clamped(chop_base,k[0],chop.count<=128u?128u-chop.count:127u);
                chop_target=clamped(chop_target,k[1],PV_TRACKS);
                chop_slice=clamped(chop_slice,k[2],chop.count-1);
                chop_bounds();
            }
            return 0;
        }
        if(edit_page==1){
            se_process p=edit_params;
            p.gain_step=(uint8_t)clamped(p.gain_step,k[0],SE_GAIN_NORMALIZE);
            p.fade_in_ms=(uint16_t)clamped(p.fade_in_ms,10*k[1],SE_FADE_MAX_MS);
            p.fade_out_ms=(uint16_t)clamped(p.fade_out_ms,10*k[2],SE_FADE_MAX_MS);
            p.reverse=(uint8_t)clamped(p.reverse,k[3],1);
            if(p.gain_step==edit_params.gain_step&&p.fade_in_ms==edit_params.fade_in_ms&&
               p.fade_out_ms==edit_params.fade_out_ms&&p.reverse==edit_params.reverse)return 0;
            edit_params=p;edit_saved_valid=edit_confirm=0;edit_status="SAVE TO APPLY PROCESS";
            if(preview)request_prepare();
            dirty=1;return 0;
        }
        uint32_t v=editor.view,span=editor.span,start=editor.start,end=editor.end;
        (void)se_marker(&editor,0,k[0]);(void)se_marker(&editor,1,k[1]);
        (void)se_zoom(&editor,k[2]);(void)se_scroll(&editor,k[3]);
        if(v==editor.view&&span==editor.span&&start==editor.start&&end==editor.end)return 0;
        if(start!=editor.start||end!=editor.end){edit_saved_valid=0;edit_status="READY";chop_reset();}
        edit_confirm=0;if(preview)request_prepare();
        dirty=1;
        if(v!=editor.view||span!=editor.span)return edit_scan();
        return 0;
    }
    if(screen==REC){
        if(k[5]){if(ui_page_turn(&record_page,k[5],4))dirty=1;return 0;}
        if(record_page==3){
            record_multi=clamped(record_multi,k[0],1);
            record_bank=clamped(record_bank-1,k[1],998)+1;
            record_note=clamped(record_note,k[2],127);
            record_step=clamped(record_step-1,k[3],11)+1;
            dirty=1;return 0;
        }
        if(record_page==2){
            unsigned source=clamped(record_source,k[0],1);
            if(source!=record_source){
                record_source=source;memset(&record_diag,0,sizeof record_diag);
                if(source)record_wifi_ready();
                else {wifi_stop();record_status=!mounted?"CONNECT USB STICK":!us_devices.audio.ep?"CONNECT USB AUDIO":"READY";}
                dirty=1;
            }
            return 0;
        }
        if(record_page){
            record_pre=clamped(record_pre,k[0],25);
            record_trim=clamped(record_trim,k[1],3);
            record_silence=clamped(record_silence-1,k[2],SR_LEVEL_STEPS-1)+1;
        }else{
            record_rate=clamped(record_rate,k[0],2);
            record_gain=clamped(record_gain,5*k[1],200);
            record_threshold=clamped(record_threshold,k[2],SR_LEVEL_STEPS);
            record_auto=clamped(record_auto,k[3],100);
        }
        if(k[0]||k[1]||k[2]||k[3])dirty=1;
        return 0;
    }
    if(!mounted)return 0;
    if(screen==SAVE)return save_knobs(k);
    if(screen==SEL)return sel_knobs(k);
    st_track *t=&tracks[active_slot];
    if(screen==ENV){
        if(k[5]){
            if(ui_page_turn(&env_page,k[5],t->mode==ST_MAP?3u:1u)){if(preview)request_prepare();env_assign_feedback=0;if(!env_page)env_map_lookup();dirty=1;}
            return 0;
        }
        if(env_page){
            if(k[4]){
                unsigned m=clamped(t->mode,k[4],2);
                if(m!=t->mode){request_prepare();t->mode=(uint8_t)m;env_page=0;dirty=1;int rc=recall_env();if(!rc)env_map_lookup();return rc;}
            }
            if(k[0])st_map_note(t,k[0]);
            pv_note_params *n=&t->notes[t->note];
            uint32_t prev=fm1_icfg();fm1_irq_off();
            if(env_page==1){
                if(k[1])n->attenuation=(uint8_t)clamped(n->attenuation,-k[1],100);
                if(k[2])n->pan=(int8_t)((int)clamped(n->pan+100,k[2],200)-100);
                if(k[3])n->transpose=(int8_t)((int)clamped(n->transpose+PV_TRANSPOSE_MAX,k[3],2*PV_TRANSPOSE_MAX)-PV_TRANSPOSE_MAX);
            }else{
                if(k[1])n->delay_ms=(uint8_t)clamped(n->delay_ms,k[1],PV_OFFSET_MAX);
                if(k[2])n->flags=(uint8_t)((clamped(n->flags>>1,k[2],PV_CHOKE_MAX)<<1)|(n->flags&PV_NOTE_GATE));
                if(k[3])n->flags=(uint8_t)((n->flags&~PV_NOTE_GATE)|(k[3]>0?PV_NOTE_GATE:0));
            }
            fm1_icfg_set(prev);fm1_irq_on();
            if(k[0]||k[1]||k[2]||k[3])dirty=1;
            return 0;
        }
    }
    unsigned editing=k[1]||k[2]||k[3]||(screen==ENV&&(k[4]||(k[0]&&t->mode!=ST_MULTI)));
    if(!editing)return 0;
    if(screen==ENV)env_assign_feedback=0;
    if(preview&&(k[1]||k[2]||k[3]||k[4]||t->mode!=ST_MAP))request_prepare();
    unsigned changing=screen==ENV&&(k[4]||k[1]||k[2]||(k[3]&&t->mode!=ST_MULTI));
    if(changing)request_prepare();
    /* Root changes and scrolling already-visible rows need no disk IO.
       Do not interrupt ongoing notes for read-only in-window selection. */
    int next_file=(int)files.selected+k[3];
    unsigned needs_io=k[1]||k[2]||
        (k[3]&&files.count&&(next_file<0||(unsigned)next_file>=files.count));
    unsigned paused=!changing&&needs_io?suspend_performance():0;
    if(screen==ENV&&k[4]){
        unsigned m=clamped(t->mode,k[4],2);
        if(m!=t->mode){t->mode=(uint8_t)m;if(recall_env())return -1;env_map_lookup();dirty=1;}
    }
    if(screen==ENV&&k[0]&&t->mode!=ST_MULTI){
        if(t->mode==ST_MAP){st_map_note(t,k[0]);env_map_lookup();}
        else{
            t->root=(uint8_t)clamped(t->root,k[0],127);
            if(playing&&(prepared_mask&(1u<<active_slot))){
                uint32_t ie=fm1_icfg();fm1_irq_off();player.track[active_slot].root=t->root;fm1_icfg_set(ie);fm1_irq_on();
            }
        }
        dirty=1;
    }
    if(k[1]){
        unsigned c=cycle_category(category,k[1],screen==SEL,screen==ENV&&t->mode==ST_MULTI);
        if(c!=category){if(open_category(c))return -1;if(screen==ENV&&t->mode!=ST_MAP)save_assignment();
        dirty=1;}
    }
    if(k[2]&&category){
        if(st_list_move(&vol,&folders,k[2])||open_files())return -1;
        if(screen==ENV&&t->mode!=ST_MAP)save_assignment();
        dirty=1;
    }
    if(k[3]&&category){
        if(st_list_move(&vol,&files,k[3]))return -1;
        if(screen==ENV&&t->mode==ST_CLASSIC)save_assignment();
        dirty=1;
    }
    if(changing)auto_at=fm1_ticks();
    resume_performance(paused);
    return 0;
}
static void prepare_failed(unsigned lane,int rc){
    buffering=0;
    if(vol.errors||sie_fault){disconnect(pending_stop?"STOPPED - REMOUNT USB":"USB READ ERROR");return;}
    (void)lane;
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
    if(take_dirty){status="SAVE TAKE FIRST (SEQ TAKE FILE)";dirty=1;return;}
    if(scene_dirty&&project_name[0]){status="SAVE SCENE FIRST (HOME SCENE FILE)";dirty=1;return;}
    if(song_dirty&&project_name[0]){status="SAVE SONG FIRST (HOME SONG FILES)";dirty=1;return;}
    if(!save_confirm){save_confirm=1;status=save_op==0?"PLAY AGAIN TO LOAD":"PLAY AGAIN TO SAVE";dirty=1;return;}
    save_confirm=0;close_gate();playing=preview=prepared_mask=auto_pending=0;memset(&player,0,sizeof player);
    status=save_op==0?"LOADING PROJECT":"SAVING PROJECT";probe_status(status);
    vol.errors=0;
    int rc=save_op==0?sp_load_sequence(&vol,&catalog,name,&arena.project,tracks,&catalog,&project_eq,&macros,&sequence_bank):
        sp_save_sequence_from(&vol,&catalog,name,save_op==1,&arena.project,tracks,write_sector,sync_usb,project_progress,0,&project_eq,&macros,&sequence_bank,project_name,pattern_dirty);
    if(!rc&&save_op==0){tool_quant=macros.quant_strength;tool_swing=macros.swing;sq_bind(&sequence_transport,&sequence_bank);auto_mode=0;memset(&sequence_capture,0,sizeof sequence_capture);sequence_pattern=sequence_step=0;sequence_pick();}
    if(save_op!=0){ui_clear(186,54);}
    if(!rc){
        if(save_op==0){pattern_reset();for(unsigned p=0;p<SQ_PATTERNS;p++)if(pattern_dirty&(1u<<p)){sequence_pattern=p;break;}sequence_pick();}
        else if(save_op==2){
            /* Copied banks have new clusters; resolve identities by their old bank name. */
            pattern_rebind(name);song_indexed=song_files_ready=scene_indexed=scene_files_ready=0;
        }
        memcpy(project_name,name,9);
        status=save_op==0?"PROJECT LOADED":"PROJECT SAVED";
        save_done=save_op!=0;save_op=1;
    }else status=vol.write_failed?"USB WRITE ERROR - REPAIR ON PC":rc==-2?"NAME/FILE CONFLICT - SAVE AS":"PROJECT FAILED";
    /* No retries after failed media writes; retain in-RAM state. */
    if(vol.write_failed||sie_fault){save_done=0;status="USB ERROR - CHECK STICK ON PC";}
    if(!vol.write_failed&&!sie_fault&&st_list_open(&vol,&folders,catalog.category[ST_PROJECTS],1)){save_done=0;status="PROJECT LIST ERROR";}
    cc_rd=cc_wr;cc_rt=(cc_runtime){0};rec_pick=rec_wait=rec_delete=0;
    play_events=button_events=0;
    uint32_t ie=fm1_icfg();fm1_irq_off();for(unsigned i=0;i<7;i++)knob_steps[i]=0;fm1_icfg_set(ie);fm1_irq_on();
    request_prepare();
}
/* Recording is exclusive: the same arena cannot contain live playback or
   project scratch. The USB pump is only called from foreground, including
   packet-boundary hooks in the FAT writer. No RAM-only recording workflow. */
static void record_verify_progress(void *ctx,unsigned percent){
    (void)ctx;
    char msg[]="VERIFYING WAV 000%";
    msg[14]=(char)('0'+percent/100u);
    msg[15]=(char)('0'+percent/10u%10u);
    msg[16]=(char)('0'+percent%10u);
    probe_status(msg);fm1_wdt_feed();
}
static void record_end(unsigned want_save){
    us_record_link *link=&arena.recording;sr_capture *r=&link->pcm;
    unsigned was_active=record_active,negotiated=!record_source||wifi_ap_state.negotiated;
    record_active=record_waiting=0; /* no UI capture pump during stop/finalization */
    int stopped=0;
    if(record_source){sw_disarm(&wifi_ap_state);buffering=1;}else stopped=us_capture_stop();
    if(stopped)sr_capture_fail(r,SR_FAIL_STOP);
    record_seconds=r->accepted/(2u*record_rates[record_rate]);
    if(r->full&&!r->auto_stopped)sr_capture_fail(r,SR_FAIL_FILE_LIMIT);
    unsigned interrupted=was_active&&!stopped&&!sie_fault&&sr_capture_can_salvage(r);
    if(stopped||sie_fault||vol.write_failed)want_save=0;
    else if(r->failed)want_save=interrupted&&!record_multi;
    uint32_t keep=sr_capture_keep_bytes(r);
    if(want_save&&keep){
        record_status=interrupted?"SAVING VALID AUDIO":"FINALIZING WAV";ui_draw();
        int rc;while((rc=sr_capture_drain(r,1))>0)fm1_wdt_feed();
        if(rc<0)want_save=0;
    }else want_save=0;
    mf_entry e;int saved=0;
    if(want_save&&!sie_fault&&!vol.write_failed){
        if(mf_record_finish_length(&r->file,&e,keep)==0)saved=1;
        else if(r->file.verify_failed)sr_capture_fail(r,SR_FAIL_VERIFY);
    }
    if(!saved&&r->file.v&&!sie_fault&&!vol.write_failed)(void)mf_record_abort(&r->file);
    if(vol.writing){
        if(sie_fault){vol.write_failed=1;vol.writing=0;}
        else if(mf_write_end(&vol))saved=0;
    }
    if(saved){record_last=e;record_last_folder=r->file.parent;record_last_bank=record_multi?record_bank:0;record_seconds=keep/(2u*record_rates[record_rate]);
        if(record_multi&&!interrupted&&record_note+record_step<=127u)record_note+=record_step;}
    /* Preserve root cause and input format independently of playback arena. */
    record_diag.packets=r->packets;record_diag.bulk_us=link->bulk_max_us;record_diag.rx=link->last_rx;record_diag.csr=link->last_csr;
    record_diag.stall_us=link->fail_bulk_us;record_diag.stall_offset=link->fail_bulk_offset;record_diag.stall_csr=link->fail_bulk_csr;
    record_diag.buffered=(uint8_t)(r->accepted&&!link->bulk_max_us);
    record_diag.reason=r->file.verify_failed?SR_FAIL_VERIFY:r->failed;record_diag.schedule=link->schedule.failed;
    record_diag.saved=(uint8_t)saved;
    record_diag.stage=link->fail_latched?link->fail_stage:link->stage;
    record_diag.opcode=link->fail_latched?link->fail_opcode:link->opcode;
    record_diag.owner=link->fail_latched?link->fail_owner:link->schedule.owner;
    record_diag.rate=negotiated?r->in_rate:0;record_diag.channels=r->channels;record_diag.bits=(uint8_t)(r->bytes*8u);
    playing=preview=buffering=0;
    uint32_t ie=fm1_icfg();fm1_irq_off();
    for(unsigned i=0;i<7;i++)knob_steps[i]=0;
    cc_rd=cc_wr;midi_rd=midi_wr;play_events=button_events=0;
    fm1_icfg_set(ie);fm1_irq_on();
    if(sie_fault||vol.write_failed){
        us_rec=0;disconnect("USB ERROR - CHECK STICK ON PC");record_status=record_diag.reason==SR_FAIL_VERIFY?"VERIFY FAILED - CHECK STICK":"USB ERROR - CHECK STICK";
    }else{
        request_prepare();
        record_status=saved?(interrupted?"INTERRUPTED - WAV SAVED":r->auto_stopped?"SAVED - SILENCE":"RECORDING SAVED"):
            r->failed?sr_capture_failure(r->failed):!r->started?"CANCELLED - NO SOUND":!keep?"NO SOUND - NO WAV":"RECORDING NOT SAVED";
    }
    dirty=1;
}
static void record_action(void){
    if(record_active){record_end(1);return;}
    if(!mounted){mount_usb();if(!mounted){record_status="CONNECT USB STICK";dirty=1;return;}}
    if(record_source&&!wifi_ap_state.active&&!wifi_fault){record_wifi_ready();return;}
    if(!record_source&&!us_devices.audio.ep){record_status="CONNECT USB AUDIO VIA HUB";dirty=1;return;}
    if(record_source&&(!wifi_ap_state.active||wifi_fault||!wifi_clients)){record_status=wifi_fault?"WIFI UNAVAILABLE":"CONNECT PHONE TO WIFI";dirty=1;return;}
    if(vol.write_failed||sie_fault){record_status="USB ERROR - CHECK STICK";dirty=1;return;}
    if(!us_media_present()){disconnect("USB REMOVED");record_status="USB REMOVED";return;}
    request_prepare();auto_pending=0;close_gate();playing=preview=prepared_mask=0;
    memset(&player,0,sizeof player);
    perf_live=0;buffering=1;rec_wait=0;
    us_record_link *link=&arena.recording;memset(link,0,sizeof *link);
    sr_capture *r=&link->pcm;
    record_seconds=record_meter=0;memset(&record_diag,0,sizeof record_diag);record_status="RESERVING USB SPACE";ui_draw();
    uint32_t samples=0,dir=0,rate=record_rates[record_rate];
    int rc=mf_write_begin(&vol,write_sector,sync_usb);
    const char *reserve_error=rc==MF_WRITE_DIRTY?"USB DIRTY - REPAIR ON PC":"USB WRITE INIT FAILED";
    if(!rc){
        if(record_multi){rc=sr_instrument_destination(&vol,catalog.root,&samples,&dir,record_name,record_bank,record_note);reserve_error=rc==-2?"NOTE ALREADY EXISTS":"INSTRUMENT FOLDER ERROR";}
        else{rc=sr_destination(&vol,catalog.root,&samples,&dir,record_name);reserve_error="RECORD FOLDER / NAME ERROR";}
    }
    if(samples)catalog.category[record_multi?ST_INSTRUMENTS:ST_SAMPLES]=samples;
    if(!rc){
        rc=mf_record_open_stream(&vol,&r->file,dir,record_name,rate,link->runs,MF_RECORD_RUN_CAP);
        reserve_error=rc==-2?"USB FULL/FRAG - NO WAV":"RECORD RESERVE FAILED";
    }
    if(!rc){
        rc=mf_record_set_stream(&r->file,us_record_blocks,us_record_readback,record_verify_progress);
        reserve_error="RECORD VERIFY SETUP ERROR";
    }
    if(!rc){
        if(record_source){rc=sw_arm(&wifi_ap_state,r,rate,record_gain,MF_RECORD_MAX_PCM,record_threshold,record_pre*10,record_auto*100,record_trim,record_silence);reserve_error="VBAN ARM FAILED";}
        else {rc=sr_capture_init(r,&us_devices.audio,rate,record_gain,MF_RECORD_MAX_PCM);reserve_error="MIC FORMAT NOT SUPPORTED";
            if(!rc)rc=sr_capture_configure(r,record_threshold,record_pre*10,record_auto*100,record_trim,record_silence);}
    }
    if(rc){
        record_end(0);if(!vol.write_failed&&!sie_fault)record_status=reserve_error;dirty=1;return;
    }
    /* Draw all fixed fields before enabling time-critical capture. */
    record_page=0;record_waiting=record_source||!r->started;record_status=record_source?"WAITING FOR VBAN":record_waiting?"ARMED - WAITING FOR SOUND":"RECORDING";ui_draw();
    if(!record_source&&us_capture_start(link)){sr_capture_fail(r,SR_FAIL_EP4);record_end(0);return;}
    buffering=0;record_active=1;record_at=fm1_ticks();dirty=0;
    play_events=button_events=0;
}
static void record_service(void){
    sr_capture *r=&arena.recording.pcm;
    unsigned b=button_events;button_events=play_events=0;
    if((b&KEY_REC)||r->full||r->failed||sie_fault){record_end(!r->failed&&!sie_fault);return;}
    if(record_source)wifi_service(8);else if(us_capture_pump(0)){record_end(0);return;}
    if(r->failed){record_end(0);return;}
    if(r->full){record_end(1);return;}
    /* No bulk data writes for short takes; the pre-reserved extent is filled
       only after the mic stops. Longer takes switch once, before ring pressure. */
    uint32_t write_at=record_source?fm1_ticks():0;
    int drained=sr_capture_drain_live(r);
    if(record_source&&drained){uint32_t elapsed=(fm1_ticks()-write_at)/FM1_TICKS_PER_US;if(elapsed>arena.recording.bulk_max_us)arena.recording.bulk_max_us=elapsed;}
    if(drained<0||r->failed||sie_fault){record_end(0);return;}
    /* No other screen redraw, ADC, CC, cache rebuild, idle delay or preview
       during capture. Meter changes use short local transfers. */
    uint32_t now=fm1_ticks();
    if(now-record_at>=250u*TICKS_MS){record_at=now;record_draw_live();telemetry_service(now,0);ui_header(0);}
}
static void start_audio(unsigned audition){
    if(!mounted)return;
    const mf_entry *e=st_selected(&files);
    if(screen==SEL&&audition){const sb_row *r=sb_selected(&sel_tree);e=r&&!(r->flags&SB_DIR)?&r->entry:0;}
    if(audition&&!e){status="SELECT A WAV FIRST";dirty=1;return;}
    close_gate();playing=prepared_mask=auto_pending=0;buffering=1;preview=audition;
    if(screen!=SAVE){status=audition?"PREPARING PREVIEW":"CACHING ATTACKS";probe_status(status);}
    memset(&player,0,sizeof player);vol.max_read_ticks=vol.reads=vol.errors=0;
    unsigned failed=active_slot;int rc;
    if(audition&&screen==EDIT){
        if(audition==2u&&editor.loop_enabled)rc=pv_prepare_loop_region(&player,&vol,e,&memory,editor.start,editor.end,&editor.loop);
        else if(audition==2u)rc=pv_prepare_region(&player,&vol,e,&memory,editor.start,editor.end);
        else if(edit_page==0)rc=pv_prepare_region(&player,&vol,e,&memory,edit_cursor,editor.samples);
        else if(edit_page==4&&edit_saved_valid)rc=pv_prepare_loop_file(&player,&vol,&edit_saved,&memory);
        else if(edit_page==1&&edit_saved_valid)rc=pv_prepare(&player,0,&vol,&edit_saved,&memory,60,0);
        else if(edit_page==4&&editor.loop_enabled)rc=pv_prepare_loop_region(&player,&vol,e,&memory,editor.loop.start,editor.loop.end,&editor.loop);
        else if(edit_page==3&&sc_valid(&chop,editor.start,editor.end))rc=pv_prepare_region(&player,&vol,e,&memory,chop.edge[chop_slice],chop.edge[chop_slice+1]);
        else rc=pv_prepare_region(&player,&vol,e,&memory,editor.start,editor.end);
    }
    else if(audition)rc=pv_prepare(&player,0,&vol,e,&memory,60,0);
    else rc=st_prepare(&player,&vol,&memory,tracks,&failed);
    if(rc||pending_stop){prepare_failed(failed,rc);preview=0;if(audition&&mounted)request_prepare();return;}
    pv_arm(&player,&memory);pv_set_bpm(&player,macros.bpm);pv_set_meter(&player,macros.meter_beats,macros.meter_unit);prepared_mask=audition?0:player.mask;gate_mask=0;
    for(unsigned i=0;i<PV_TRACKS;i++)if(tracks[i].mode!=ST_MAP&&tracks[i].gate)gate_mask|=1u<<i;
    if(!audition){for(unsigned t=0;t<PV_TRACKS;t++){player.track[t].fx=tracks[t].fx;player.track[t].attenuation=tracks[t].attenuation;player.track[t].pan=tracks[t].pan;player.track[t].transpose=tracks[t].transpose;player.track[t].delay_ms=tracks[t].delay_ms;}pv_seq_attach(&player,&sequence_transport,gate_mask);player.automation=automation_emit;player.motion_tick=motion_tick;memset(pattern_motion_mask,0,sizeof pattern_motion_mask);pv_seq_auto_enable(&player,auto_mode!=2);}
    master_refresh(1);
    memset(&effects,0,sizeof effects);effects.bpm=macros.bpm;
    buffering=0;preview=audition;
    uint32_t ie=fm1_icfg();fm1_irq_off();
    cc_rd=cc_wr;output_state=(pv_output){0};audio_late=audio_max_ticks=audio_clipped=midi_drops=midi_seen_drops=cc_drops=midi_last_note=0;midi_rd=midi_wr;
    if(audition){
        pv_event(&player,PV_EVENT(PV_ON,0,60),audition==2u||(screen==EDIT&&edit_page==4&&editor.loop_enabled));
        if(audition==2u){edit_hold_released=0;if(!(stable&NEXT)){pv_event(&player,PV_EVENT(PV_OFF,0,60),1);edit_hold_released=1;}}
        if(screen==EDIT&&edit_page==2&&chop_method==SC_LAZY){
            lazy_rd=lazy_wr=lazy_overflow=0;lazy_base=editor.start;lazy_armed=1;
        }
    }
    __asm__ volatile("" ::: "memory");render_gate=audition?2u:1u;
    fm1_icfg_set(ie);fm1_irq_on();
    playing=1;pending_stop=0;if(screen!=SAVE)status=audition?"PREVIEW PLAYING":"MIDI READY";dirty=1;
}
static void play_action(void){
    if(auto_mode==1&&sequence_busy()&&(screen==FX||screen==GLO)){uint32_t ie=fm1_icfg();fm1_irq_off();if(sequence_record)sq_record_finish(&sequence_bank,&sequence_transport,&sequence_capture,0);sequence_record=auto_mode=0;pv_seq_stop(&player);fm1_icfg_set(ie);fm1_irq_on();auto_status=sequence_status="MOTION READY // SAVE PATTERN";dirty=1;return;}
    if(take_active()){take_play_action();return;}
    if(screen==REC){
        if(preview){request_prepare();return;}
        int rc=record_select_last();
        if(rc<0)disconnect("DIRECTORY ERROR");
        else if(rc==1)start_audio(1);
        else {record_status="NO SAVED TAKE";dirty=1;}
        return;
    }
    if(screen==GLO&&glo_page==3){perf_toggle();return;}
    if(screen==GLO&&glo_page==4&&perf_write_confirm){perf_write_run();return;}
    if(screen==SAVE){project_action();return;}
    if(screen==EDIT){
        if(edit_confirm){edit_confirm=0;dirty=1;}
        if(preview){request_prepare();return;}
        if(editor.valid&&mounted)start_audio(1);
        return;
    }
    if(screen==SEL&&sel_modal)return;
    if(screen==SEL&&(!preview&&(!sel_quiet()||sel_refresh_pending))){sel_busy();return;}
    if(screen==SEL){sel_status=0;sel_warning=0;}
    if(screen==SEL||(screen==ENV&&!env_page)){
        if(preview){request_prepare();return;}
        if(!mounted){mount_usb();if(mounted&&enter_screen(screen))disconnect("DIRECTORY ERROR");return;}
        start_audio(1);return;
    }
    if(screen==SEQ&&take_page()){take_play_action();return;}
    if(screen==SEQ&&seq_page>=8&&seq_page!=SEQ_TOOLS_PAGE&&seq_page!=AUTO_PAGE){scene_play();return;}
    if(screen==SEQ&&seq_page>=5&&seq_page!=SEQ_TOOLS_PAGE&&seq_page!=AUTO_PAGE){song_play();return;}
    if(screen==ARP&&auto_page==2){take_play_action();return;}
    if(screen==ARP&&auto_page==3)return;
    if(screen==ARP&&auto_page==1){if(song_run)song_stop();else song_begin(1,0);return;}
    if(screen==ARP||(screen==SEQ&&seq_page>=2)){
        if(scene_mode){scene_stop();return;}
        if(song_run){song_stop();return;}
        sequence_export_confirm=0;
        if(!mounted){mount_usb();dirty=1;return;}
        unsigned replace_ready=0;
        if(!sequence_busy()&&(sequence_record||auto_mode==1)&&!pattern_loading&&render_gate==1u&&player.sequence){
            tools_record_begin();
            if(sequence_record==2u){
                if(!record_history_pending||sq_prepare_replace(&sequence_transport,sequence_pattern,active_slot)){sequence_status="REPLACE NEEDS UNDO SPACE";dirty=1;return;}
                replace_ready=1;
            }
        }
        uint32_t ie=fm1_icfg();fm1_irq_off();
        if(sequence_busy()){if(sequence_record)sq_record_finish(&sequence_bank,&sequence_transport,&sequence_capture,0);sequence_record=0;if(auto_mode==1){auto_mode=0;auto_status="MOTION READY // SAVE PATTERN";}pv_seq_stop(&player);sequence_status="SEQUENCE STOPPED";}
        else if(pattern_loading)sequence_status="WAIT PATTERN LOAD";
        else if(render_gate==1u&&player.sequence){
            unsigned count=(sequence_record||auto_mode==1)?metronome_countin:0u;
            /* Start a silent REC-only count immediately; a sounding or
               free-running clock stays phase-continuous until its next bar. */
            if(count&&!metronome_always)(void)pv_reset_grid(&player);
            sq_start_counted(&sequence_transport,sequence_pattern,musical_bar(),count);sequence_transport.replace_armed=(uint8_t)replace_ready;sequence_status="WAIT FOR DOWNBEAT";
        }
        else sequence_status="WAIT MIDI READY";
        fm1_icfg_set(ie);fm1_irq_on();dirty=1;return;
    }
    if(song_run&&song_auto_mode==1){song_stop();auto_status="SONG MOTION READY // SAVE SONG";return;}
    /* PLAY on HOME/GLO is panic elsewhere, never an arming switch. */
    if(render_gate==1u){
        unsigned paused=suspend_performance();memset(&effects,0,sizeof effects);effects.bpm=macros.bpm;resume_performance(paused);
    }
}
static void str_add(char *s,unsigned *i,const char *v){while(*v&&*i<39u)s[(*i)++]=*v++;s[*i]=0;}
static void name_add(char *s,unsigned *i,const char *v,unsigned max){while(*v&&*i<39u&&max--){char c=*v++;s[(*i)++]=c>='a'&&c<='z'?c-'a'+'A':c;}s[*i]=0;}
static void num_add(char *s,unsigned *i,uint32_t n){char tmp[10];unsigned j=0;do{tmp[j++]=(char)('0'+n%10u);n/=10u;}while(n);while(j&&*i<39u)s[(*i)++]=tmp[--j];s[*i]=0;}
static void count_add(char *s,unsigned *n,uint32_t value,uint32_t max){
    num_add(s,n,value>max?max:value);if(value>max)str_add(s,n,"+");
}
static void border(unsigned x,unsigned y,unsigned w,unsigned h){
    ui_border(x,y,w,h,BLUE);
}
static void ui_timing_status(void){
    if(screen!=FX||fx_page!=8||rec_wait==2)return;
    char s[40]={0};unsigned n=0;unsigned tick=player.clock_tick;
    str_add(s,&n,"BAR ");num_add(s,&n,1u+tick/pv_bar(&player));
    str_add(s,&n,":");num_add(s,&n,1u+(tick%pv_bar(&player))/pv_beat(&player));
    str_add(s,&n," Q:");num_add(s,&n,pv_pending(&player));
    str_add(s,&n," W:");count_add(s,&n,player.quant_waits,999u);
    str_add(s,&n," X:");count_add(s,&n,player.quant_drops,999u);
    str_add(s,&n," R:");count_add(s,&n,player.sync_rejects,999u);
    textline(201,render_gate==1u?s:"GRID PAUSED",WHITE,1);
}
/* Measured audio IRQ duty cycle; no inferred total CPU percentage.
 * Battery levels use the established MASHINA PB1 thresholds. */
static void telemetry_service(uint32_t now,unsigned sample_battery){
    if(now-telemetry_at<1000u*TICKS_MS)return;
    unsigned old_cpu=telemetry_cpu,old_batt=telemetry_battery;
    uint32_t wall=now-telemetry_at,busy=audio_busy_ticks;
    uint32_t used=busy-telemetry_audio;telemetry_audio=busy;telemetry_at=now;
    telemetry_cpu=used>=wall?100u:(unsigned)(used/(wall/100u));
    if(sample_battery){
        int raw=fm1_adc_read(FM1_ADC_BATT);
        if(raw>0){battery_raw=battery_raw?(battery_raw*3+raw+2)/4:raw;
            telemetry_battery=battery_raw>=591?3u:battery_raw>=561?2u:battery_raw>=531?1u:0u;}
        else telemetry_battery=4;
    }
    if(old_cpu!=telemetry_cpu||old_batt!=telemetry_battery)telemetry_changed=1;
}
static void ui_header(unsigned force){
    telemetry_changed=0;
    static unsigned old_cpu=255,old_battery=255;
    static int old_oct=99;
    char s[40]={0};unsigned n=0;int oct=keyboard_octave;
    if(force)text_region(3,5,60,"STREAMER",BLUE,0,1,0);
    if(force||oct!=old_oct){
        old_oct=oct;str_add(s,&n,"OCT ");if(oct)s[n++]=oct<0?'-':'+';num_add(s,&n,oct<0?-oct:oct);
        text_region(66,5,54,s,WHITE,0,1,0);
    }
    if(force||telemetry_cpu!=old_cpu){
        old_cpu=telemetry_cpu;n=0;s[0]=0;str_add(s,&n,"CPU ");num_add(s,&n,telemetry_cpu);str_add(s,&n,"%");
        text_region(124,5,54,s,telemetry_cpu>=90?RED:telemetry_cpu>=70?0xffe0u:GREEN,0,1,0);
    }
    if(force||telemetry_battery!=old_battery){
        old_battery=telemetry_battery;
        static const char *const levels[]={"0/3","1/3","2/3","3/3","?"};
        uint16_t color=telemetry_battery==0?RED:telemetry_battery==4?WHITE:GREEN;
        lcd_fill(184,5,18,8,0);lcd_fill(184,5,15,1,color);lcd_fill(184,12,15,1,color);
        lcd_fill(184,6,1,6,color);lcd_fill(198,6,1,6,color);lcd_fill(199,7,2,4,color);
        for(unsigned i=0;i<3u&&telemetry_battery!=4u&&i<telemetry_battery;i++)lcd_fill(186+4u*i,7,3,4,color);
        lcd_sync();UI_TRANSFER_YIELD();
        text_region(205,5,33,levels[telemetry_battery],color,0,1,0);
    }
}
static void ui_status(void){
    char s[40]={0};unsigned n=0;
    if(screen==SAVE&&save_done)return;
    if(screen==ENV&&!env_page&&env_assign_feedback){textline(226,env_assign_feedback,env_assign_feedback[0]=='A'?GREEN:RED,1);return;}
    if(screen==SEQ&&take_page()){if(take_active())textline(226,take_status,GREEN,1);return;}
    if(screen==ARP&&auto_page==2){textline(226,take_status,take_active()?GREEN:WHITE,1);return;}
    if(screen==ARP){textline(226,sequence_transport.count_in?"COUNT-IN // WAIT FOR DOWNBEAT":auto_status,(auto_mode==1||song_auto_mode==1)?RED:WHITE,1);return;}
    if(take_recording){textline(226,"LIVE MPR // PLAY/REC: FINISH",GREEN,1);return;}
    if((auto_mode==1||song_auto_mode==1)&&(screen==FX||screen==GLO)){textline(226,"AUTO REC // PLAY: STOP",RED,1);return;}
    if(screen!=SEQ||seq_page>=5)ui_timing_status();
    if(screen==SEQ&&seq_page>=8&&seq_page!=SEQ_TOOLS_PAGE&&!calibration&&!about){textline(226,scene_mode?scene_status:"",scene_mode?GREEN:WHITE,1);return;}
    if(screen==SEQ&&seq_page>=5&&seq_page!=SEQ_TOOLS_PAGE&&!calibration&&!about){
        if(song_run&&song_current<song.count){str_add(s,&n,song_run==1?"ARR ":"LIVE ");name_add(s,&n,song.row[song_current].name,8);if(song_pending<song.count){str_add(s,&n," > ");name_add(s,&n,song.row[song_pending].name,8);}str_add(s,&n," X:");count_add(s,&n,player.sequence_misses+sequence_transport.dropped+song_trigger_drops,999);}
        textline(226,s,song_run?GREEN:WHITE,1);return;
    }
    if(screen==SEQ&&seq_page>=2&&!calibration&&!about){
        if(scene_mode){textline(226,"SCENE ACTIVE // PLAY TO STOP",GREEN,1);return;}
        if(sequence_transport.running){
            unsigned p=sequence_transport.pattern;if(pattern_cache[p].parent)name_add(s,&n,pattern_cache[p].file.name,(unsigned)strlen(pattern_cache[p].file.name)-4u);else{str_add(s,&n,"RAM");num_add(s,&n,p+1u);}str_add(s,&n," STEP ");num_add(s,&n,sequence_transport.step[active_slot]+1u);
            if(sequence_transport.armed){str_add(s,&n," > P");num_add(s,&n,sequence_transport.queued+1u);}
            str_add(s,&n,sequence_record?" REC X:":" MISS:");count_add(s,&n,player.sequence_misses+sequence_transport.dropped+sequence_capture.dropped,9999u);
        }else if(sequence_transport.armed&&sequence_transport.count_in){
            if(sequence_transport.count_in_wait)str_add(s,&n,"WAIT FOR COUNT-IN");
            else{str_add(s,&n,"COUNT-IN ");num_add(s,&n,sequence_transport.count_in);str_add(s,&n," BAR(S) // BEAT ");num_add(s,&n,1u+(player.clock_tick%pv_bar(&player))/pv_beat(&player));}
        }else str_add(s,&n,sequence_transport.armed?"WAIT FOR DOWNBEAT":sequence_status);
        textline(226,s,sequence_transport.running?GREEN:WHITE,1);return;
    }
    if(screen==REC){textline(226,preview?"PREVIEW PLAYING":record_status,record_active||preview?GREEN:WHITE,1);return;}
    if(screen==GLO&&glo_page==4){textline(226,perf_write_status,WHITE,1);return;}
    if(screen==SEL&&sel_status){textline(226,sel_status,sel_warning?RED:WHITE,1);return;}
    if(screen==EDIT){textline(226,preview?"PREVIEW PLAYING":edit_confirm?(edit_page==3?"SAVE AGAIN TO EXPORT":"SAVE AGAIN TO WRITE WAV"):editor.valid?edit_status:status,preview?GREEN:WHITE,1);return;}
    if(playing&&!preview&&screen!=SAVE){
        unsigned u=0;for(unsigned i=0;i<PV_TRACKS;i++)u+=player.track[i].underruns;
        uint32_t last=midi_last_note;
        str_add(s,&n,"M:");
        count_add(s,&n,midi_drops+cc_drops,9999u);
        str_add(s,&n," C:");
        if(last)num_add(s,&n,((last>>7)&15u)+1u);else str_add(s,&n,"-");
        str_add(s,&n," N:");if(last)num_add(s,&n,last&127u);else str_add(s,&n,"-");
        str_add(s,&n," V:");num_add(s,&n,pv_active(&player));
        str_add(s,&n," U:");count_add(s,&n,u,99999u);
        str_add(s,&n," D:");count_add(s,&n,audio_late,999u);
    }else{
        str_add(s,&n,status);
        if(playing){unsigned u=0;for(unsigned i=0;i<PV_TRACKS;i++)u+=player.track[i].underruns;
            str_add(s,&n," U:");num_add(s,&n,u);str_add(s,&n," DMA:");num_add(s,&n,audio_late);}
    }
    textline(226,s,playing?GREEN:WHITE,1);
}
static unsigned sel_uses(void){
    const lb_item *x=&sel_job.source;unsigned count=0;
    for(unsigned t=0;t<PV_TRACKS;t++){
        if(x->dir&&tracks[t].instrument==x->entry.cluster)count++;
        for(unsigned n=0;n<=128;n++){
            pv_map_ref r=n==128?tracks[t].classic:tracks[t].map[n];
            if(r.cluster&&(x->dir?st_folder(r)==x->entry.cluster:r.cluster==x->entry.cluster&&r.size==x->entry.size&&st_folder(r)==x->parent))count++;
        }
    }
    return count;
}
static void ui_sel(void){
    char s[40]={0};unsigned n=0;
    textline(27,"SEL // PRESET: CURSOR // PLAY: WAV",BLUE,1);
    border(0,38,240,149);
    if(sel_modal){
        const char *op=sel_job.op==LB_NEW?"NEW FOLDER":sel_job.op==LB_RENAME?"RENAME":sel_job.op==LB_RENUMBER?"RENUMBER INSTRUMENT":sel_job.op==LB_DELETE?"DELETE":sel_job.op==LB_COPY?"COPY TO FOLDER":"MOVE TO FOLDER";
        ui_k_option(0,38,240,op,WHITE);
        if(sel_modal==SEL_NAME){
            text_region(6,72,228,sel_name,WHITE,0,1,0);
            for(unsigned i=0;i<sel_cursor;i++)s[n++]=' ';
            s[n++]='^';s[n]=0;text_region(6,85,228,s,GREEN,0,1,0);
            ui_k_option(0,109,120,"K1 CURSOR",WHITE);ui_k_option(120,109,120,"K2 CHAR",WHITE);
        }else if(sel_modal==SEL_SHIFT){
            name_add(s,&n,sel_job.source.entry.name,22);text_region(6,66,228,s,WHITE,0,1,1);
            n=0;s[0]=0;if(sel_job.shift<0)s[n++]='-';else s[n++]='+';
            num_add(s,&n,(unsigned)(sel_job.shift<0?-sel_job.shift:sel_job.shift));
            ui_k_option(0,91,240,"K1 NOTE SHIFT",WHITE);text_region(6,113,228,s,GREEN,0,2,1);
        }else{
            name_add(s,&n,sel_job.source.entry.name,22);text_region(6,65,228,s,WHITE,0,1,1);
            if(sel_modal==SEL_COLLISION)
                text_region(6,88,228,sel_job.source.dir?"MERGE / OVERWRITE FILES?":"OVERWRITE EXISTING FILE?",RED,0,1,1);
            else if(sel_job.op==LB_DELETE)text_region(6,88,228,"PERMANENT DELETE?",RED,0,1,1);
            n=0;s[0]=0;str_add(s,&n,"ASSIGNMENTS: ");num_add(s,&n,sel_uses());text_region(6,112,228,s,BLUE,0,1,1);
        }
        textline(191,sel_modal==SEL_COLLISION?"OCT+: OVERWRITE // OCT-: CANCEL":"OCT+: CONFIRM // OCT-: CANCEL",sel_modal==SEL_COLLISION?RED:BLUE,1);
        textline(205,"",WHITE,1);textline(216,"",WHITE,1);return;
    }
    for(unsigned i=0;i<SB_ROWS;i++){
        const sb_row *r=i<sel_tree.count?&sel_tree.rows[i]:0;n=0;s[0]=0;
        unsigned selected=r&&sel_tree.index==sel_tree.top+i;
        if(r){
            unsigned indent=r->depth>8?8:r->depth;
            for(unsigned j=0;j<indent;j++)s[n++]=' ';
            str_add(s,&n,r->flags&SB_DIR?(r->flags&SB_PROJECT?"P ":r->flags&SB_OPEN?"- ":"+ "):"  ");
            name_add(s,&n,r->entry.name,22);
        }else if(!i)str_add(s,&n,sel_refresh_pending?"WAIT FOR AUDIO TO STOP":mounted?"NO WAVS OR FOLDERS":"CONNECT USB");
        text_region(6,42+13*i,228,s,selected?WHITE:BLUE,selected?BG:0,1,0);
    }
    ui_k_option(0,186,120,sel_clip_op==LB_COPY?"K1 PASTE":"K1 COPY",WHITE);
    ui_k_option(120,186,120,"K2 RENAME",WHITE);
    ui_k_option(0,199,120,"K3 DELETE",WHITE);
    ui_k_option(120,199,120,sel_clip_op==LB_MOVE?"K4 PASTE":"K4 MOVE",WHITE);
    const sb_row *r=sb_selected(&sel_tree);
    textline(216,r&&(r->flags&SB_DIR)&&r->category==ST_INSTRUMENTS&&r->depth==1?"OCT+/-: FOLDER // ALGO: RENUMBER":"OCT+/-: FOLDER // ALGO: NEW",BLUE,1);
}
static void ui_browser(void){
    st_track *t=&tracks[active_slot];char s[40]={0};unsigned n=0;
    if(screen==SEL){str_add(s,&n,"SEL  STREAMER");textline(27,s,BLUE,1);}
    else{
        str_add(s,&n,t->mode==ST_MAP?"ENV 1/3 T":"ENV T");num_add(s,&n,active_slot+1);str_add(s,&n,": ");str_add(s,&n,mode_name(t->mode));
        textline(21,s,BLUE,1);
        n=0;s[0]=0;
        if(t->mode==ST_MAP){
            str_add(s,&n,"MAP: ");
            if(!current_ref()->cluster)str_add(s,&n,"UNASSIGNED");
            else str_add(s,&n,env_map_name[0]?env_map_name:"FILE NOT FOUND");
        }
        textline(30,s,t->mode==ST_MAP&&current_ref()->cluster?(env_map_name[0]?GREEN:RED):BLUE,1);
    }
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
    ui_k_option(0,86,240,category?"K4 WAV FILE":"K4 OFF",BLUE);
    for(unsigned j=0;j<ST_ROWS;j++){
        s[0]=0;n=0;
        if(j<files.count){str_add(s,&n,j==files.selected?"+ ":"  ");name_add(s,&n,files.row[j].name,22);}
        else if(!j)str_add(s,&n,category?"  NO WAV FILES":"  OFF");
        text_region(6,103+j*13,228,s,j==files.selected&&j<files.count?WHITE:BLUE,j==files.selected&&j<files.count?BG:0,1,0);
    }
    textline(207,screen==SEL?"PLAY: PREVIEW // EDIT: TRIM":"PLAY: PREVIEW // PRESET: TYPE",WHITE,1);
    textline(216,screen==ENV&&t->mode==ST_MAP?"ENV: ASSIGN // SELECT: PAGE":screen==ENV&&t->mode!=ST_MULTI?"ENV: ASSIGN // OCT-/+: OCTAVE":"OCT-/+: KEYBOARD OCTAVE",BLUE,1);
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
        ui_k_option(0,75,240,"K2: POSITION // K3: CHARACTER",WHITE);
        s[0]=0;n=0;name_add(s,&n,new_name,8);text_region(6,113,228,s,GREEN,0,2,0);
        s[0]=0;n=0;while(n<save_char)s[n++]=' ';s[n++]='^';s[n]=0;text_region(6,132,228,s,BLUE,0,2,0);
        text_region(6,155,228,"A-Z 0-9 _ - SPACE",BLUE,0,1,0);
    }else{
        text_region(6,90,228,project_name[0]?"UPDATE CURRENT PROJECT":"NO CURRENT PROJECT",WHITE,0,1,0);
        text_region(6,106,228,"UNCHANGED WAVS REUSED",BLUE,0,1,0);
    }
    if(!save_done)textline(207,save_confirm?"PLAY: CONFIRM // HOME: CANCEL":"PLAY: SELECT // HOME: EXIT",WHITE,1);
}
static void home_cell(unsigned k,const char *label,const char *value){
    unsigned x=(k&1u)*120u,y=45u+(k/2u)*75u;
    border(x,y,120,75);ui_k_option(x,y,120,label,WHITE);
    text_region(x+6,y+30,108,value,GREEN,0,2,1);
}
/* Compact 7px advance/10px glyph cells; same retained renderer, no
 * additional cache or framebuffer. Abbreviate the label before the value. */
static void compact_cell_at(unsigned k,unsigned top,const char *label,const char *value){
    unsigned x=(k&1u)*120u,y=top+(k/2u)*22u;
    char line[40]={0};unsigned n=0;
    if(strlen(label)+1u+strlen(value)<=16u)str_add(line,&n,label);
    else{name_add(line,&n,label,2u);if(strlen(value)<=12u)str_add(line,&n," ");}
    str_add(line,&n,":");str_add(line,&n,value);
    border(x,y,120,22);text_region(x+4,y+5,112,line,GREEN,0,UI_MEDIUM,0);
}
static void compact_cell(unsigned k,const char *label,const char *value){compact_cell_at(k,44,label,value);}
static void seq_feedback(unsigned y,const char *message,uint16_t color){
    char a[35]={0},b[35]={0};unsigned len=(unsigned)strlen(message),n=len>34u?34u:len;
    if(len>34u){while(n>20u&&message[n]!=' ')n--;if(n==20u)n=34u;}
    memcpy(a,message,n);const char *rest=message+n;while(*rest==' ')rest++;
    unsigned m=(unsigned)strlen(rest);if(m>34u)m=34u;memcpy(b,rest,m);
    text_region(0,y,240,a,color,0,UI_MEDIUM,1);
    text_region(0,y+16u,240,b,color,0,UI_MEDIUM,1);
}
static void home_row(unsigned k,const char *label,const char *value);
static void ui_env_note(void){
    const st_track *t=&tracks[active_slot];const pv_note_params *p=&t->notes[t->note];
    char s[40]={0};unsigned n=0;
    str_add(s,&n,env_page==1?"ENV 2/3 T":"ENV 3/3 T");num_add(s,&n,active_slot+1);str_add(s,&n,": MAP");
    textline(21,s,BLUE,1);
    textline(30,t->map[t->note].cluster?"NOTE ASSIGNED":"NOTE UNASSIGNED",t->map[t->note].cluster?GREEN:BLUE,1);
    s[0]=0;n=0;num_add(s,&n,t->note);home_row(0,"NOTE",s);
    if(env_page==1){
        s[0]=0;n=0;num_add(s,&n,100-p->attenuation);str_add(s,&n,"%");home_row(1,"VOLUME",s);
        s[0]=0;n=0;if(!p->pan)str_add(s,&n,"CENTER");else{str_add(s,&n,p->pan<0?"L ":"R ");num_add(s,&n,p->pan<0?-p->pan:p->pan);}home_row(2,"PAN",s);
        s[0]=0;n=0;if(p->transpose)str_add(s,&n,p->transpose<0?"-":"+");num_add(s,&n,p->transpose<0?-p->transpose:p->transpose);home_row(3,"TRANSPOSE",s);
    }else{
        s[0]=0;n=0;num_add(s,&n,p->delay_ms);str_add(s,&n," MS");home_row(1,"OFFSET",s);
        s[0]=0;n=0;if(p->flags>>1)num_add(s,&n,p->flags>>1);else str_add(s,&n,"OFF");home_row(2,"CHOKE",s);
        home_row(3,"TRIGGER",p->flags&PV_NOTE_GATE?"GATE":"1 SHOT");
    }
    textline(207,"PRESET: TYPE // SELECT: PAGE",WHITE,1);
    textline(216,"PLAY: PANIC // OCT-/+: KEYBOARD OCTAVE",BLUE,1);
}
static void pattern_cell(unsigned k,const char *label,const char *value){
    unsigned x=(k&1u)*120u,y=44u+(k/2u)*42u;
    border(x,y,120,42);ui_k_option(x,y,120,label,WHITE);
    text_region(x+6,y+19,108,value,GREEN,0,2,1);
}
static void home_row(unsigned k,const char *label,const char *value){
    static const char *const keys[]={"K1","K2","K3","K4"};
    unsigned y=47u+k*32u;
    border(4,y,232,30);
    text_region(8,y+8,24,keys[k],BLUE,0,2,0);
    text_region(38,y+8,120,label,WHITE,0,2,0);
    /* The widest labels and values do not overlap: use compact names. */
    text_region(160,y+8,72,value,GREEN,0,2,0);
}
static void ui_home(void){
    if(calibration==2){
        static const char *const names[]={"K1","K2","K3","K4","PRESETS","SELECT"};
        textline(31,"HOME // CALIBRATION",BLUE,1);
        textline(65,"TURN CLOCKWISE:",WHITE,1);
        text_region(0,95,240,names[cal_index],GREEN,0,2,1);
        textline(145,"HOME: CANCEL",WHITE,1);return;
    }
    if(about){
        textline(31,"HOME // ABOUT",BLUE,1);textline(62,"MASHINA STREAMER",WHITE,2);
        textline(96,STREAMER_VERSION " // USB STREAMING SAMPLER",WHITE,1);
        textline(115,"6 TRACKS / PCM16 MONO WAV",WHITE,1);
        textline(145,"SELECT: BACK",BLUE,1);return;
    }
    text_region(0,25,240,home_page==2?"METRONOME 3/3":home_page?"AUDIO 2/3":"CONTROLS 1/3",BLUE,0,2,1);
    if(!home_page){
        static const char *const holds[]={"0.3 S","0.4 S","0.5 S","0.6 S"};
        static const char *const leds[]={"OFF","DIM","HIGH"};
        home_row(0,"HOLD TIME",holds[hold_setting]);
        home_row(1,"KNOB SPEED",knob_speed?"ON":"OFF");
        home_row(2,"LED GLOW",leds[led_setting]);
        home_row(3,"CALIBRATE",calibration?"PLAY":"OPEN");
    }else if(home_page==1){
        static const char *const eq[]={"FLAT","LOWCUT","BASS+"};
        static const char *const lim[]={"OFF","LITE","FULL"};
        home_row(0,"AUDIO OUT",audio_mono?"MONO":"STEREO");
        home_row(1,"SPEAKER EQ",eq[speaker_eq]);
        home_row(2,"MIX GAIN",lim[mix_gain]);
        home_row(3,"ABOUT","OPEN");
    }else{
        char s[40]={0};unsigned n=0;num_add(s,&n,metronome_volume);str_add(s,&n,"%");home_row(0,"CLICK VOL",s);
        n=0;s[0]=0;num_add(s,&n,macros.meter_beats);home_row(1,"NUMERATOR",s);
        n=0;s[0]=0;num_add(s,&n,macros.meter_unit);home_row(2,"DENOM.",s);
        home_row(3,"CLICK MODE",metronome_always?"ALWAYS":"REC");
        static const char *const counts[]={"OFF","1 BAR","2 BARS"};
        text_region(8,183,124,"COUNT-IN",WHITE,0,2,0);
        text_region(140,183,92,counts[metronome_countin],GREEN,0,2,1);
        textline(204,meter_rejected?"STOP SOUND TO EDIT METER":"PRESET: COUNT-IN",meter_rejected?RED:WHITE,1);
    }
    if(home_page==2)textline(216,"SELECT: PAGE",BLUE,1);
    else text_region(0,203,240,"SELECT: PAGE",BLUE,0,2,1);
}
static void ui_automation(void){
    if(auto_page==2){ui_take_auto();return;}
    char s[48]={0};unsigned n=0;
    str_add(s,&n,auto_page==0?"PATTERN AUTO 1/4 // T":auto_page==1?"SONG AUTO 2/4 // T":"CLEAR AUTO 4/4 // T");num_add(s,&n,active_slot+1u);textline(31,s,BLUE,1);
    if(auto_page==3){
        static const char *const scopes[]={"POINT","PARAMETER","TRACK","ALL"};
        pattern_cell(0,"K1 OBJECT",auto_manage_song==2?"TAKE":auto_manage_song?"SONG":"PATTERN");
        pattern_cell(1,"K2 SCOPE",scopes[auto_scope]);pattern_cell(2,"K3 TARGET",cc_specs[auto_target].name);
        n=0;s[0]=0;num_add(s,&n,auto_step_pick+(auto_manage_song!=2));pattern_cell(3,auto_manage_song==2?"K4 TICK":"K4 STEP",s);
        textline(147,auto_confirm?"CONFIRM CLEAR":"ONLY AUTOMATION IS REMOVED",auto_confirm?RED:WHITE,1);
        textline(190,"PRESET: TRACK // SELECT: PAGE",BLUE,1);
        textline(204,"OCT+: CLEAR // OCT-: CANCEL/UNDO",WHITE,1);return;
    }
    pattern_cell(0,"K1 TARGET",cc_specs[auto_target].name);
    n=0;s[0]=0;num_add(s,&n,auto_step_pick+1u);pattern_cell(1,"K2 STEP",s);
    n=0;s[0]=0;num_add(s,&n,auto_value);pattern_cell(2,"K3 VALUE",s);
    pattern_cell(3,"K4 SHAPE",auto_linear==2?"RELEASE":auto_linear?"LINEAR":"HOLD");
    unsigned key=active_slot*SQ_AUTO_TARGETS+auto_target;
    unsigned song_object=auto_page==1,mode=song_object?song_auto_mode:auto_mode;
    const sq_note *point=song_object?sg_motion_get(&song_motion,&sequence_bank,key,auto_step_pick):sq_get(&sequence_bank,sequence_pattern,active_slot,auto_step_pick,SQ_AUTO_FIRST+auto_target);
    n=0;s[0]=0;str_add(s,&n,point?"POINT SET // ":"NO POINT // ");str_add(s,&n,mode==1?"RECORD":mode==2?"BYPASS":"PLAY");
    textline(143,s,mode==1?RED:GREEN,1);
    unsigned first=(auto_step_pick/16u)*16u,head=song_object?(song_motion_started?song_motion_last:UINT32_MAX):sequence_transport.running&&!sequence_transport.scene&&sequence_transport.pattern==sequence_pattern?sequence_transport.step[active_slot]:UINT32_MAX;
    unsigned song_idx=song_object?song_motion.head[key]:0;
    while(song_idx&&sg_motion_step(&sequence_bank.event[song_idx-1u])<first)song_idx=sequence_bank.event[song_idx-1u].next;
    for(unsigned j=0;j<16;j++){
        unsigned step=first+j;
        if(song_object){unsigned hit=song_idx&&sg_motion_step(&sequence_bank.event[song_idx-1u])==step;s[2*j]=hit?'X':'.';if(hit)song_idx=sequence_bank.event[song_idx-1u].next;}
        else s[2*j]=step>=sequence_bank.length[sequence_pattern][active_slot]?' ':sq_get(&sequence_bank,sequence_pattern,active_slot,step,SQ_AUTO_FIRST+auto_target)?'X':'.';
        s[2*j+1]=' ';
    }s[32]=0;
    text_region(12,160,216,s,WHITE,0,1,1);
    for(unsigned j=0;j<16;j++){s[2*j]=first+j==auto_step_pick?'^':first+j==head?'+':' ';s[2*j+1]=' ';}s[32]=0;text_region(12,174,216,s,GREEN,0,1,1);
    textline(190,"PRESET: TRACK // ALGO: MODE",BLUE,1);
    textline(204,"PLAY: RUN // OCT+ SET / OCT- DEL",WHITE,1);
}
static void ui_sequence(void){
    if(take_page()){ui_take();return;}
    if(seq_page==AUTO_PAGE){ui_automation();return;}
    if(seq_page==SEQ_TOOLS_PAGE){
        char s[40]={0};unsigned n=0;
        textline(31,"SEQ 3/4 // EDIT TOOLS",BLUE,1);
        pattern_cell(0,"K1 SCOPE",tool_scopes[tool_scope]);
        num_add(s,&n,tool_last+1u);pattern_cell(1,"K2 RANGE END",s);
        pattern_cell(2,"K3 ACTION",tool_actions[tool_action]);
        n=0;s[0]=0;
        if(tool_action==TOOL_TRANSPOSE){if(tool_transpose<0){s[n++]='-';num_add(s,&n,(unsigned)-tool_transpose);}else{if(tool_transpose>0)s[n++]='+';num_add(s,&n,(unsigned)tool_transpose);}}
        else if(tool_action==TOOL_VELOCITY){num_add(s,&n,(unsigned)tool_velocity);str_add(s,&n,"%");}
        else if(tool_action==TOOL_RANDOM){str_add(s,&n,"+/-");num_add(s,&n,(unsigned)tool_random);}
        else if(tool_action==TOOL_QUANT){num_add(s,&n,tool_quant);str_add(s,&n,"%");}
        else if(tool_action==TOOL_SWING){num_add(s,&n,50u+(tool_swing*50u+12u)/24u);str_add(s,&n,"%");}
        else if(tool_action==TOOL_MUTE)str_add(s,&n,sequence_transport.mute_mask&(1u<<active_slot)?"MUTED":"ON");
        else if(tool_action==TOOL_SOLO)str_add(s,&n,sequence_transport.solo_mask&(1u<<active_slot)?"SOLO":"OFF");
        else str_add(s,&n,"--");
        pattern_cell(3,"K4 AMOUNT",s);
        n=0;s[0]=0;str_add(s,&n,"T");num_add(s,&n,active_slot+1u);str_add(s,&n," // STEP ");num_add(s,&n,sequence_step+1u);str_add(s,&n," NOTE ");num_add(s,&n,sequence_note);textline(140,s,GREEN,1);
        n=0;s[0]=0;str_add(s,&n,"CLIP ");num_add(s,&n,sequence_tools&&sequence_tools->clip_valid?sequence_tools->clip_count:0);str_add(s,&n," // UNDO ");
        num_add(s,&n,sequence_tools&&sequence_tools->pattern==sequence_pattern?sequence_tools->pos:0);str_add(s,&n," REDO ");
        num_add(s,&n,sequence_tools&&sequence_tools->pattern==sequence_pattern?sequence_tools->count-sequence_tools->pos:0);textline(155,s,WHITE,1);
        n=0;s[0]=0;str_add(s,&n,"MUTE ");for(unsigned t=0;t<6;t++)s[n++]=(sequence_transport.mute_mask&(1u<<t))?(char)('1'+t):'-';
        str_add(s,&n," SOLO ");for(unsigned t=0;t<6;t++)s[n++]=(sequence_transport.solo_mask&(1u<<t))?(char)('1'+t):'-';s[n]=0;textline(170,s,GREEN,1);
        if(tool_action==TOOL_QUANT)textline(185,"REALTIME INPUT: GRID STRENGTH",BLUE,1);
        else if(tool_action==TOOL_SWING)textline(185,"50% STRAIGHT // 75% MAX SWING",BLUE,1);
        else textline(185,"PRESETS: TRACK // ALGO: START",BLUE,1);
        textline(201,"OCT+ APPLY // OCT- PIANO ROLL",WHITE,1);textline(213,"SELECT: PAGE // PLAY: RUN/STOP",BLUE,1);return;
    }
    if(seq_page>=8){
        char s[40]={0};unsigned n=0;
        if(seq_page==8){
            textline(31,"SCENE 1/3 // LIVE",BLUE,1);
            if(scene_assign){
                const mf_entry *bank=pattern_selected(&pattern_banks),*e=pattern_selected(&pattern_files);
                char base[9]={0};if(e)memcpy(base,e->name,strlen(e->name)-4u);
                compact_cell(0,"K1 PAT",e?base:"NONE");
                num_add(s,&n,scene_src_lane+1u);compact_cell(1,"K2 LANE",s);
                n=0;s[0]=0;num_add(s,&n,scene_key+1u);compact_cell(2,"K3 SLOT",s);
                compact_cell(3,"K4 BANK",bank?bank->name:"NONE");
                n=0;s[0]=0;str_add(s,&n,"ASSIGN TRACK ");num_add(s,&n,scene_track+1u);textline(105,s,GREEN,2);
                textline(137,"BLACK: TRACK // WHITE: SLOT",BLUE,1);
                textline(201,"PRESET TRACK // OCT+ SET",BLUE,1);textline(213,"OCT- CANCEL",WHITE,1);
            }else{
                num_add(s,&n,scene_src_lane+1);compact_cell(0,"K1 LANE",s);
                n=0;s[0]=0;num_add(s,&n,scene_track+1);compact_cell(1,"K2 TRACK",s);
                n=0;s[0]=0;num_add(s,&n,scene_key+1);compact_cell(2,"K3 SLOT",s);compact_cell(3,"K4 LAUNCH",song_quant_names[scene.quant]);
                n=0;s[0]=0;str_add(s,&n,scene_bank_mode?"COMBO ":"CLIP ");if(scene_bank_mode)num_add(s,&n,scene_combo+1);else str_add(s,&n,scene.clip[scene_track][scene_key].name[0]?scene.clip[scene_track][scene_key].name:"EMPTY");
                str_add(s,&n,scene.once&(1u<<scene_track)?" ONCE":" LOOP");textline(100,s,GREEN,UI_MEDIUM);
                n=0;s[0]=0;for(unsigned t=0;t<6;t++){str_add(s,&n,"T");num_add(s,&n,t+1);str_add(s,&n,":");if(sequence_transport.scene_active&(1u<<t))num_add(s,&n,sequence_transport.scene_key[t]+1);else str_add(s,&n,"-");str_add(s,&n," ");}textline(120,s,WHITE,1);
                n=0;s[0]=0;str_add(s,&n,"PRESETS: CH ");num_add(s,&n,scene.channel+1);str_add(s,&n," // ALGO: ONCE/LOOP");textline(138,s,BLUE,1);
                textline(201,"BLACK 1-6 TRACK // 7/8 STOP",BLUE,1);textline(213,"9-11 COMBO // OCT+ ASSIGN",WHITE,1);
            }
        }else if(seq_page==9){
            textline(31,"SCENE 2/3 // COMBINATIONS",BLUE,1);
            s[n++]=(char)('A'+scene_combo/16);num_add(s,&n,scene_combo%16+1);compact_cell(0,"K1 COMBO",s);
            n=0;s[0]=0;num_add(s,&n,scene_combo_track+1);compact_cell(1,"K2 TRACK",s);
            unsigned a=scene.combo[scene_combo][scene_combo_track];n=0;s[0]=0;if(a<SL_PLAY)str_add(s,&n,a==SL_KEEP?"KEEP":"STOP");else{str_add(s,&n,"PLAY ");num_add(s,&n,a-SL_PLAY+1);}compact_cell(2,"K3 ACTION",s);
            n=0;s[0]=0;num_add(s,&n,macros.bpm);compact_cell(3,"K4 BPM",s);
            for(unsigned row=0;row<2;row++){n=0;s[0]=0;for(unsigned t=3*row;t<3*row+3;t++){str_add(s,&n,"T");num_add(s,&n,t+1);str_add(s,&n,":");a=scene.combo[scene_combo][t];if(a<SL_PLAY)str_add(s,&n,a==SL_KEEP?"KEEP":"STOP");else num_add(s,&n,a-SL_PLAY+1);str_add(s,&n," ");}textline(102+15*row,s,WHITE,1);}
            n=0;s[0]=0;str_add(s,&n,"PRESETS MIDI BASE ");num_add(s,&n,scene.base);textline(137,s,BLUE,1);
            textline(201,"OCT+ CAPTURE // OCT- CLEAR",BLUE,1);textline(213,"PLAY: RUN / STOP",WHITE,1);
        }else{
            textline(31,"SCENE 3/3 // FILE",BLUE,1);
            const mf_entry *e=pattern_selected(&scene_files);char base[9]={0};if(e)memcpy(base,e->name,strlen(e->name)-4);
            compact_cell(0,"K1 FILE",e?base:"NONE");compact_cell(1,"K2 ACTION",song_file_actions[scene_file_op]);
            num_add(s,&n,scene_char+1);compact_cell(2,"K3 CHAR",scene_confirm==1?s:"--");compact_cell(3,"K4 NAME",scene_confirm==1?scene_name:"--");
            n=0;s[0]=0;str_add(s,&n,"CURRENT: ");str_add(s,&n,scene_active_name[0]?scene_active_name:"NEW");if(scene_dirty)str_add(s,&n," *");textline(103,s,GREEN,UI_MEDIUM);
            n=0;s[0]=0;str_add(s,&n,"SCENES: ");num_add(s,&n,scene_files.total);textline(125,s,WHITE,1);
            textline(201,"OCT+ ACTION / CONFIRM",BLUE,1);textline(213,"OCT- CANCEL",WHITE,1);
        }seq_feedback(163,scene_status,GREEN);return;
    }
    if(seq_page>=5){
        char s[40]={0};unsigned n=0;
        if(seq_page==5){
            textline(31,"SONG 1/3 // ARRANGE",BLUE,1);
            const mf_entry *bank=pattern_selected(&pattern_banks);
            n=0;s[0]=0;str_add(s,&n,"BANK: ");
            str_add(s,&n,song_browser_row==song_row&&bank?bank->name:song.count?song.row[song_row].bank:bank?bank->name:"NONE");
            str_add(s,&n,"  ROWS:");num_add(s,&n,song.count);if(song_dirty)str_add(s,&n," *");textline(42,s,WHITE,1);
            textline(53,"ROW  PATTERN          REP  STEPS",BLUE,1);
            unsigned focus=song_row,shown=song_run==1&&song_current<song.count?song_current:focus,first=(shown/6u)*6u;
            for(unsigned j=0;j<6u;j++){
                unsigned row=first+j;n=0;s[0]=0;
                if(row<song.count){
                    str_add(s,&n,row==song_current&&song_run?"+":row==focus?">":" ");
                    num_add(s,&n,row+1u);while(n<5u)s[n++]=' ';s[n]=0;str_add(s,&n,song.row[row].name);
                    while(n<21u)s[n++]=' ';
                    s[n]=0;num_add(s,&n,song.row[row].repeat);
                    while(n<26u)s[n++]=' ';
                    s[n]=0;if(song.row[row].steps)num_add(s,&n,song.row[row].steps);else str_add(s,&n,"AUTO");
                }else if(!song.count&&!j)str_add(s,&n,">1   EMPTY");
                textline_bg(64+16u*j,s,row==shown?WHITE:BLUE,row==shown?BG:0,UI_MEDIUM);
            }
            seq_feedback(160,song_status,GREEN);
            textline(195,"K1 PAT // K2 REP // K3 STEPS",BLUE,1);
            textline(207,"K4 BANK // PRESET ROW // ALGO MOVE",BLUE,1);
            textline(218,"OCT+ ADD // OCT- DEL // PLAY RUN",WHITE,1);return;
        }else if(seq_page==6){
            textline(31,"SONG 2/3 // LIVE",BLUE,1);
            compact_cell(0,"K1 ROW",song.count?song.row[song_row].name:"NONE");
            num_add(s,&n,song_bank+1u);compact_cell(1,"K2 BANK",s);
            n=0;s[0]=0;num_add(s,&n,song_key+1u);compact_cell(2,"K3 KEY",s);compact_cell(3,"K4 LAUNCH",song_quant_names[song.quant]);
            n=0;s[0]=0;str_add(s,&n,"MIDI CH ");num_add(s,&n,song.channel+1u);str_add(s,&n,song.once?" // ONCE":" // LOOP");textline(103,s,WHITE,UI_MEDIUM);
            n=0;s[0]=0;str_add(s,&n,"KEY: ");unsigned a=song.key[song_bank][song_key];if(a)name_add(s,&n,song.row[a-1u].name,8);else str_add(s,&n,"UNASSIGNED");textline(125,s,GREEN,UI_MEDIUM);
            textline(145,song_assign?"PRESS BLACK THEN WHITE":"BLACK: BANK // WHITE: LAUNCH",BLUE,1);
            textline(201,"PRESETS: MIDI CH // ALGO: ONCE/LOOP",BLUE,1);textline(213,"OCT+ ASSIGN // OCT- CLEAR",WHITE,1);
        }else{
            textline(31,"SONG 3/3 // FILE",BLUE,1);
            const mf_entry *e=pattern_selected(&song_files);char base[9]={0};if(e)memcpy(base,e->name,strlen(e->name)-4u);
            compact_cell(0,"K1 FILE",e?base:"NONE");compact_cell(1,"K2 ACTION",song_file_actions[song_file_op]);
            num_add(s,&n,song_char+1u);compact_cell(2,"K3 CHAR",song_confirm==1?s:"--");compact_cell(3,"K4 NAME",song_confirm==1?song_name:"--");
            n=0;s[0]=0;str_add(s,&n,"CURRENT: ");str_add(s,&n,song_active_name[0]?song_active_name:"NEW");if(song_dirty)str_add(s,&n," *");
            textline(103,s,GREEN,UI_MEDIUM);n=0;s[0]=0;str_add(s,&n,"SONGS: ");num_add(s,&n,song_files.total);textline(125,s,WHITE,1);
            n=0;s[0]=0;str_add(s,&n,"PRESET: MIDI BASE ");num_add(s,&n,song.base);textline(140,s,BLUE,1);
            textline(201,song_file_op==SG_FILE_DUP?"CURRENT -> NEW // SHARED PATS":song_file_op==SG_FILE_DUP_PATTERNS?"CURRENT -> NEW // COPY PATS":"OCT+ ACTION / CONFIRM",BLUE,1);textline(213,"OCT+ CONFIRM // OCT- CANCEL",WHITE,1);
        }
        seq_feedback(163,song_status,GREEN);return;
    }
    if(seq_page==4){
        const mf_entry *bank=pattern_selected(&pattern_banks);
        char s[40]={0};unsigned n=0;
        textline(31,"SEQ 4/4 // PATTERN BANKS",BLUE,1);
        str_add(s,&n,"K1 BANK: ");str_add(s,&n,bank?bank->name:"NONE");str_add(s,&n," (");num_add(s,&n,pattern_files.total);str_add(s,&n,")");textline(43,s,WHITE,1);
        n=0;s[0]=0;str_add(s,&n,"RAM ");num_add(s,&n,sequence_pattern+1u);str_add(s,&n," : ");if(pattern_cache[sequence_pattern].parent)name_add(s,&n,pattern_cache[sequence_pattern].file.name,8);else str_add(s,&n,"UNSAVED");
        if(pattern_dirty&(1u<<sequence_pattern))str_add(s,&n," *");
        textline(55,s,GREEN,1);
        for(unsigned r=0;r<MP_ROWS/2u;r++){
            n=0;s[0]=0;
            for(unsigned c=0;c<2u;c++){
                unsigned i=2u*r+c;if(c){while(n<17u)s[n++]=' ';s[n]=0;}
                if(i<pattern_files.count){str_add(s,&n,i==pattern_files.selected?"> ":"  ");name_add(s,&n,pattern_files.row[i].name,(unsigned)strlen(pattern_files.row[i].name)-4u);}
                else if(!i)str_add(s,&n,"NO PATTERNS");
            }
            textline(69+r*17u,s,pattern_files.selected/2u==r?GREEN:WHITE,UI_MEDIUM);
        }
        textline(138,"K2 FILE // K3 ACTION",BLUE,1);
        static const uint8_t cuts[]={0,4,7,10};
        for(unsigned r=0;r<3u;r++){
            n=0;s[0]=0;unsigned active=pattern_op>=cuts[r]&&pattern_op<cuts[r+1u];
            for(unsigned i=cuts[r];i<cuts[r+1u];i++){
                if(i!=cuts[r])str_add(s,&n," // ");
                str_add(s,&n,i==pattern_op?">":"");str_add(s,&n,pattern_ops[i]);
            }textline(149+12u*r,s,active?GREEN:WHITE,1);
        }
        n=0;s[0]=0;
        if(pattern_confirm==1){str_add(s,&n,pattern_name);str_add(s,&n," // PRESET CHAR ");num_add(s,&n,pattern_char+1u);str_add(s,&n," K4 EDIT");}
        else str_add(s,&n,sequence_status);
        seq_feedback(186,s,GREEN);textline(218,"OCT+ CONFIRM // OCT- CANCEL",WHITE,1);return;
    }
    if(seq_page==2){
        char s[40]={0};unsigned n=0;
        str_add(s,&n,"T");num_add(s,&n,active_slot+1u);str_add(s,&n," ");
        if(pattern_cache[sequence_pattern].parent)name_add(s,&n,pattern_cache[sequence_pattern].file.name,(unsigned)strlen(pattern_cache[sequence_pattern].file.name)-4u);
        else{str_add(s,&n,"RAM ");num_add(s,&n,sequence_pattern+1u);}
        if(pattern_dirty&(1u<<sequence_pattern))str_add(s,&n,"*");
        str_add(s,&n," // ");num_add(s,&n,sequence_step/16u+1u);str_add(s,&n,"/");num_add(s,&n,(sequence_bank.length[sequence_pattern][active_slot]+15u)/16u);
        if(sequence_record==2u)str_add(s,&n," REPLACE");else if(sequence_record)str_add(s,&n," REC");else if(sequence_step_keys)str_add(s,&n," STEP KEYS");
        textline(31,s,sequence_record?RED:BLUE,1);
        unsigned playhead=sequence_transport.running&&!sequence_transport.scene&&sequence_transport.pattern==sequence_pattern?sequence_transport.step[active_slot]:UINT32_MAX;
        ui_piano_roll(&sequence_bank,sequence_pattern,active_slot,sequence_step,sequence_note,playhead,sequence_record?&sequence_capture:0,sequence_transport.serial,sq_beat_ticks(macros.meter_unit),musical_bar());
        unsigned start=sequence_step;const sq_note *note=sq_cover(&sequence_bank,sequence_pattern,active_slot,sequence_step,sequence_note,&start);
        char pitch[6];ui_roll_name(pitch,sequence_note);n=0;s[0]=0;str_add(s,&n,"STEP ");num_add(s,&n,sequence_step+1u);str_add(s,&n," NOTE ");str_add(s,&n,pitch);str_add(s,&n,note?" SET":" EMPTY");
        textline(185,s,WHITE,1);n=0;s[0]=0;str_add(s,&n,"K3 VEL ");num_add(s,&n,note?note->velocity:sequence_velocity);str_add(s,&n," // K4 LEN ");num_add(s,&n,note?note->duration:sequence_duration);
        textline(196,s,GREEN,1);textline(207,"K1 STEP K2 PITCH // PRESET PAGE",BLUE,1);textline(216,"ALGO TRACK // OCT+ ADD / OCT- DEL",WHITE,1);return;
    }
    if(seq_page==3){
        char s[40]={0};unsigned n=0;
        str_add(s,&n,"SEQ 2/4 SETUP // T");num_add(s,&n,active_slot+1u);textline(31,s,BLUE,1);
        n=0;s[0]=0;if(pattern_cache[sequence_pattern].parent)name_add(s,&n,pattern_cache[sequence_pattern].file.name,(unsigned)strlen(pattern_cache[sequence_pattern].file.name)-4u);else{str_add(s,&n,"RAM ");num_add(s,&n,sequence_pattern+1u);}
        if(pattern_dirty&(1u<<sequence_pattern))str_add(s,&n,"*");
        pattern_cell(0,"K1 PATTERN",s);n=0;s[0]=0;num_add(s,&n,sequence_bank.length[sequence_pattern][active_slot]);pattern_cell(1,"K2 LENGTH",s);
        pattern_cell(2,"K3 ENTRY",sequence_record==2u?"REPLACE":sequence_record?"OVERDUB":sequence_step_keys?"STEP KEYS":"OFF");n=0;s[0]=0;num_add(s,&n,macros.bpm);pattern_cell(3,"K4 BPM",s);
        ui_seq_overview(&sequence_bank,sequence_pattern,active_slot,WHITE);
        static const char *const counts[]={"OFF","1 BAR","2 BARS"};
        n=0;s[0]=0;str_add(s,&n,"PRESETS: TRACK // COUNT-IN ");str_add(s,&n,counts[metronome_countin]);textline(201,s,BLUE,1);
        textline(213,"PLAY: RUN // OCT+: EXPORT MIDI",WHITE,1);return;
    }
}
#include "take_impl.h"
static void fx_value(unsigned cell,const char *label,unsigned value,const char *suffix){
    char v[40]={0};unsigned n=0;if(value>=10000&&suffix[0]=='H'){num_add(v,&n,value/1000);str_add(v,&n,".");num_add(v,&n,(value%1000)/100);str_add(v,&n,"K");}else{num_add(v,&n,value);str_add(v,&n,suffix);}home_row(cell,label,v);
}
static void record_time_field(void){ui_record_time(record_seconds,GREEN);}
static void record_meter_draw(unsigned level){
    while(ui_record_meter_step(&record_meter,level,GREEN,RED,BG)){
        if(record_active&&(arena.recording.pcm.failed||sie_fault))break;
    }
}
static void record_draw_live(void){
    sr_capture *r=&arena.recording.pcm;
    record_seconds=r->accepted/(2u*record_rates[record_rate]);
    unsigned level=(r->peak*16u+32767u)/32768u;r->peak=0;
    record_meter_draw(level);
    if(!r->failed&&!sie_fault){
        if(record_source&&record_waiting&&wifi_ap_state.negotiated&&!r->started){record_status="ARMED - WAITING FOR SOUND";textline(226,record_status,WHITE,1);}
        if(record_waiting&&r->started&&(!record_source||wifi_ap_state.negotiated)){record_waiting=0;record_status="RECORDING";textline(226,record_status,WHITE,1);}
        record_time_field();
    }
}
static void record_cell(unsigned k,const char *label,const char *value){
    unsigned x=(k&1u)*120u,y=44u+(k/2u)*42u;
    border(x,y,120,42);ui_k_option(x,y,120,label,WHITE);
    text_region(x+6,y+19,108,value,GREEN,0,2,1);
}
static void record_value(unsigned k,const char *label,unsigned v,const char *suffix){
    char s[40]={0};unsigned n=0;num_add(s,&n,v);str_add(s,&n,suffix);record_cell(k,label,s);
}
static void record_db(unsigned k,const char *label,unsigned index){
    char s[40]={0};unsigned n=0;
    if(!index)str_add(s,&n,"OFF");else{str_add(s,&n,"-");num_add(s,&n,63-3*index);str_add(s,&n," DB");}
    record_cell(k,label,s);
}
static void ui_record_screen(void){
    static const char *const rates[]={"11.025K","22.05K","44.1K"};
    if(record_page==3){
        textline(31,"REC 4/4 // MULTISAMPLE",BLUE,1);
        record_cell(0,"K1 DESTINATION",record_multi?"INSTRUMENT":"RECORDINGS");
        if(record_multi){
            char bank[8];sr_bank_name(bank,record_bank);record_cell(1,"K2 BANK",bank);
            record_value(2,"K3 NEXT NOTE",record_note,"");record_value(3,"K4 NOTE STEP",record_step,"");
        }else{record_cell(1,"K2 BANK","--");record_cell(2,"K3 NEXT NOTE","--");record_cell(3,"K4 NOTE STEP","--");}
        textline(151,"RECORD EACH NOTE // SAVED: ADVANCE",BLUE,1);
        textline(164,"EXISTING NOTES NEVER REPLACED",WHITE,1);
        textline(213,"REC: START // SELECT: PAGE",BLUE,1);return;
    }
    if(record_page==2){
        textline(31,"REC 3/4 // SOURCE",BLUE,1);
        record_cell(0,"K1 SOURCE",record_source?"WIFI":"USB");
        if(record_source&&wifi_identity_ready){
            char label[40]={0};unsigned n=0;
            str_add(label,&n,"SSID: ");str_add(label,&n,wifi_ssid);textline(96,label,WHITE,1);
            n=0;label[0]=0;str_add(label,&n,"PASS: ");str_add(label,&n,wifi_pass);textline(112,label,WHITE,1);
            textline(130,"IP: 192.168.4.1:6980",WHITE,1);
            textline(146,"VBAN: STREAMER // PCM16",WHITE,1);
            n=0;label[0]=0;str_add(label,&n,"CONNECTED: ");num_add(label,&n,wifi_clients);textline(162,label,GREEN,1);
        }else{
            textline(96,record_source?"WIFI IDENTITY ON USB":"USB AUDIO VIA HUB",WHITE,1);
            textline(112,"",WHITE,1);textline(130,"",WHITE,1);textline(146,"",WHITE,1);textline(162,"",WHITE,1);
        }
        textline(213,"REC: START // SELECT: PAGE",BLUE,1);return;
    }
    char fmt[40]={0};unsigned f=0;str_add(fmt,&f,record_page?"REC 2/4 // SETTINGS":record_source?"REC 1/4 // WIFI / MONO":"REC 1/4 // USB AUDIO / MONO");
    if(record_diag.reason&&record_diag.rate){
        fmt[0]=0;f=0;str_add(fmt,&f,record_page?"REC 2/4 // ":"REC 1/4 // ");num_add(fmt,&f,record_diag.rate);
        str_add(fmt,&f," ");num_add(fmt,&f,record_diag.channels);str_add(fmt,&f,"CH ");num_add(fmt,&f,record_diag.bits);str_add(fmt,&f,"BIT");
    }
    textline(31,fmt,BLUE,1);
    if(record_page){
        static const char *const trims[]={"OFF","START","END","BOTH"};
        if(record_pre)record_value(0,"K1 PRE-REC",record_pre*10," MS");else record_cell(0,"K1 PRE-REC","OFF");
        record_cell(1,"K2 AUTO TRIM",trims[record_trim]);
        record_db(2,"K3 SILENCE",record_silence);
        record_cell(3,"RECORD LIMIT","USB/FAT32");
    }else{
        record_cell(0,"K1 RATE",rates[record_rate]);record_value(1,"K2 GAIN",record_gain,"%");
        record_db(2,"K3 THRESHOLD",record_threshold);
        char a[40]={0};unsigned n=0;
        if(record_auto){num_add(a,&n,record_auto/10);str_add(a,&n,".");num_add(a,&n,record_auto%10);str_add(a,&n," S");}
        else str_add(a,&n,"OFF");
        record_cell(3,"K4 AUTO STOP",a);
    }
    /* Keep exact cause visible even when dirty-media warning takes footer. */
    const char *rec_label=record_diag.reason?(record_diag.saved?sr_capture_interruption(record_diag.reason):sr_capture_failure(record_diag.reason)):"INPUT LEVEL";
    textline(130,rec_label?rec_label:"CAPTURE INTERRUPTED",record_diag.reason?RED:BLUE,1);border(5,142,230,14);
    /* Draw meter's empty slots only on entry / after stop; never on knob turns. */
    if(!record_active){
        if(!record_meter_init){for(unsigned i=0;i<16;i++)lcd_fill(8+i*14,145,12,8,BG);lcd_sync();record_meter_init=1;}
        record_meter_draw(0);
    }
    char s[40]={0};unsigned n=0;
    if(record_diag.reason){
        str_add(s,&n,"PKT:");num_add(s,&n,record_diag.packets);if(!record_source){str_add(s,&n," RX:");num_add(s,&n,record_diag.rx);
        str_add(s,&n," CSR:");num_add(s,&n,record_diag.csr);str_add(s,&n," F:");num_add(s,&n,record_diag.schedule);
        str_add(s,&n,record_diag.opcode==0x2a?" W":record_diag.opcode==0x28?" R":" A");
        num_add(s,&n,record_diag.stage);
        str_add(s,&n,record_diag.owner==UH_BULK?"B":record_diag.owner==UH_AUDIO?"A":"-");}
    }
    textline(156,s,BLUE,1);
    s[0]=0;n=0;str_add(s,&n,"FILE: ");name_add(s,&n,record_name,12);
    textline(164,s,WHITE,1);
    s[0]=0;n=0;
    if(record_diag.bulk_us){str_add(s,&n,record_source?"WRITE MAX: ":"BULK MAX: ");num_add(s,&n,record_diag.bulk_us);str_add(s,&n," US");}
    else if(record_diag.buffered&&record_diag.saved)str_add(s,&n,"BUFFERED SAVE");
    textline(175,s,BLUE,1);
    s[0]=0;n=0;str_add(s,&n,"USB/FAT32");
    text_region(6,186,84,s,BLUE,0,1,0);
    record_time_field();
    s[0]=0;n=0;
    if(record_diag.stall_us){str_add(s,&n,"STALL:");num_add(s,&n,record_diag.stall_us);str_add(s,&n,"US CSR:");num_add(s,&n,record_diag.stall_csr);str_add(s,&n," OFF:");num_add(s,&n,record_diag.stall_offset);}
    if(!record_diag.stall_us&&record_last.cluster){str_add(s,&n,"SELECT: PAGE // LAST: ");name_add(s,&n,record_last.name,12);}
    textline(202,s,BLUE,1);
    textline(213,record_last.cluster&&!record_active&&(!buffering||preview)?"REC: START/STOP//PLAY: LAST//EDIT/ENV":"REC: START/STOP // SELECT: PAGE",BLUE,1);
}
static void ui_fx(void){
    static const char *const pages[]={"DRIVE","DELAY","REVERB","CHORUS","CUTOFF","RESONANCE","BITCRUSH","DOWNSAMPLE","BPM"};
    static const char *const types[]={"OFF","LP","HP","BP","NOTCH"};
    static const char *const shapes[]={"HARD","SOFT","FOLD"};
    static const char *const sync[]={"FREE","1/16","1/8T","1/8","1/8D","1/4"};
    const fx_params *f=render_gate==1u&&((prepared_mask|sequence_transport.auto_active)&(1u<<active_slot))?&player.track[active_slot].fx:&tracks[active_slot].fx;
    char title[40]={0};unsigned n=0;str_add(title,&n,"FX ");num_add(title,&n,fx_page+1);str_add(title,&n,"/9 // ");
    str_add(title,&n,"T");num_add(title,&n,active_slot+1);str_add(title,&n,": ");
    str_add(title,&n,pages[fx_page]);textline(31,title,BLUE,1);
    if(fx_page==0){fx_value(0,"DRIVE",f->drive,"%");home_row(1,"SHAPE",shapes[f->drive_shape]);fx_value(2,"TONE",f->drive_tone,"%");fx_value(3,"MIX",100-f->drive_dry,"%");}
    else if(fx_page==1){fx_value(0,"DELAY",f->delay,"%");fx_value(1,"FREE TIME",20+10*f->delay_time,"MS");fx_value(2,"FEEDBACK",f->delay_feedback,"%");home_row(3,"SYNC",sync[f->delay_sync]);}
    else if(fx_page==2){fx_value(0,"REVERB",f->reverb,"%");fx_value(1,"SIZE",f->reverb_size,"%");fx_value(2,"DECAY",f->reverb_decay,"%");fx_value(3,"DAMP",f->reverb_damp,"%");}
    else if(fx_page==3){fx_value(0,"CHORUS",f->chorus,"%");fx_value(1,"RATE",f->chorus_rate,"%");fx_value(2,"DEPTH",f->chorus_depth,"%");fx_value(3,"WIDTH",f->chorus_width,"%");}
    else if(fx_page==4){fx_value(0,"CUTOFF",fx_hz(f->cutoff),"HZ");home_row(1,"FILTER",types[f->type]);fx_value(2,"MIX",100-f->filter_dry,"%");home_row(3,"--","");}
    else if(fx_page==5){fx_value(0,"RESONANCE",f->resonance,"%");fx_value(1,"CUTOFF",fx_hz(f->cutoff),"HZ");home_row(2,"FILTER",types[f->type]);fx_value(3,"MIX",100-f->filter_dry,"%");}
    else if(fx_page==6){fx_value(0,"CRUSH",16-f->crush,"BIT");fx_value(1,"MIX",100-f->crush_dry,"%");home_row(2,"--","");home_row(3,"--","");}
    else if(fx_page==7){fx_value(0,"DOWNSAMPLE",f->down+1," X");fx_value(1,"MIX",100-f->down_dry,"%");home_row(2,"--","");home_row(3,"--","");}
    else {
        static const char *const divisions[]={"OFF","1/16","1/8","1/4","1/2","1 BAR","2 BAR","4 BAR","8 BAR"};
        const st_track *t=&tracks[active_slot];
        fx_value(0,"BPM",macros.bpm,"");
        home_row(1,"QUANTIZE",divisions[t->quantize]);
        home_row(2,"LOOP SYNC",divisions[t->sync]);
        home_row(3,"RESET GRID","IDLE +");
    }
    textline(213,"PRESET: TRACK // SELECT: PAGE",BLUE,1);
    if(rec_wait==2)textline(201,"TURN TARGET KNOB TO LEARN",GREEN,1);
    else if(fx_page==1&&f->delay_sync){char s[40]={0};unsigned i=0;str_add(s,&i,"SYNC TIME: ");num_add(s,&i,fx_delay_ms(f,macros.bpm));str_add(s,&i,"MS");textline(201,s,WHITE,1);}
    else if(fx_page==8)ui_timing_status();
    else textline(201,"",WHITE,1);
}
static void rec_col(char *s,unsigned pos,unsigned width,unsigned val){
    char b[40]={0};unsigned n=0;num_add(b,&n,val);if(n>width)n=width;memcpy(s+pos,b,n);
}
static void ui_rec(void){
    char s[40]={0};unsigned n=0;
    str_add(s,&n,"LFO // CC MACROS ");num_add(s,&n,macros.count);str_add(s,&n,"/");num_add(s,&n,CC_MAX);textline(31,s,BLUE,1);
    textline(45,rec_delete?"DELETE? OCT+ YES // OCT- NO":rec_wait==1?"SEND CC FROM CONTROLLER":rec_wait==2?"FX/GLO: TURN TARGET KNOB":"SELECT: ROW // ALGO: ON/OFF",GREEN,1);
    textline(59,"CC  CH  TARGET        TYP  RANGE  RV ON",WHITE,1);
    unsigned first=(rec_pick/6)*6;
    for(unsigned j=0;j<6;j++){
        unsigned i=first+j;char row[41];memset(row,' ',40);row[40]=0;
        if(i<macros.count){const cc_row *r=&macros.row[i];rec_col(row,0,3,r->cc);rec_col(row,4,2,r->ch+1);
            if(r->track==CC_GLOBAL)memcpy(row+8,"G:",2);else{row[8]='T';row[9]='1'+r->track;row[10]=':';}
            const char *name=cc_specs[r->target].name;unsigned len=0;while(len<11&&name[len])len++;memcpy(row+(r->track==CC_GLOBAL?10:11),name,len);
            memcpy(row+22,r->flags&CC_TOGGLE?"TGL":"RNG",3);rec_col(row,27,3,r->lo);row[30]='-';rec_col(row,31,3,r->hi);row[35]=r->flags&CC_REVERSE?'Y':'N';row[38]=r->flags&CC_ON?'Y':'N';
        }
        textline_bg(73+19*j,row,i==rec_pick&&i<macros.count?WHITE:BLUE,i==rec_pick&&i<macros.count?BG:0,1);
    }
    textline(191,"K1 TYPE K2 MIN K3 MAX K4 REVERSE",WHITE,1);
    textline(204,"OCT+ ADD // OCT- DELETE/CANCEL",BLUE,1);
}
static int eq_old[4]={127,127,127,127};
static void ui_eq(void){
    static const char *const labels[]={"LOW","MID","HIGH","EQ"};
    static const char *const knobs[]={"K1","K2","K3","K4"};
    int values[4]={project_eq.low,project_eq.mid,project_eq.high,project_eq.on};
    textline(31,"GLO 3/5 // GLOBAL EQ",BLUE,1);
    for(unsigned i=0;i<4;i++){
        unsigned x=60*i;char v[40]={0};unsigned n=0;
        border(x,45,60,149);ui_k_option(x,45,60,knobs[i],WHITE);
        text_region(x+6,65,48,labels[i],WHITE,0,1,1);
        if(i==3)text_region(x+6,94,48,values[i]?"ON":"OFF",GREEN,0,2,1);
        else{
            if(values[i]<0)v[n++]='-';else if(values[i]>0)v[n++]='+';
            /* Maximum text length is 3; num_add capacity is not reached. */
            num_add(v,&n,values[i]<0?-values[i]:values[i]);
            text_region(x+6,81,48,v,GREEN,0,2,1);
            if(eq_old[i]!=values[i]){
                lcd_fill(x+20,107,20,78,0);
                lcd_fill(x+20,145,20,1,BLUE);
                unsigned h=(unsigned)(values[i]<0?-values[i]:values[i])*2;
                if(h)lcd_fill(x+20,values[i]>0?145-h:146,20,h,GREEN);
                lcd_sync();
            }
        }
        eq_old[i]=values[i];
    }
    textline(213,rec_wait==2?"TURN TARGET KNOB TO LEARN":"SELECT: PAGE // PLAY: PANIC",BLUE,1);
}
static void perf_cell(unsigned x,unsigned y,unsigned w,unsigned h,const char *label,const char *value){
    border(x,y,w,h);text_region(x+6,y+5,w-12,label,WHITE,0,1,0);
    text_region(x+6,y+19,w-12,value,GREEN,0,2,1);
}
static void perf_num(char *s,unsigned value,unsigned valid,const char *suffix){
    unsigned n=0;s[0]=0;if(valid){num_add(s,&n,value);str_add(s,&n,suffix);}else str_add(s,&n,"--");
}
static void perf_ms(char *s,unsigned us,unsigned valid){
    unsigned n=0;s[0]=0;if(!valid){str_add(s,&n,"--");return;}
    num_add(s,&n,us/1000);str_add(s,&n,".");num_add(s,&n,(us/100)%10);str_add(s,&n," MS");
}
static void ui_perf(void){
    char s[40];unsigned n=0;
    textline(31,"GLO 4/5 // USB PERFORMANCE",BLUE,1);
    perf_num(s,perf_seq.kbps,perf_ready," KB/S");perf_cell(0,44,120,44,"SEQ READ",s);
    perf_num(s,perf_multi.kbps,perf_ready," KB/S");perf_cell(120,44,120,44,"MULTI READ",s);
    unsigned avg=perf_live?perf_live_result.avg_us:(perf_seq.avg_us+perf_multi.avg_us)/2;
    unsigned peak=perf_live?perf_live_result.peak_us:perf_seq.peak_us>perf_multi.peak_us?perf_seq.peak_us:perf_multi.peak_us;
    unsigned valid=perf_live?perf_live_result.peak_us!=0:perf_ready;
    perf_ms(s,avg,valid);perf_cell(0,88,120,44,"AVG LATENCY",s);
    perf_ms(s,peak,valid);perf_cell(120,88,120,44,"PEAK LATENCY",s);
    textline(137,"USB STREAM EST. (80% MONO)",BLUE,1);
    const unsigned rates[3]={11025,22050,44100};
    const char *const labels[3]={"11K","22K","44K"};
    for(unsigned i=0;i<3;i++){perf_num(s,up_capacity(perf_multi.kbps,rates[i]),perf_ready,"");perf_cell(i*80,150,80,40,labels[i],s);}
    s[0]=0;
    if(perf_live){str_add(s,&n,"LIVE: ");num_add(s,&n,perf_live_result.kbps);str_add(s,&n," KB/S // U:");unsigned u=0;for(unsigned i=0;i<PV_TRACKS;i++)u+=player.track[i].underruns;num_add(s,&n,u);str_add(s,&n," D:");num_add(s,&n,audio_late);}
    else str_add(s,&n,perf_ready?"BENCHMARK // NOT ACTUAL VOICE LIMIT":status);
    textline(196,s,WHITE,1);
    textline(213,perf_live?"K4: TEST // PLAY: STOP MONITOR":"K4: RUN TEST // PLAY: LIVE MONITOR",BLUE,1);
}
static void ui_perf_write(void){
    char s[40];
    textline(31,"GLO 5/5 // USB WRITE TEST",BLUE,1);
    perf_num(s,perf_write_result.io.kbps,perf_write_ready," KB/S");perf_cell(0,44,120,44,"SEQ WRITE",s);
    perf_num(s,perf_write_result.bytes/1024u,perf_write_ready," KIB");perf_cell(120,44,120,44,"TESTED DATA",s);
    perf_ms(s,perf_write_result.io.avg_us,perf_write_ready);perf_cell(0,88,120,44,"AVG LATENCY",s);
    perf_ms(s,perf_write_result.io.peak_us,perf_write_ready);perf_cell(120,88,120,44,"PEAK LATENCY",s);
    textline(140,"2 KIB BATCHES // UP TO 2 MIB",BLUE,1);
    textline(156,"TEMP SPACE ONLY - NO FILE",WHITE,1);
    textline(171,"KEEP USB CONNECTED DURING TEST",WHITE,1);
    textline(196,perf_write_confirm?"PLAY TO CONFIRM WRITE TEST":"K4 CLOCKWISE TO ARM TEST",perf_write_confirm?GREEN:BLUE,1);
    textline(213,perf_write_confirm?"K4: CANCEL // PLAY: START":"K4: ARM // PLAY: PANIC",BLUE,1);
}
static void ui_glo(void){
    if(glo_page==4){ui_perf_write();return;}
    if(glo_page==3){ui_perf();return;}
    if(glo_page==2){ui_eq();return;}
    textline(31,glo_page?"GLO 2/5 // MIXER / TUNING":"GLO 1/5 // TRACKS",BLUE,1);
    if(glo_page)ui_mixer_header(WHITE,BLUE);else ui_track_header(0,WHITE,BLUE);
    for(unsigned i=0;i<PV_TRACKS;i++){
        const st_track *t=&tracks[i];
        if(glo_page)ui_mixer_row(i,t->enabled,param_value(i,CT_VOLUME),(int)param_value(i,CT_PAN)-100,t->transpose,
                                 t->delay_ms,i==active_slot,WHITE,BLUE,BG);
        else ui_track_row(i,t->mode,t->channel,t->enabled,t->gate,
                          i==active_slot,WHITE,BLUE,BG);
    }
    char s[40]={0};unsigned n=0;int oct=keyboard_octave;
    str_add(s,&n,"T");num_add(s,&n,active_slot+1);str_add(s,&n," OCT:");str_add(s,&n,oct<0?"-":"+");num_add(s,&n,(unsigned)(oct<0?-oct:oct));
    str_add(s,&n," // NOTES ");num_add(s,&n,kb_note(oct,0));str_add(s,&n,"-");num_add(s,&n,kb_note(oct,KB_COUNT-1));str_add(s,&n," // PRESET");
    textline(213,rec_wait==2?"TURN TARGET KNOB TO LEARN":s,BLUE,1);
}
static void edit_time(char s[40],uint32_t frames,uint32_t rate){
    unsigned n=0;s[0]=0;
    if(!rate){num_add(s,&n,frames);str_add(s,&n," F");return;}
    num_add(s,&n,frames/rate);str_add(s,&n,".");
    unsigned ms=(frames%rate)*1000u/rate;
    if(ms<100u)str_add(s,&n,"0");
    if(ms<10u)str_add(s,&n,"0");
    num_add(s,&n,ms);str_add(s,&n,"S");
}
static void ui_edit(void){
    const mf_entry *entry=st_selected(&files);char s[40]={0};unsigned n=0;
    static const char *const titles[]={"EDIT 1/5 TRIM // ","EDIT 2/5 PROCESS // ","EDIT 3/5 CHOP // ","EDIT 4/5 EXPORT // ","EDIT 5/5 LOOP // "};
    str_add(s,&n,titles[edit_page]);
    name_add(s,&n,editor.valid&&entry?entry->name:"SELECT WAV IN SEL",20);
    textline(31,s,BLUE,1);
    border(7,43,226,98);
    if(edit_page==4)ui_edit_loop_wave(&editor);
    else if(edit_page>=2)ui_edit_wave_marks(&editor,&chop,edit_page==2&&chop_method==SC_MANUAL?se_column(&editor,chop_cursor):edit_page==3&&chop.count?se_column(&editor,chop.edge[chop_slice]):-1);
    else if(edit_page==0)ui_edit_wave_marks(&editor,0,se_column(&editor,edit_cursor));
    else ui_edit_wave(&editor);
    if(editor.valid){
        if(edit_page==2){
            static const char *const modes[]={"MANUAL","EQUAL","SILENCE","TRANSIENT","LAZY"};
            ui_edit_cell(0,"K1 METHOD",modes[chop_method]);
            n=0;s[0]=0;
            if(chop_method==SC_MANUAL){
                char label[40]={0};unsigned m=0;str_add(label,&m,"K2 ");
                if(chop_marker){str_add(label,&m,"MARK ");num_add(label,&m,chop_marker);}
                else str_add(label,&m,"NEW MARK");
                edit_time(s,chop_cursor,editor.span<2u*SE_COLS?0:editor.rate);ui_edit_cell(1,label,s);
            }else if(chop_method==SC_EQUAL){num_add(s,&n,chop_equal_count);ui_edit_cell(1,"K2 SLICES",s);}
            else if(chop_method==SC_LAZY)ui_edit_cell(1,"KEYS","MARK");
            else{str_add(s,&n,"-");num_add(s,&n,63-3*chop_threshold);str_add(s,&n," DB");ui_edit_cell(1,"K2 LEVEL",s);}
            if(chop_method==SC_SILENCE||chop_method==SC_TRANSIENT){n=0;s[0]=0;num_add(s,&n,chop_gap);str_add(s,&n," MS");ui_edit_cell(2,"K3 MIN GAP",s);}
            else{edit_time(s,editor.span,editor.rate);ui_edit_cell(2,"K3 VIEW WIDTH",s);}
            edit_time(s,editor.view,editor.rate);ui_edit_cell(3,"K4 SCROLL",s);
            n=0;s[0]=0;num_add(s,&n,chop.count);str_add(s,&n," SLICES // ");
            str_add(s,&n,chop_method==SC_MANUAL?"PRESET: MARK // ALGO: +/-":chop_method==SC_LAZY?"EDIT: RESET // KEYS: MARK":"EDIT: DETECT/GENERATE");
            textline(207,s,BLUE,1);
            textline(216,chop_method==SC_LAZY?"PLAY: LAZY CHOP // SAVE: EXPORT":"PLAY: SOURCE // EDIT: APPLY // SAVE",WHITE,1);
        }else if(edit_page==4){
            uint32_t rate=editor.span<2u*SE_COLS?0:editor.rate;
            edit_time(s,editor.loop.start,rate);ui_edit_cell(0,"K1 LOOP START",s);
            edit_time(s,editor.loop.end,rate);ui_edit_cell(1,"K2 LOOP END",s);
            n=0;s[0]=0;if(editor.loop.fade&&editor.loop.fade<editor.rate/1000u){num_add(s,&n,editor.loop.fade);str_add(s,&n," F");}else{num_add(s,&n,(editor.loop.fade*1000u+editor.rate/2u)/editor.rate);str_add(s,&n," MS");}ui_edit_cell(2,"K3 CROSSFADE",s);
            ui_edit_cell(3,"K4 LOOP/TAIL",editor.loop_enabled?(editor.loop.tail?"TAIL ON":"TAIL OFF"):"OFF");
            textline(207,"PRESET: ZOOM // ALGO: SCROLL",BLUE,1);
            textline(216,"PLAY: LOOP // HOLD OCT+: FULL",WHITE,1);
        }else if(edit_page==3){
            n=0;s[0]=0;num_add(s,&n,chop_base);ui_edit_cell(0,"K1 FIRST NOTE",s);
            n=0;s[0]=0;if(chop_target){str_add(s,&n,"T");num_add(s,&n,chop_target);str_add(s,&n,tracks[chop_target-1].mode==(chop_multi?ST_MULTI:ST_MAP)?(chop_multi?" MULTI":" MAP"):" WRONG MODE");}else str_add(s,&n,"OFF");
            ui_edit_cell(1,"K2 ASSIGN",s);
            n=0;s[0]=0;num_add(s,&n,chop_slice+1);str_add(s,&n," / ");num_add(s,&n,chop.count);ui_edit_cell(2,"K3 AUDITION",s);
            ui_edit_cell(3,"K4 EXPORT",chop_multi?"INSTRUMENT":"CHOPS");
            textline(207,chop_multi?"INSTRUMENTS/TAKE // TRIMMED NOTES":"SAMPLES/CHOPS // NEW WAVS ONLY",BLUE,1);
            textline(216,"PLAY: SLICE // SAVE: EXPORT",WHITE,1);
        }else if(edit_page==1){
            n=0;s[0]=0;
            if(edit_params.gain_step==SE_GAIN_NORMALIZE)str_add(s,&n,"NORMALIZE");
            else{num_add(s,&n,5u*edit_params.gain_step);str_add(s,&n,"%");}
            ui_edit_cell(0,"K1 GAIN",s);
            n=0;s[0]=0;num_add(s,&n,edit_params.fade_in_ms);str_add(s,&n," MS");ui_edit_cell(1,"K2 FADE IN",s);
            n=0;s[0]=0;num_add(s,&n,edit_params.fade_out_ms);str_add(s,&n," MS");ui_edit_cell(2,"K3 FADE OUT",s);
            ui_edit_cell(3,"K4 REVERSE",edit_params.reverse?"ON":"OFF");
            textline(207,"SOURCE WAVE // SELECT: PAGE",BLUE,1);
        }else{
            uint32_t rate=editor.span<2u*SE_COLS?0:editor.rate;
            edit_time(s,editor.start,rate);ui_edit_cell(0,"K1 START",s);
            edit_time(s,editor.end,rate);ui_edit_cell(1,"K2 END",s);
            edit_time(s,editor.span,rate);ui_edit_cell(2,"K3 VIEW WIDTH",s);
            edit_time(s,editor.view,rate);ui_edit_cell(3,"K4 SCROLL",s);
            char time[40];edit_time(time,edit_cursor,rate);n=0;s[0]=0;str_add(s,&n,"ALGO CURSOR: ");str_add(s,&n,time);textline(207,s,BLUE,1);
        }
        if(edit_page<2)textline(216,edit_page==1&&edit_saved_valid?"PLAY: SAVED WAV // SAVE: NEW":edit_page==0?"PLAY: CURSOR // HOLD OCT+: LOOP":"PLAY: TRIM // SAVE: NEW WAV",WHITE,1);
    }else{
        static const char *const labels[5][4]={{"K1 START","K2 END","K3 VIEW WIDTH","K4 SCROLL"},
            {"K1 GAIN","K2 FADE IN","K3 FADE OUT","K4 REVERSE"},{"K1 METHOD","K2 MARK","K3 VIEW WIDTH","K4 SCROLL"},
            {"K1 FIRST NOTE","K2 ASSIGN","K3 AUDITION","EXPORT"},{"K1 LOOP START","K2 LOOP END","K3 CROSSFADE","K4 LOOP/TAIL"}};
        for(unsigned i=0;i<4;i++)ui_edit_cell(i,labels[edit_page][i],"--");
        textline(207,"SELECT A WAV IN SEL FIRST",BLUE,1);textline(216,"SEL: BACK",WHITE,1);
    }
}
/* Exclusive storage progress overlays only the source waveform interior.
   The normal waveform and unchanged controls are restored after the write. */
static void edit_progress(void *ctx,unsigned phase,unsigned percent){
    (void)ctx;char s[40]={0};unsigned n=0;
    const char *label=phase==SE_ANALYZE?"ANALYZING PEAK":phase==SE_WRITE?"PROCESSING WAV":phase==SE_FINALIZE?"FINALIZING":"SAVED";
    text_region(EDIT_X,60,224,label,WHITE,0,1,1);
    num_add(s,&n,percent);str_add(s,&n,"%");text_region(EDIT_X,77,224,s,WHITE,0,1,1);
    lcd_fill(16,94,208,1,BLUE);lcd_fill(16,112,208,1,BLUE);
    lcd_fill(16,95,1,17,BLUE);lcd_fill(223,95,1,17,BLUE);
    unsigned fill=206u*percent/100u;
    if(fill)lcd_fill(17,95,fill,17,GREEN);
    if(fill<206u)lcd_fill(17+fill,95,206u-fill,17,BG);
    lcd_sync();fm1_wdt_feed();
}
static void edit_save_action(void){
    if(!mounted||!editor.valid||!st_selected(&files)){edit_status="SELECT WAV IN SEL";dirty=1;return;}
    if(vol.write_failed||sie_fault){edit_status="USB ERROR - CHECK STICK";dirty=1;return;}
    if((edit_page==4||(edit_page<2&&editor.loop_enabled))&&!sel_quiet()){edit_confirm=0;edit_status="STOP SOUND FIRST";dirty=1;return;}
    if(edit_page==2){if(preview)request_prepare();edit_page=3;chop_bounds();return;}
    if(edit_page==3){
        if(!sc_valid(&chop,editor.start,editor.end)){edit_status="INVALID SLICES";dirty=1;return;}
        if((chop_multi||chop_target)&&chop.count>128u-chop_base){edit_status="MIDI NOTE RANGE EXCEEDED";dirty=1;return;}
        if(chop_target){
            st_track *t=&tracks[chop_target-1];
            if(t->mode!=(chop_multi?ST_MULTI:ST_MAP)){edit_status=chop_multi?"TARGET MUST BE MULTI":"TARGET MUST BE MAP";dirty=1;return;}
            if(!chop_multi&&!st_map_range_free(t,chop_base,chop.count)){edit_status="NOTE RANGE OCCUPIED";dirty=1;return;}
        }
    }
    if(!edit_confirm){edit_confirm=1;dirty=1;return;}
    if(dirty)return; /* show confirmation before accepting the second press */
    if(edit_page==4||(edit_page<2&&editor.loop_enabled)){unsigned paused;if(!sel_lock(&paused)){edit_confirm=0;edit_status="STOP SOUND FIRST";dirty=1;return;}}
    edit_confirm=0;request_prepare();auto_pending=0;buffering=1;perf_live=0;
    memset(&player,0,sizeof player);vol.errors=0;
    status=edit_status=edit_page==3?"EXPORTING SLICES":"SAVING NEW WAV";probe_status(edit_status);
    ui_text_invalidate(EDIT_Y,EDIT_H);
    for(unsigned y=EDIT_Y;y<EDIT_Y+EDIT_H;y+=8){lcd_fill(EDIT_X,y,224,8,0);lcd_sync();}
    mf_entry result;uint32_t samples=catalog.category[chop_multi&&edit_page==3?ST_INSTRUMENTS:ST_SAMPLES];
    unsigned completed=0;uint32_t chop_folder=0;int rc;
    if(edit_page==3&&chop_multi)rc=se_save_multisamples(&vol,catalog.root,&samples,st_selected(&files),&editor,&chop,&arena.edit_work,
                       write_sector,sync_usb,edit_progress,0,&chop_folder,arena.edit_work.slices,&completed,chop_base,sr_level(chop_threshold));
    else if(edit_page==3)rc=se_save_slices(&vol,catalog.root,&samples,st_selected(&files),&editor,&chop,&arena.edit_work,
                       write_sector,sync_usb,edit_progress,0,&chop_folder,chop_target?arena.edit_work.slices:0,&completed);
    else rc=se_save_wav(&vol,catalog.root,&samples,st_selected(&files),&editor,&edit_params,&arena.edit_work,
                       write_sector,sync_usb,edit_progress,0,&result);
    if(samples)catalog.category[chop_multi&&edit_page==3?ST_INSTRUMENTS:ST_SAMPLES]=samples;
    ui_text_invalidate(EDIT_Y,EDIT_H);editor.plot_dirty=1;buffering=0;
    uint32_t ie=fm1_icfg();fm1_irq_off();
    for(unsigned i=0;i<7;i++)knob_steps[i]=0;
    play_events=button_events=0;cc_rd=cc_wr;midi_rd=midi_wr;fm1_icfg_set(ie);fm1_irq_on();
    if(sie_fault||vol.write_failed){disconnect("USB ERROR - CHECK STICK ON PC");return;}
    if(edit_page==3){
        unsigned n=0;edit_result[0]=0;str_add(edit_result,&n,"SAVED ");num_add(edit_result,&n,completed);str_add(edit_result,&n," WAVS");
        if(!rc&&chop_target){
            st_track *t=&tracks[chop_target-1];
            if(chop_multi){t->instrument=chop_folder;str_add(edit_result,&n," + MULTI T");num_add(edit_result,&n,chop_target);}
            else if(st_map_assign_batch(t,chop_base,chop_folder,arena.edit_work.slices,completed)){
                str_add(edit_result,&n," + MAP T");num_add(edit_result,&n,chop_target);
            }else str_add(edit_result,&n," - NO MAP");
        }else if(rc)str_add(edit_result,&n," - NO MAP");
        edit_status=edit_result;
    }else if(!rc){
        unsigned n=0;edit_result[0]=0;str_add(edit_result,&n,"SAVED: ");name_add(edit_result,&n,result.name,22);
        edit_saved=result;edit_saved_valid=1;edit_status=edit_result;
    }else edit_status="WAV NOT SAVED - CHECK USB";
    request_prepare();
}
static void ui_draw(void){
    static unsigned last_view=UINT32_MAX,last_save_op=UINT32_MAX;
    unsigned view=ui_view_key(screen,screen==GLO?glo_page:screen==FX?fx_page:screen==REC?record_page:screen==ENV?env_page:screen==HOME?(calibration==2?11:about?12:home_page):screen==SEQ?seq_page-2u:screen==ARP?auto_page:0u);
    if(screen==SEQ&&seq_page==8&&scene_assign)view|=0x10000u;
    if(screen==SEQ&&take_page()){if(take_recording||take_finalize)view|=0x20000u;else if(take_playing)view|=0x40000u;}
    if(ui_begin_view(&last_view,view)){
        for(unsigned i=0;i<4;i++)eq_old[i]=127;
        last_save_op=UINT32_MAX;record_meter_init=0;ui_roll_reset();if(screen==EDIT)editor.plot_dirty=1;
        ui_header(1);
    }
    /* K1 changes only the operation body, never the page/header/frame. */
    if(screen==SAVE&&save_op!=last_save_op){
        if(last_save_op!=UINT32_MAX)ui_clear(75,131);
        last_save_op=save_op;
    }
    if(screen==SAVE)ui_save();
    else if(screen==ENV&&env_page)ui_env_note();
    else if(screen==SEL)ui_sel();
    else if(screen==ENV)ui_browser();
    else if(screen==HOME)ui_home();
    else if(screen==SEQ)ui_sequence();
    else if(screen==ARP)ui_automation();
    else if(screen==GLO)ui_glo();
    else if(screen==FX)ui_fx();
    else if(screen==LFO)ui_rec();
    else if(screen==REC)ui_record_screen();
    else if(screen==EDIT)ui_edit();
    if(screen==SAVE&&save_done){
        /* The completed bar is invalidated by the explicit bottom clear
           after save, not by ordinary knob updates. */
        if(save_done==1){project_progress(&save_done,SP_COMPLETE,100);save_done=2;}
    }else ui_status();
    ui_header(0);
}
static void fm1_fault(const fm1_crash_t *c){
    (void)c;fm1_audio_stop();fm1_usb_host_off();fm1_enter_uboot();
}
extern uint32_t _bss_start[],_bss_end[],_pool_start[],_pool_end[],_data_load[],_data_start[],_data_end[],_ram_text_load[];
void fm1_cstart(void){
    fm1_core1_stop();
    for(uint32_t *d=_bss_start;d<_bss_end;d++)*d=0;
    for(uint32_t *d=_pool_start;d<_pool_end;d++)*d=0;
    for(uint32_t *s=_data_load,*d=_data_start;d<_data_end;d++,s++)*d=*s;
    const uint32_t *rs=_ram_text_load;
    for(uint32_t *d=(uint32_t *)_ram_text_start;d<(uint32_t *)_ram_text_end;d++)*d=*rs++;
    __asm__ volatile("csync" ::: "memory");
    fm1_time_init();telemetry_at=fm1_ticks();fm1_wdt_arm(0x0D);
    if(boot_pending==BOOT_PENDING){boot_pending=0;fm1_enter_uboot();}
    boot_pending=BOOT_PENDING;
    fm1_irq_init();fm1_mailbox_clear();
    fm1_guard_enable(FM1_GUARD_STACK|FM1_GUARD_WRITE|FM1_GUARD_BUS|FM1_GUARD_PC);
    fm1_usb_host_off();lcd_init();key_init();
    unsigned enc,k[6];uint32_t boot_notes;panel_raw=keys_scan(&enc,k,1,panel_page_led,0,&boot_notes);
    if((panel_raw&BOTH)==BOTH){boot_pending=0;fm1_enter_uboot();}
    fm1_wdt_feed();splash_draw();uint32_t splash_at=fm1_ticks();
    fm1_adc_init();
    (void)fm1_adc_read(FM1_ADC_MASTER);
    sc_bind(&chop,_chop_start,(unsigned)(((uintptr_t)_chop_end-(uintptr_t)_chop_start)/sizeof(uint32_t)));
    reset_tracks();cc_defaults(&macros);sq_init(&sequence_bank);sq_bind(&sequence_transport,&sequence_bank);pattern_reset();
    /* Absolute crystal-clock deadline; slow frames are skipped, never extend
       the splash by accumulating frame delays. Before audio/UART/TIMER5 start. */
    unsigned shown=0;
    for(;;){
        unsigned frame=splash_frame_at(fm1_ticks(),splash_at,TICKS_MS);
        if(frame==SPLASH_FRAMES)break;
        if(frame!=shown){fm1_wdt_feed();splash_wave(frame);shown=frame;}
    }
    telemetry_service(fm1_ticks(),1);
    ui_draw(); /* HOME transition starts at the three-second deadline. */
    /* Re-sample panel and master after the splash, not stale startup input. */
    panel_raw=keys_scan(&enc,k,1,panel_page_led,0,&boot_notes);
    keyboard.blocked=boot_notes;raw_prev=stable=panel_raw;
    master_refresh(1);
    for(unsigned i=0;i<7;i++)(void)stream_encoder_sample(&knob_encoder[i],i==5?enc:i==6?k[5]:k[i]);
    fm1_audio_init(abuf,HALF_WORDS,isr_alnk0,3);
    fm1_uart1_midi_init(uart_ring,MIDI_RING);fm1_timer5_start(isr_timer5,1);
    fm1_guard_lock_top();fm1_irq_enable_all();dirty=0;boot_pending=0;
    for(;;){
        fm1_wdt_feed();key_service();tools_flush_step();if(!sequence_record&&auto_mode!=1)record_history_pending=0;chop_lazy_service();
        if(record_active){record_service();continue;}
        if(pending_stop&&(playing||buffering))request_prepare();
        if(knob_service())disconnect("DIRECTORY ERROR");
        if(button_events){
            unsigned b=button_events;button_events=0;
            if(b&KEY_HOME){if(enter_screen(HOME))disconnect("DIRECTORY ERROR");}
            else if(b&KEY_ARP){if(enter_screen(ARP))disconnect("DIRECTORY ERROR");}
            else if(b&KEY_SEQ){if(enter_screen(SEQ))disconnect("DIRECTORY ERROR");}
            else if(b&KEY_SEL){if(enter_screen(SEL))disconnect("DIRECTORY ERROR");}
            else if(b&KEY_ENV){if(screen==ENV&&!env_page&&tracks[active_slot].mode!=ST_MULTI)map_assign_selected();else if(enter_screen(ENV))disconnect("DIRECTORY ERROR");}
            else if(b&KEY_SAVE){if(screen==EDIT)edit_save_action();else if(enter_screen(SAVE))disconnect("DIRECTORY ERROR");}
            else if(b&KEY_GLO){if(enter_screen(GLO))disconnect("DIRECTORY ERROR");}
            else if(b&KEY_FX){if(enter_screen(FX))disconnect("DIRECTORY ERROR");}
            else if(b&KEY_EDIT){if(screen==EDIT&&(edit_page==0||edit_page==4)){if(edit_snap_action())disconnect("SNAP READ ERROR");}else if(screen==EDIT&&edit_page==2){if(chop_generate())disconnect("SLICE READ ERROR");}else if(enter_screen(EDIT))disconnect("WAVEFORM READ ERROR");}
            else if(b&KEY_REC){if(take_active())take_finish("TAKE STOPPED");else if(screen==REC)record_action();else if(enter_screen(REC))disconnect("USB ERROR");}
            else if(b&KEY_LFO){if(screen==LFO&&rec_wait){rec_wait=0;dirty=1;}else if(enter_screen(LFO))disconnect("DIRECTORY ERROR");}
            else if(screen==LFO&&(b&(PREV|NEXT)))rec_buttons(b);
            else if(screen==SEQ&&seq_page==2&&(b&(PREV|NEXT|KEY_DELETE_STEP))&&!take_active())sequence_edit(b);
            else if(screen==SEQ&&seq_page==3&&(b&(PREV|NEXT))&&!take_active())sequence_export(b);
            else if(screen==SEQ&&seq_page==4&&(b&(PREV|NEXT)))pattern_action(b);
            else if(screen==SEQ&&seq_page==SEQ_TOOLS_PAGE&&(b&(PREV|NEXT)))tool_apply(b);
            else if(screen==SEQ&&take_page()&&(b&(PREV|NEXT)))take_buttons(b);
            else if(screen==ARP&&(b&(PREV|NEXT))){if(!take_active())automation_buttons(b);}
            else if(screen==SEQ&&seq_page>=8&&(b&(PREV|NEXT)))scene_buttons(b);
            else if(screen==SEQ&&seq_page>=5&&(b&(PREV|NEXT)))song_buttons(b);
            else if(screen==EDIT&&(edit_page==0||edit_page==4)&&(b&NEXT)){
                if(editor.valid&&mounted&&(stable&NEXT)){
                    if(preview)request_prepare();
                    edit_confirm=0;start_audio(2);
                }
            }
            else if(screen==SEL&&(b&(PREV|NEXT))){if(sel_buttons(b))disconnect("LIBRARY USB ERROR");}
            else if((b&(PREV|NEXT))&&screen!=LFO){
                int old=keyboard_octave;
                int delta=(!!(b&(NEXT)))-(!!(b&PREV));
                keyboard_octave=kb_octave(old,delta);
                if(old!=keyboard_octave)dirty=1;
            }

        }
        if(record_active)continue;
        if(preview==2u&&!edit_hold_released&&!(stable&NEXT)){
            uint32_t ie=fm1_icfg();fm1_irq_off();
            pv_event(&player,PV_EVENT(PV_OFF,0,60),1);edit_hold_released=1;
            fm1_icfg_set(ie);fm1_irq_on();dirty=1;
        }
        if(screen==REC&&record_source&&(!playing||pv_headroom(&player))){wifi_service(4);if(wifi_fault&&wifi_ap_state.active&&!record_diag.reason){wifi_stop();record_status="WIFI UNAVAILABLE";dirty=1;}}
        /* Do not confirm a SAVE action until its selected operation was drawn. */
        if(play_events&&!buffering&&(screen!=SAVE||!dirty)){play_events=0;play_action();}
        if(auto_pending&&!playing&&!buffering&&!take_finalize&&fm1_ticks()-auto_at>=220u*TICKS_MS)start_audio(0);
        if(playing){
            if(pv_service(&player)<0)disconnect(pending_stop?"STOPPED - REMOUNT USB":"USB READ ERROR");
            else if(pending_stop)request_prepare();
            else if(preview&&!pv_active(&player))request_prepare();
        }
        if(screen==SEL&&mounted&&sel_refresh_pending&&sel_quiet()){if(sel_refresh())disconnect("LIBRARY USB ERROR");}
        song_service();
        scene_service();
        pattern_service();
        take_service();
        unsigned step_route=screen==SEQ&&seq_page==2&&sequence_step_keys&&!pattern_loading&&!song_run&&!scene_mode&&!sequence_busy()&&!take_active();
        if(step_route&&!step_history_session){if(tools_begin()){step_history_revision=sequence_revision;step_history_session=1;}else step_history_session=2;}
        if(!step_route){tools_flush_step();step_history_session=0;}
        sequence_step_route=step_route;
        cc_service();
        master_refresh(0);
        uint32_t now=fm1_ticks();perf_service(now);telemetry_service(now,1);
        if(mounted&&!buffering&&!take_active()&&!pv_active(&player)&&!pv_pending(&player)&&now-media_at>=(us_devices.hub_address?500u:100u)*TICKS_MS){
            media_at=now;if(!us_media_present())disconnect("USB REMOVED");
        }
        static uint32_t seen_sequence_revision;
        static unsigned seen_playhead=UINT32_MAX;
        if(screen==ARP||(screen==SEQ&&seq_page==2)){unsigned head=screen==ARP&&auto_page==1?(song_motion_started?song_motion_last:UINT32_MAX):sequence_transport.running&&!sequence_transport.scene&&sequence_transport.pattern==sequence_pattern?sequence_transport.step[active_slot]:UINT32_MAX;if(head!=seen_playhead){seen_playhead=head;dirty=1;}}
        if((screen==ARP||(screen==SEQ&&seq_page>=2))&&seen_sequence_revision!=sequence_revision){seen_sequence_revision=sequence_revision;dirty=1;}
        static unsigned seen_count_status;
        unsigned count_status=0;
        if((screen==ARP||(screen==SEQ&&(seq_page<=4||seq_page==SEQ_TOOLS_PAGE)))&&sequence_transport.count_in){
            count_status=(sequence_transport.count_in<<16)|(sequence_transport.count_in_wait<<8)|
                (1u+(player.clock_tick%pv_bar(&player))/pv_beat(&player));
        }
        ui_refill_state=1;
        if(dirty&&(!playing||pv_headroom(&player))){dirty=0;ui_draw();seen_count_status=count_status;}
        else if(playing&&pv_headroom(&player)&&(count_status!=seen_count_status||now-screen_at>=250u*TICKS_MS)){screen_at=now;ui_status();seen_count_status=count_status;}
        if(telemetry_changed&&(!playing||pv_headroom(&player)))ui_header(0);
        unsigned draw_error=ui_refill_state==2u;ui_refill_state=0;
        if(draw_error)disconnect(pending_stop?"STOPPED - REMOUNT USB":"USB READ ERROR");
        if(!playing&&!buffering)fm1_delay_ms(1);
    }
}
