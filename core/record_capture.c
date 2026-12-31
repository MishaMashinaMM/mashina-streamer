/* SPDX-License-Identifier: GPL-3.0-only */
#include "record_capture.h"
#include <string.h>
/* 48-tap Blackman-windowed sinc low-pass, symmetric Q15 half taps.
   Cutoff 0.40 * output/input, coefficients normalized for unity DC.
   Generated offline; no floating point or resident coefficient RAM. */
static const int16_t f44100_11025[24]={0,1,3,2,-5,-21,-42,-51,-28,40,145,243,262,131,-170,-575,-912,-947,-468,617,2203,3985,5534,6437};
static const int16_t f44100_22050[24]={0,0,3,5,-9,-25,0,60,54,-77,-171,0,308,250,-324,-676,0,1113,890,-1173,-2590,0,6505,12241};
static const int16_t f48000_11025[24]={0,0,0,-5,-15,-25,-26,-6,42,113,179,195,113,-93,-395,-697,-845,-671,-51,1032,2452,3952,5209,5926};
static const int16_t f48000_22050[24]={0,1,-1,-8,-8,15,41,13,-75,-112,22,233,211,-182,-551,-269,632,1100,101,-1767,-2132,1006,6751,11363};
static const int16_t f48000_44100[24]={0,1,-2,-2,13,-25,17,25,-87,115,-43,-135,320,-329,30,498,-911,753,202,-1642,2653,-1947,-2165,19045};
static const int16_t f22050_11025[24]={0,0,3,5,-9,-25,0,60,54,-77,-171,0,308,250,-324,-676,0,1113,890,-1173,-2590,0,6505,12241};
static const int16_t f32000_11025[24]={0,0,-1,-7,-14,-8,22,62,69,-1,-138,-240,-164,139,514,625,191,-713,-1513,-1367,301,3302,6588,8737};
static const int16_t f32000_22050[24]={0,1,-1,-6,11,15,-37,-19,91,-3,-177,82,283,-262,-373,593,373,-1131,-151,1992,-599,-3696,3539,15859};
static const int16_t f16000_11025[24]={0,1,-1,-6,11,15,-37,-19,91,-3,-177,82,283,-262,-373,593,373,-1131,-151,1992,-599,-3696,3539,15859};
static const int16_t *select_filter(uint32_t in,uint32_t out){
    if(in==44100&&out==11025)return f44100_11025;
    if(in==44100&&out==22050)return f44100_22050;
    if(in==48000&&out==11025)return f48000_11025;
    if(in==48000&&out==22050)return f48000_22050;
    if(in==48000&&out==44100)return f48000_44100;
    if(in==22050&&out==11025)return f22050_11025;
    if(in==32000&&out==11025)return f32000_11025;
    if(in==32000&&out==22050)return f32000_22050;
    if(in==16000&&out==11025)return f16000_11025;
    return 0;
}
static int16_t clip(int32_t x){return x>32767?32767:x< -32768?-32768:(int16_t)x;}
static int16_t sample(const uint8_t *p,unsigned bytes){
    /* For 24-bit little-endian PCM take its signed high 16 bits. */
    p+=bytes-2u;
    unsigned u=p[0]|(unsigned)p[1]<<8;
    return (int16_t)(u<32768u?(int)u:(int)u-65536);
}
int sr_capture_init_pcm(sr_capture *s,uint32_t in,unsigned channels,unsigned bytes,uint32_t rate,unsigned gain,uint32_t limit){
    if(!s||!in||in>48000||(channels!=1&&channels!=2)||(bytes!=2&&bytes!=3)||
       (rate!=11025&&rate!=22050&&rate!=44100)||gain>200||!limit||limit>MF_RECORD_MAX_PCM||(limit&1u))return -1;
    if(in!=44100&&in!=48000&&in!=22050&&in!=11025&&in!=32000&&in!=16000)return -1;
    s->in_rate=in;s->out_rate=rate;s->phase=s->accepted=s->read=s->write=s->used=s->peak=s->packets=0;
    s->channels=channels;s->bytes=bytes;s->gain=gain;s->pos=s->failed=s->full=0;s->limit=limit;
    s->pre_bytes=s->quiet_bytes=s->last_loud=s->quiet_run=0;s->trigger_level=s->silence_level=0;s->started=1;s->auto_stopped=s->trim_end=0;
    s->filter=select_filter(in,rate);s->previous=0;memset(s->history,0,sizeof s->history);
    return 0;
}
int sr_capture_init(sr_capture *s,const uh_audio *a,uint32_t rate,unsigned gain,uint32_t limit){
    return a?sr_capture_init_pcm(s,a->rate,a->channels,a->bytes,rate,gain,limit):-1;
}
static int16_t filter(sr_capture *s,int16_t v){
    if(!s->filter)return v;
    unsigned p=s->pos;s->history[p]=v;
    unsigned a=p,b=p==47?0:p+1;int32_t acc=0;
    for(unsigned i=0;i<24;i++){
        acc+=((int32_t)s->history[a]+s->history[b])*s->filter[i];
        a=a? a-1:47;b=b==47?0:b+1;
    }
    s->pos=p==47?0:p+1;return clip(acc/32768);
}
unsigned sr_level(unsigned index){
    static const uint16_t levels[]={0,33,46,65,92,130,184,260,367,519,733,1036,1464,2068,2920,4125,5827,8231,11627,16423};
    return index<=SR_LEVEL_STEPS?levels[index]:0;
}
int sr_capture_configure(sr_capture *s,unsigned trigger,unsigned pre_ms,unsigned auto_ms,unsigned trim,unsigned silence){
    if(!s||!s->out_rate||s->packets||s->accepted||s->used||trigger>SR_LEVEL_STEPS||
       pre_ms>250||auto_ms>10000||trim>3||!silence||silence>SR_LEVEL_STEPS)return -1;
    s->silence_level=(uint16_t)sr_level(silence);
    s->trigger_level=(uint16_t)sr_level(trigger?trigger:(trim&1u)?silence:0);
    s->started=!s->trigger_level;s->trim_end=(uint8_t)!!(trim&2u);
    s->pre_bytes=2u*(s->out_rate*pre_ms/1000u);
    if(s->pre_bytes>=s->limit)s->pre_bytes=s->limit-2u;
    s->quiet_bytes=2u*(s->out_rate*auto_ms/1000u);
    return 0;
}
uint32_t sr_capture_keep_bytes(const sr_capture *s){return s->trim_end?s->last_loud:s->accepted;}
static void ring_sample(sr_capture *s,int32_t x){
    uint16_t u=(uint16_t)x;s->ring[s->write]=(uint8_t)u;s->ring[s->write+1]=(uint8_t)(u>>8);
    s->write+=2;if(s->write==SR_RING_BYTES)s->write=0;s->used+=2;
}
static int output(sr_capture *s,int32_t x){
    if(s->full)return 0;
    x=clip(x*(int32_t)s->gain/100);uint32_t level=x<0?(uint32_t)-x:(uint32_t)x;
    if(level>s->peak)s->peak=level;
    if(!s->started){
        if(level<s->trigger_level){
            if(s->pre_bytes){
                if(s->used==s->pre_bytes){s->read+=2;if(s->read==SR_RING_BYTES)s->read=0;s->used-=2;}
                ring_sample(s,x);
            }
            return 0;
        }
        /* The rolling pre-buffer lives in the existing ring. No copy or
           scan on the time-critical trigger frame, including ring wrap. */
        s->started=1;s->accepted=s->used;
    }
    if(s->used>SR_RING_BYTES-2){sr_capture_fail(s,SR_FAIL_RING);return -1;}
    ring_sample(s,x);s->accepted+=2;
    if(level>=s->silence_level){s->last_loud=s->accepted;s->quiet_run=0;}
    else s->quiet_run+=2;
    if(s->accepted==s->limit)s->full=1;
    else if(s->quiet_bytes&&s->quiet_run>=s->quiet_bytes){s->full=1;s->auto_stopped=1;}
    return 0;
}
/* Shared gain, filtering, exact rational conversion and trigger/trim path.
   Each caller validates the size, ordering and transport-specific cadence. */
