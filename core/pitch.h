/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef STREAM_PITCH_H
#define STREAM_PITCH_H
#include "fat32.h"
#include "wav.h"
#include "effects.h"
#include "sequencer.h"
#define PV_TRACKS 6u
#define PV_PAGE 4096u
#define PV_PAGES 64u
#define PV_MAX_VOICES 17u
#define PV_SECTOR 512u
#define PV_BLOCKS 32u
#define PV_MAX_SECTORS (PV_PAGES*(PV_PAGE/PV_SECTOR))
#define PV_NO_BLOCK UINT16_MAX
#define PV_MIX_SUM 0u
#define PV_MIX_AVG 1u /* legacy native comparison */
#define PV_LIMIT_OFF 0u
#define PV_LIMIT_LITE 1u
#define PV_LIMIT_FULL 2u
#define PV_OFFSET_MAX 250u
#define PV_TRANSPOSE_MAX 12
/* Musical divisions in sixteenth notes: 1,2,4,8,16,32,64,128.
   Zero disables quantization or sync. Settings 5–8 are bar multiples. */
#define PV_TIMING_MAX 8u
#define PV_GRID_DEN (44100u*60u)
#define PV_PENDING_MAX 64u
static inline unsigned pv_division(unsigned setting){return setting&&setting<=PV_TIMING_MAX?1u<<(setting-1u):0u;}
#define PV_ON 1u
#define PV_OFF 2u
#define PV_PANIC 3u
/* Local keyboard addresses a track rather than a MIDI channel. */
#define PV_LOCAL_ON 4u
#define PV_LOCAL_OFF 5u
#define PV_EVENT(type,ch,note) (((type)<<11)|((ch)<<7)|(note))
#define PV_MULTI_STREAM_PAGES 32u
#define PV_MULTI_LIMIT ((PV_PAGES-PV_MULTI_STREAM_PAGES)*PV_PAGE)
/* Compact immutable source directory. Up to 128 KiB for the directory
   and attacks; remaining pages are available for streaming. */
typedef struct {
    uint32_t cluster,size,data_offset,samples,attack_offset;
    mw_loop loop;
    uint16_t cached,rate;
    uint8_t note,pad;
} pv_sample;
typedef union {
    uint8_t pages[PV_PAGES][PV_PAGE];
    pv_sample records[PV_PAGES*PV_PAGE/sizeof(pv_sample)];
} pv_memory;
/* MAP-only settings; all zero = unmodified one-shot. */
#define PV_CHOKE_MAX 8u
typedef struct {uint8_t attenuation,delay_ms;int8_t pan,transpose;uint8_t flags;} pv_note_params;
#define PV_NOTE_GATE 1u
static inline int pv_note_valid(const pv_note_params *n){
    return n->attenuation<=100&&n->delay_ms<=PV_OFFSET_MAX&&n->pan>=-100&&n->pan<=100&&
        n->transpose>=-PV_TRANSPOSE_MAX&&n->transpose<=PV_TRANSPOSE_MAX&&(n->flags>>1)<=PV_CHOKE_MAX;
}
typedef struct {
    const pv_note_params *notes;
    unsigned sample,root,channel;
    uint32_t instrument;
    uint16_t record,count,rate;
    uint8_t attenuation; /* 0 = unity, 100 = mute */
    int8_t pan,transpose;
    uint8_t delay_ms,quantize,sync;
    fx_params fx;
    volatile uint32_t underruns,min_buffered,triggers;
} pv_track;
typedef struct {
    mf_file file;
    mf_fat_cache fat;
    const pv_sample *source;
    uint16_t blocks[PV_BLOCKS];
    uint32_t offset,released;
    volatile uint32_t produced,consumed,epoch,generation,active,pos;
    uint32_t frac,step,age,delay;
    uint32_t sync_den,sync_rem,sync_err;
    uint16_t sync_units;
    uint8_t sync_bpm;
    /* Loop-only ring uses wrapping byte counters, not absolute file offsets.
       The foreground fills a continuous logical PCM stream across seams. */
    uint32_t loop_prefix,loop_write_pos;
    volatile uint32_t loop_read;
    mf_file loop_bookmark,loop_head,loop_exit_file;
    volatile uint32_t loop_cut;
    volatile uint8_t loop_release,loop_tail,loop_done;
    volatile uint8_t loop_exiting;
    uint8_t loop_exit_bookmarked;
    uint8_t loop_mode,loop_bookmarked;
    volatile uint8_t loop_streaming;
    uint8_t note_flags,velocity; /* latched on trigger */
    volatile unsigned track,note; /* bit 7 local keyboard, bit 8 sequencer */
} pv_voice;
typedef struct {
    int32_t low[2];
    unsigned limiter_gain;
} pv_output;
typedef struct {uint8_t track,note,gate;} pv_pending_note;
typedef struct {
    pv_sample sample[PV_TRACKS];
    pv_track track[PV_TRACKS];
    pv_voice voice[PV_MAX_VOICES];
    pv_memory *memory;
    mf_volume *volume;
    uint8_t (*pool)[PV_PAGE];
    uint16_t free_ids[PV_MAX_SECTORS];
    unsigned free_count,sector_count;
    unsigned mask,samples,capacity,next,arena_used,multi_samples;
    uint32_t age;
    pv_pending_note pending[PV_PENDING_MAX];
    volatile unsigned pending_count;
    uint32_t clock_phase,clock_steps;
    volatile uint16_t clock_tick;
    uint16_t clock_cycle,bar_ticks;
    volatile uint8_t clock_edge,bpm;
    uint8_t clock_bpm,beat_ticks,metro_volume,metro_enabled,metro_accent;
    uint16_t metro_left;
    sq_transport *sequence;
    sq_emit automation;
    void (*motion_tick)(void *,uint32_t);
    unsigned motion_grid;
    uint32_t motion_deadline; /* next required 96-PPQN edge, modulo 2^32 */
    unsigned sequence_gate;
    volatile uint32_t sequence_misses;
    volatile uint32_t steals,rejected,waits,quant_drops,quant_waits,sync_rejects;
} pv_player;
/* Prepare singles first, then enumerate multi instruments, then cache
   multi attacks and arm. All these operations are foreground only. */
int pv_prepare(pv_player *p,unsigned track,mf_volume *v,const mf_entry *e,
               pv_memory *memory,unsigned root,unsigned channel);
/* Exclusive one-source preview; bounds are PCM frames [start,end). */
int pv_prepare_region(pv_player *p,mf_volume *v,const mf_entry *e,pv_memory *memory,uint32_t start,uint32_t end);
/* Preview a selected trim with the editor's proposed loop. Boundaries are
   original PCM frames, translated to the preview's trim-relative source. */
int pv_prepare_loop_region(pv_player *,mf_volume *,const mf_entry *,pv_memory *,uint32_t,uint32_t,const mw_loop *);
/* Audition embedded loop immediately, rather than playing a long attack. */
int pv_prepare_loop_file(pv_player *,mf_volume *,const mf_entry *,pv_memory *);
int pv_prepare_multi(pv_player *p,unsigned track,mf_volume *v,uint32_t instrument,
                     pv_memory *memory,unsigned channel);
/* MAP assignments are exact notes, independent of source filenames. */
typedef struct {uint32_t folder,cluster,size;} pv_map_ref;
int pv_prepare_map(pv_player *p,unsigned track,mf_volume *v,const pv_map_ref notes[128],
                   pv_memory *memory,unsigned channel);
int pv_cache_multi(pv_player *p);
int pv_note_number(const char *name);
void pv_arm(pv_player *p,pv_memory *memory);
void pv_stop(pv_player *p);
/* Audio owner or foreground with audio IRQ excluded. */
void pv_stop_track(pv_player *p,unsigned track);
/* Foreground must exclude the audio IRQ for timing changes. */
void pv_set_bpm(pv_player *p,unsigned bpm);
int pv_set_meter(pv_player *p,unsigned beats,unsigned unit);
void pv_set_metronome(pv_player *p,unsigned volume,unsigned enabled);
static inline unsigned pv_bar(const pv_player *p){return p->bar_ticks?p->bar_ticks:SQ_BAR;}
static inline unsigned pv_beat(const pv_player *p){return p->beat_ticks?p->beat_ticks:4u;}
static inline unsigned pv_meter_division(const pv_player *p,unsigned setting){return setting>=5u&&setting<=PV_TIMING_MAX?pv_bar(p)<<(setting-5u):pv_division(setting);}
void pv_set_timing(pv_player *p,unsigned track,unsigned quantize,unsigned sync);
int pv_reset_grid(pv_player *p);
uint32_t pv_clock_time(const pv_player *p);
unsigned pv_pending(const pv_player *p);
/* Same sample clock and foreground streaming pipeline. Distinct note
   identity keeps sequencer note-offs/stop isolated from live MIDI/keys. */
void pv_seq_attach(pv_player *,sq_transport *,unsigned gate_mask);
void pv_seq_stop(pv_player *);
void pv_seq_auto_enable(pv_player *,unsigned);
void pv_seq_mixer(pv_player *,unsigned mute,unsigned solo);
void pv_event(pv_player *p,unsigned e,unsigned gate);
void pv_event_mask(pv_player *p,unsigned e,unsigned gate_mask);
int pv_service(pv_player *p);
int pv_headroom(const pv_player *p);
/* Legacy averaged PCM16 renderer for native comparisons. */
void pv_render(pv_player *p,int16_t *out,int32_t *mix,uint32_t frames);
/* Signed 24-bit codec words, centered stereo. Gain is 0..128; mode SUM
   preserves each voice level, AVG uses the old block-active average.
   Returns number of saturated stereo frames; gain is applied BEFORE clipping. */
uint32_t pv_render_bus(pv_player *p,int32_t *out,int32_t *mix,uint32_t frames,
                       unsigned mode,unsigned gain);
/* Product stereo bus; state owned by audio IRQ, cleared before arming. */
uint32_t pv_render_stereo(pv_player *p,int32_t *out,uint32_t frames,pv_output *state,unsigned limiter,unsigned mono,unsigned eq,unsigned gain);
uint32_t pv_render_fx(pv_player *p,int32_t *out,uint32_t frames,pv_output *state,fx_state *fx,const fx_eq *equalizer,unsigned limiter,unsigned mono,unsigned eq,unsigned gain);
unsigned pv_active(const pv_player *p);
unsigned pv_track_active(const pv_player *p,unsigned t);
uint32_t pv_track_rate(const pv_player *p,unsigned t);
#endif