static int capture_pcm(sr_capture *s,const uint8_t *data,unsigned n,unsigned stride){
    for(unsigned i=0;i<n&&!s->full;i+=stride){
        int32_t x=sample(data+i,s->bytes);
        if(s->channels==2)x=(x+sample(data+i+s->bytes,s->bytes))/2;
        int16_t v=filter(s,(int16_t)x);
        if(s->in_rate==s->out_rate){if(output(s,v))return -1;}
        else{
            /* Each input interval advances an exact rational phase. Linear
               interpolation after FIR downsampling avoids drift at 48->44.1. */
            uint32_t phase=s->phase+s->out_rate;
            while(phase>=s->in_rate&&!s->full){
                phase-=s->in_rate;
                int32_t fraction=(int32_t)(phase*32768u/s->out_rate);
                int32_t y=v+((int32_t)s->previous-v)*fraction/32768;
                if(output(s,y))return -1;
            }
            s->phase=phase;
        }
        s->previous=v;
    }
    s->packets++;return 0;
}
int sr_capture_packet(sr_capture *s,const uint8_t *data,unsigned n){
    if(!s||s->failed||!s->in_rate)return -1;
    if(s->full)return 0;
    unsigned stride=s->channels*s->bytes;
    if(!data||!n||n>384||n%stride){sr_capture_fail(s,SR_FAIL_PACKET);return -1;}
    /* Permit asynchronous clock drift of one sample/frame. First packet may
       be short during interface startup; keep its real samples, no padding.
       Once started, short packets fail closed. */
    unsigned frames=n/stride;
    if((s->packets&&frames+1u<s->in_rate/1000u)||frames>(s->in_rate+999u)/1000u+1u){sr_capture_fail(s,SR_FAIL_CADENCE);return -1;}
    return capture_pcm(s,data,n,stride);
}
int sr_capture_network(sr_capture *s,const uint8_t *data,unsigned n){
    if(!s||s->failed||!s->in_rate)return -1;
    if(s->full)return 0;
    unsigned stride=s->channels*s->bytes;
    if(!data||!n||!stride||n%stride||n/stride>256u){
        sr_capture_fail(s,SR_FAIL_NET_FORMAT);return -1;
    }
    return capture_pcm(s,data,n,stride);
}
const char *sr_capture_interruption(unsigned reason){
    switch(reason){
    case SR_FAIL_PACKET:return "MIC PACKET INVALID";
    case SR_FAIL_CADENCE:return "MIC PACKET RATE";
    case SR_FAIL_RING:return "RECORD BUFFER FULL";
    case SR_FAIL_AUDIO_CSR:return "MIC RX ERROR";
    case SR_FAIL_SOF_GAP:return "USB FRAME GAP";
    case SR_FAIL_DEADLINE:return "MIC FRAME MISSED";
    case SR_FAIL_NET_GAP:return "WIFI PACKET LOST";
    case SR_FAIL_NET_TIMEOUT:return "WIFI SOURCE LOST";
    case SR_FAIL_NET_FORMAT:return "WIFI FORMAT CHANGED";
    default:return 0;
    }
}
int sr_capture_can_salvage(const sr_capture *s){
    /* Never publish if the accepted PCM/counts disagree, or if a writer error
       made the allocated extent uncertain. The original failure is retained. */
    return s&&sr_capture_interruption(s->failed)&&s->accepted&&s->file.v&&
        s->file.v->writing&&!s->file.v->write_failed&&s->file.size>=44u&&
        s->used<=s->accepted&&s->file.size-44u==s->accepted-s->used;
}
int sr_capture_stream_ready(const sr_capture *s){return s&&s->accepted>=SR_STREAM_START_BYTES;}
int sr_capture_drain_live(sr_capture *s){
    if(!s||s->failed)return -1;
    return s->started&&!s->full&&sr_capture_stream_ready(s)?sr_capture_drain(s,0):0;
}
int sr_capture_drain(sr_capture *s,unsigned final){
    if(!s||(s->failed&&(!final||!sr_capture_can_salvage(s))))return -1;
    if(!s->started)return 0;
    unsigned bytes=s->file.batch?MF_RECORD_BATCH_BYTES:512u;
    if(!s->used||(!final&&s->used<bytes))return 0;
    unsigned n=s->used;if(n>bytes)n=bytes;
    if(n>SR_RING_BYTES-s->read)n=SR_RING_BYTES-s->read;
    int rc=mf_record_append(&s->file,s->ring+s->read,n);
    if(rc){if(rc==-2)s->failed=SR_FAIL_STORAGE_FULL;else sr_capture_fail(s,SR_FAIL_WRITE);return -1;}
    s->read+=n;if(s->read==SR_RING_BYTES)s->read=0;s->used-=n;return 1;
}

const char *sr_capture_failure(unsigned reason){
    switch(reason){
    case SR_FAIL_PACKET:return "MIC PACKET INVALID - NO WAV";
    case SR_FAIL_CADENCE:return "MIC PACKET RATE - NO WAV";
    case SR_FAIL_RING:return "RECORD BUFFER FULL - NO WAV";
    case SR_FAIL_WRITE:return "RECORD WRITE FAILED";
    case SR_FAIL_STORAGE_FULL:return "USB FULL/FRAG - DISCARDED";
    case SR_FAIL_FILE_LIMIT:return "FAT32 LIMIT - DISCARDED";
    case SR_FAIL_ALT:return "MIC ALT FAILED - NO WAV";
    case SR_FAIL_SET_RATE:return "MIC SET RATE - NO WAV";
    case SR_FAIL_GET_RATE:return "MIC GET RATE - NO WAV";
    case SR_FAIL_RATE_MISMATCH:return "MIC RATE MISMATCH - NO WAV";
    case SR_FAIL_EP4:return "MIC EP4 SETUP - NO WAV";
    case SR_FAIL_AUDIO_CSR:return "MIC RX ERROR - NO WAV";
    case SR_FAIL_AUDIO_TIMEOUT:return "MIC RX TIMEOUT - NO WAV";
    case SR_FAIL_SOF_GAP:return "USB FRAME GAP - NO WAV";
    case SR_FAIL_DEADLINE:return "MIC FRAME MISSED - NO WAV";
    case SR_FAIL_SOF_FROZEN:return "USB SOF STOPPED - NO WAV";
    case SR_FAIL_MSC:return "MSC TRANSFER FAILED - NO WAV";
    case SR_FAIL_STOP:return "MIC STOP FAILED";
    case SR_FAIL_VERIFY:return "WAV VERIFY FAILED - NO WAV";
    case SR_FAIL_NET_GAP:return "WIFI PACKET LOST - NO WAV";
    case SR_FAIL_NET_TIMEOUT:return "WIFI SOURCE LOST - NO WAV";
    case SR_FAIL_NET_FORMAT:return "WIFI FORMAT CHANGED - NO WAV";
    default:return "CAPTURE FAILED - NO WAV";
    }
}
